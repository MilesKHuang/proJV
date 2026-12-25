#pragma once
#include <functional>
#include <string>
#include <vector>

// The set of filesystem roots this session may touch, and which of them are
// writable. One object, injected into every file-touching tool, replacing the
// single `workspacePath` string those tools used to carry.
//
// Why it exists: projv_files lives next to the exe, the workspace is the launch
// directory, and the old guard only accepted paths under the workspace -- so the
// agent could not write projv_files/prompts or skills/, which is exactly what a
// request like "add a skill" needs. The permission matrix is now data, not code.
//
// Resolution rules:
//   - A relative path is taken against workspace() (the first root added).
//   - The DEEPEST matching root decides, so a read-only sub-root can sit inside
//     a writable one (projv_files/sessions inside projv_files).
//   - An object with no roots allows everything: that is the legacy behaviour the
//     tools had with an empty workspace string, and the unit tests rely on it.
struct ToolRoot {
    std::string path; // absolute, lexically normal
    bool writable = true;
    // A root this session may not touch at all -- refused for READ and for WRITE,
    // and left out of describe() so the path is never named to the model. It is
    // how projv_files/daily stays invisible to every session except the resident
    // daily pane that owns it (see Engine::setResident).
    bool hidden = false;
};

class ToolPaths {
  public:
    ToolPaths() = default;
    // One writable root. Implicit on purpose: `ToolPaths(root)` keeps test call
    // sites one token away from the old string they used to pass.
    ToolPaths(const std::string& workspace); // NOLINT: implicit by design

    // workspace (read+write) + projv_files sub-roots: prompts / skills / theme /
    // pytool / mcp.json are writable, sessions and logs are read-only.
    // `resident` marks the one session that owns projv_files/daily: it gets that
    // directory as an ordinary writable root. Every other session gets it as a
    // hidden root -- refused both ways, and invisible in describe().
    static ToolPaths forSession(const std::string& workspace, const std::string& projvFilesDir,
                                bool resident = false);

    void addRoot(const std::string& path, bool writable = true, bool hidden = false);

    const std::vector<ToolRoot>& roots() const { return roots_; }
    // The root relative paths are resolved against; empty when there is none.
    const std::string& workspace() const { return workspace_; }
    bool empty() const { return roots_.empty(); }

    // Resolve `rawPath` and check it against every root. Returns "" and fills
    // `outResolved` on success; on violation returns the text handed to the model
    // (always starting with __WORKSPACE_VIOLATION__: and listing the roots, so a
    // retry goes to a legal path instead of the same wrong one).
    std::string resolve(const std::string& rawPath, bool forWrite, std::string& outResolved) const;

    // "D:\ws (read+write); C:\x\projv_files (read+write); ... (read only)".
    std::string describe() const;

  private:
    std::vector<ToolRoot> roots_;
    std::string workspace_;
};

// True when `path` is `root` itself or lives under it. Component-wise, so
// "D:\ws" never contains "D:\ws2" and the separator style does not matter.
bool pathIsUnder(const std::string& path, const std::string& root);

// The marker Agent::run() matches to raise the "outside the allowed roots"
// warning. Kept as a literal contract between the tools and the agent.
extern const char* const kWorkspaceViolationPrefix;

// --- per-thread write scope (design 12, section 4.3, stage 3b) --------------
//
// A role may only write the files its batch was given, and the mechanism has to
// enforce it: before this, the guarantee lived entirely in the dispatch prompt.
//
// The scope is per WORKING THREAD, the same shape as the diff-capture slot
// (decisions.md 9), because roles run concurrently and share one tool table. Each
// entry is an absolute path; a file allows itself, a directory allows its children
// (pathIsUnder decides). Reads are never restricted -- a role has to read to change
// anything.
//
// With no scope set -- every session but a role -- nothing changes at all. That is
// the mechanism being off, not a permission being widened, and the four baselines
// are the proof.
void setWriteScope(std::vector<std::string> absolutePaths);
void clearWriteScope();
bool writeScopeActive();
bool writeScopeAllows(const std::string& resolvedPath);
std::string describeWriteScope();

// --- per-thread read-only turn (design "Agent factory", 5.5 / Phase 7) --------
//
// A turn dispatched with `mayWrite = false` (a read-only helper, a research lane)
// must not be able to write even if it holds a write tool: the boundary refuses it,
// not the whitelist. Same thread-local shape as the write scope, and off by default,
// so every other turn behaves exactly as before.
void setReadOnlyTurn(bool readOnly);
bool readOnlyTurn();

// --- per-thread host write veto (PlatformHooks::canWrite) -------------------
//
// A host may have rules the roots cannot express (Android's scoped storage).
// When it installs a predicate, every write that already passed the root check
// asks it once more; false refuses the write with the same
// __WORKSPACE_VIOLATION__ reply. Per-THREAD for the same reason the write scope
// is: the agent hands the hook to the turn thread when a turn starts and takes
// it back when the turn ends (Agent::runTurnLoop / Agent::runRoleTurn), so a
// second harness on another thread never sees this one's rules.
//
// No hook installed = every write the roots allow is allowed: the desktop
// behaviour, unchanged.
using HostWriteHook = std::function<bool(const std::string&)>;
void setHostWriteHook(HostWriteHook hook);
void clearHostWriteHook();
bool hostWriteAllowed(const std::string& resolvedPath); // true when no hook is set