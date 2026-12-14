// update_memory: one writer of the document format in core/context/memory.h.
#include "tools/agent/memory_tool.h"

#include "platform/app/paths.h"
#include "common/debug_log.h"
#include "common/json_utils.h"
#include "core/tool/registry.h"
#include <algorithm>
#include "platform/fs_compat.h"
#include <fstream>
#include <sstream>
#include <string>
#include <vector>

namespace memory {

void registerMemoryTool(ToolRegistry& registry, const ToolPaths& paths, const std::string& file) {
    ToolDefinition def;
    def.name = "update_memory";
    def.description =
        "Maintain projv_files/memory.md across sessions. Three sections: profile (how the "
        "user works: language, timezone, stack, style, goals -- not private identity), doing "
        "(recent one-line progress by day/project), achievement (verifiable results the user "
        "accepted). Skip architecture, file lists, code, logs, configs. One line per item, "
        "<=120 chars.";
    def.parameters = {
        {"section", "string", "profile | doing | achievement", true},
        {"action", "string", "append (add one item) | replace (rewrite that section)", true},
        {"text", "string",
         "append: one single-line item; replace: the section's complete new body (a - list)",
         true}};

    registry.registerTool(def, [paths, file](const std::string& args) -> std::string {
        const std::string section = extractStringArg(args, "section");
        const std::string action = extractStringArg(args, "action");
        const std::string text = extractStringArg(args, "text");

        const std::string path = memoryPath(file);
        if (path.empty()) return "Error: projv_files directory not found";

        // The only path this tool may ever write, still checked against the
        // session's roots: a session that cannot write projv_files is refused
        // with the same sentence every other tool uses.
        std::string resolved;
        const std::string violation = paths.resolve(path, true, resolved);
        if (!violation.empty()) return violation;

        return applyUpdateToFile(section, action, text, path);
    });
}

} // namespace memory
