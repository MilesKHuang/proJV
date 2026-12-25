#include "core/tool/tool_paths.h"

#include <cctype>
#include "platform/fs_compat.h"

const char* const kWorkspaceViolationPrefix = "__WORKSPACE_VIOLATION__:";

namespace {

std::string normalize(const std::string& p) {
    try {
        return fs::absolute(fs::path(p)).lexically_normal().string();
    } catch (...) {
        return p;
    }
}

// Windows paths are case-insensitive; POSIX ones are not.
std::string lowered(std::string s) {
    for (auto& c : s)
        c = static_cast<char>(::tolower(static_cast<unsigned char>(c)));
    return s;
}

} // namespace

bool pathIsUnder(const std::string& path, const std::string& root) {
    if (root.empty()) return true;
    try {
        const fs::path base = fs::absolute(fs::path(root)).lexically_normal();
        // Both sides absolute: a root-relative path ("/tmp/x" on Windows) would
        // otherwise compare "\tmp\x" against "D:\tmp\x" and fail to contain itself.
        const fs::path target = fs::absolute(fs::path(path)).lexically_normal();
        auto bit = base.begin();
        auto tit = target.begin();
        for (; bit != base.end(); ++bit, ++tit) {
            if (tit == target.end()) return false;
            std::string a = bit->string();
            std::string b = tit->string();
#ifdef _WIN32
            a = lowered(a);
            b = lowered(b);
#endif
            if (a != b) return false;
        }
        return true;
    } catch (...) {
        return false;
    }
}

ToolPaths::ToolPaths(const std::string& workspace) {
    if (!workspace.empty()) addRoot(workspace, true);
}

ToolPaths ToolPaths::forSession(const std::string& workspace, const std::string& projvFilesDir,
                                bool resident) {
    ToolPaths p;
    if (!workspace.empty()) p.addRoot(workspace, true);
    if (!projvFilesDir.empty()) {
        p.addRoot(projvFilesDir, true);
        // Sessions and logs are the user's history, not the agent's scratch space:
        // readable (so it can answer questions about them), never writable.
        p.addRoot((fs::path(projvFilesDir) / "sessions").string(), false);
        p.addRoot((fs::path(projvFilesDir) / "logs").string(), false);
        // The daily assistant's folder. Only the resident daily pane may read or
        // write it; for every other session it is a hidden root, which is deeper
        // than projv_files and therefore wins the deepest-match rule.
        const std::string daily = (fs::path(projvFilesDir) / "daily").string();
        if (resident)
            p.addRoot(daily, true);
        else
            p.addRoot(daily, false, true); // read-only + hidden
    }
    return p;
}

void ToolPaths::addRoot(const std::string& path, bool writable, bool hidden) {
    if (path.empty()) return;
    const std::string norm = normalize(path);
    for (const auto& r : roots_) {
        if (r.path == norm) return; // no duplicates, first flag wins
    }
    if (workspace_.empty()) workspace_ = norm;
    roots_.push_back(ToolRoot{norm, writable, hidden});
}

