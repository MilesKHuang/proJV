#include "tools/agent/absorb_tool.h"

#include "common/json_utils.h"
#include "core/tool/registry.h"
#include "core/tool/tool_paths.h"

#include "platform/fs_compat.h"
#include <sstream>
#include <string>
#include <system_error>
#include <vector>


namespace {

std::string normalize(const std::string& p) {
    // An empty path means "not configured", not "the current directory":
    // fs::absolute(fs::path("")) returns current_path(), which would turn an
    // unset reports folder into the whole project dir.
    if (p.empty()) return std::string();
    try {
        return fs::absolute(fs::path(p)).lexically_normal().string();
    } catch (...) {
        return p;
    }
}

// True when `path` names something inside the daily reports folder. A lexical
// check first (cheap, and it is what the driver's own paths need), then one
// canonical retry for a junction or symlink -- the same two steps
// ToolPaths::resolve() takes, so both guards agree about what "inside" means.
bool underReports(const std::string& path, const std::string& reportsRoot) {
    if (path.empty() || reportsRoot.empty()) return false;
    if (pathIsUnder(normalize(path), reportsRoot)) return true;
    std::error_code ec;
    const fs::path canonical = fs::weakly_canonical(fs::path(path), ec);
    if (ec) return false;
    return pathIsUnder(canonical.string(), reportsRoot);
}

// Same refusal shape as the file tools: the model must not retry this path.
std::string refusal(const std::string& path, const std::string& reportsRoot) {
    return std::string(kWorkspaceViolationPrefix) + " '" + path +
           "' is not inside the daily reports folder.\nabsorb_report only removes files under " +
           reportsRoot +
           " -- routine.json, prompt.md, state.json, db/ and the workspace are out of reach by "
           "design, so this call deleted nothing.";
}

// Two spellings of the same file: Windows is case-insensitive, POSIX is not, and
// pathIsUnder already knows which platform it is running on.
bool samePath(const std::string& a, const std::string& b) {
    return pathIsUnder(a, b) && pathIsUnder(b, a);
}

} // namespace

void registerAbsorbTool(ToolRegistry& registry, std::string reportsRoot) {
    const std::string root = normalize(reportsRoot);
    ToolDefinition def;
    def.name = "absorb_report";
    def.description =
        "Report automation, for the daily pane: hand the child reports to the parent report "
        "that just absorbed them. Call it once, after writing the parent, with the parent path "
        "and the children listed for this run. A child is deleted only when the parent exists "
        "and is not empty, and only under projv_files/daily/reports; nothing else in the daily "
        "folder can be touched, which is why no approval is asked.";
    def.parameters = {
        {"parent", "string",
         "Absolute path of the parent report. It must already exist and be non-empty: this "
         "call is the step AFTER writing it.",
         true},
        {"children", "array",
         "Absolute paths of the child reports this parent absorbed, one entry per file. A "
         "single string is accepted too.",
         true}};

    registry.registerTool(def, [root](const std::string& args) -> std::string {
        if (root.empty())
            return "Error: absorb_report has no reports folder configured in this session. "
                   "Nothing was deleted.";

        const std::string parentArg = extractStringArg(args, "parent");
        const std::vector<std::string> childArgs = extractStringArrayArg(args, "children");
        if (parentArg.empty())
            return "Error: missing 'parent' -- the absolute path of the report you just wrote. "
                   "Nothing was deleted.";
        if (childArgs.empty())
            return "Error: missing 'children' -- one path per absorbed report. If this run has "
                   "no child reports, do not call absorb_report at all. Nothing was deleted.";
        if (!underReports(parentArg, root)) return refusal(parentArg, root);

        const std::string parent = normalize(parentArg);
        {
            std::error_code ec;
            if (!fs::is_regular_file(parent, ec))
                return "Error: the parent report does not exist yet: " + parent +
                       "\nWrite it first (md_file / write_file), then call absorb_report. "
                       "Nothing was deleted.";
            const auto size = fs::file_size(parent, ec);
            if (ec || size == 0)
                return "Error: the parent report is empty: " + parent +
                       "\nAn empty file is what a failed run leaves behind, and the children "
                       "still hold the only copy of that data. Nothing was deleted.";
        }

        // Every child is checked before the first removal: one path outside the
        // reports folder refuses the whole call, so a partial absorb is impossible.
        std::vector<std::string> targets;
        targets.reserve(childArgs.size());
        for (const auto& raw : childArgs) {
            if (!underReports(raw, root)) return refusal(raw, root);
            const std::string child = normalize(raw);
            if (samePath(child, parent))
                return "Error: the parent report is listed as one of its own children: " + child +
                       "\nNothing was deleted.";
            std::error_code ec;
            if (fs::is_directory(child, ec))
                return "Error: '" + child +
                       "' is a directory. absorb_report removes files only. Nothing was deleted.";
            targets.push_back(child);
        }

        size_t deleted = 0, absent = 0, failed = 0;
        std::ostringstream log;
        for (const auto& child : targets) {
            std::error_code ec;
            if (!fs::is_regular_file(child, ec)) {
                ++absent;
                log << "- " << child << " (already gone)\n";
                continue;
            }
            const auto size = fs::file_size(child, ec);
            if (fs::remove(child, ec) && !ec) {
                ++deleted;
                log << "- " << child << " (" << size << " bytes)\n";
            } else {
                ++failed;
                log << "- " << child << " (NOT deleted: " << (ec ? ec.message() : "refused")
                    << ")\n";
            }
        }

        std::ostringstream out;
        out << "Absorbed into " << parent << "\n";
        out << "deleted " << deleted << " of " << targets.size() << " child report(s)";
        if (absent) out << ", " << absent << " already gone";
        if (failed) out << ", " << failed << " NOT deleted";
        out << "\n";
        out << log.str();
        if (failed)
            out << "The parent report is written, so this is not a lost run: a child that could "
                   "not be deleted is simply absorbed again next time.\n";
        return out.str();
    });
}
