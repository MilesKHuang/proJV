#include "core/agent/readonly_tools.h"

namespace readonly_tools {

const std::vector<std::string>& names() {
    // Read a path, list entries, find files, search content, and the two network
    // tools that write nothing locally. Six, and adding a seventh is a decision
    // somebody has to defend in review.
    static const std::vector<std::string> kNames = {"read_file",  "list_dir",   "file_search",
                                                    "grep_files", "web_search", "fetch_url"};
    return kNames;
}

bool has(const std::string& toolName) {
    for (const auto& n : names())
        if (n == toolName) return true;
    return false;
}

} // namespace readonly_tools