std::string ToolPaths::resolve(const std::string& rawPath, bool forWrite,
                               std::string& outResolved) const {
    if (rawPath.empty()) return "Error: Empty path";

    std::string resolved;
    if (fs::path(rawPath).is_absolute()) {
        resolved = normalize(rawPath);
    } else if (!workspace_.empty()) {
        resolved = normalize((fs::path(workspace_) / rawPath).string());
    } else {
        resolved = normalize(rawPath);
    }

    if (roots_.empty()) { // no restriction configured (legacy / unit tests)
        outResolved = resolved;
        return "";
    }

    const ToolRoot* best = nullptr;
    for (const auto& r : roots_) {
        if (!pathIsUnder(resolved, r.path)) continue;
        if (!best || r.path.size() > best->path.size()) best = &r;
    }

    if (!best) {
        // Symlinks / junctions: a lexical check can fail on a path that really
        // does live inside a root. One canonical retry, then give up.
        try {
            std::error_code ec;
            const fs::path canonical = fs::weakly_canonical(rawPath, ec);
            if (!ec && canonical.string() != resolved) {
                for (const auto& r : roots_) {
                    if (!pathIsUnder(canonical.string(), r.path)) continue;
                    if (!best || r.path.size() > best->path.size()) best = &r;
                }
                if (best) resolved = canonical.string();
            }
        } catch (...) {
            // weakly_canonical can throw on older MSVC; a violation is the safe answer.
        }
    }

    if (!best) {
        return std::string(kWorkspaceViolationPrefix) + " Path '" + rawPath +
               "' is outside the workspace and every other root this session may touch.\n"
               "Allowed roots: " +
               describe() +
               "\nNothing outside those roots can be read or written. Use /workspace to see "
               "them.";
    }
    if (best->hidden) {
        // Refused for read AND write, and the sentence never says what lives
        // there: a hidden root is one this session has no business knowing about.
        return std::string(kWorkspaceViolationPrefix) + " Path '" + rawPath +
               "' is not available in this session.\nAllowed roots: " + describe() +
               "\nUse /workspace to see them.";
    }
    if (forWrite && !best->writable) {
        return std::string(kWorkspaceViolationPrefix) + " Path '" + rawPath +
               "' is read-only in this session (it is under '" + best->path +
               "').\nWritable roots: " + describe() +
               "\nRead it if you need its content; never try to write it again.";
    }
    // A turn that declared `mayWrite = false` (a read-only helper, a research lane):
    // the boundary itself refuses the write, so the promise does not depend on which
    // tools the caller happened to whitelist (design "Agent factory", §5.5 and Phase 7).
    if (forWrite && readOnlyTurn()) {
        return std::string(kWorkspaceViolationPrefix) + " Path '" + rawPath +
               "' cannot be written: this turn is read-only."
               "\nReport what you found; a write needs a turn that permits one.";
    }
    // The batch's own write scope, if this thread has one (design 12, 4.3). After
    // the root check, so the model hears about the real boundary first; before
    // success, so the scope is never advisory.
    if (forWrite && !writeScopeAllows(resolved)) {
        return std::string(kWorkspaceViolationPrefix) + " Path '" + rawPath +
               "' is outside this batch's write scope.\nThis turn may write: " +
               describeWriteScope() +
               "\nRead it if you need its content, or ask the dispatcher to hand you the "
               "file; do not try to write it again.";
    }
    // Last word: the host's own rule (PlatformHooks::canWrite). The roots said yes;
    // on Android the app's storage policy may still say no.
    if (forWrite && !hostWriteAllowed(resolved)) {
        return std::string(kWorkspaceViolationPrefix) + " Path '" + rawPath +
               "' was refused by the host: it is inside the workspace, but this app is not "
               "allowed to write there.\nWrite somewhere the host allows, or tell the user "
               "that this location is read-only for the app.";
    }
    outResolved = resolved;
    return "";
}

namespace {
thread_local std::vector<std::string> g_writeScope;
thread_local bool g_readOnlyTurn = false;
thread_local HostWriteHook g_hostWriteHook;
} // namespace

void setHostWriteHook(HostWriteHook hook) {
    g_hostWriteHook = std::move(hook);
}

void clearHostWriteHook() {
    g_hostWriteHook = HostWriteHook();
}

bool hostWriteAllowed(const std::string& resolvedPath) {
    if (!g_hostWriteHook) return true;
    try {
        return g_hostWriteHook(resolvedPath);
    } catch (...) {
        // A host hook that throws has not said yes.
        return false;
    }
}

void setReadOnlyTurn(bool readOnly) {
    g_readOnlyTurn = readOnly;
}

bool readOnlyTurn() {
    return g_readOnlyTurn;
}

void setWriteScope(std::vector<std::string> absolutePaths) {
    g_writeScope = std::move(absolutePaths);
}

void clearWriteScope() {
    g_writeScope.clear();
}

bool writeScopeActive() {
    return !g_writeScope.empty();
}

bool writeScopeAllows(const std::string& resolvedPath) {
    if (g_writeScope.empty()) return true;
    for (const auto& allowed : g_writeScope)
        if (pathIsUnder(resolvedPath, allowed)) return true;
    return false;
}

std::string describeWriteScope() {
    if (g_writeScope.empty()) return "(anything this session may write)";
    std::string out;
    for (const auto& p : g_writeScope) {
        if (!out.empty()) out += "; ";
        out += p;
    }
    return out;
}

std::string ToolPaths::describe() const {
    if (roots_.empty()) return "(none -- everything is allowed)";
    std::string out;
    for (const auto& r : roots_) {
        if (r.hidden) continue; // never name a hidden root to the model
        if (!out.empty()) out += "; ";
        out += r.path;
        out += r.writable ? " (read+write)" : " (read only)";
    }
    return out.empty() ? std::string("(none -- everything is allowed)") : out;
}
