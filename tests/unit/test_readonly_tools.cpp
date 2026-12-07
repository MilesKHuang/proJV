#include "doctest.h"

#include "core/agent/readonly_tools.h"

TEST_CASE("readonly tools: exactly the six that write nothing") {
    CHECK(readonly_tools::names().size() == 6);
    for (const char* n : {"read_file", "list_dir", "file_search", "grep_files", "web_search",
                          "fetch_url"})
        CHECK_MESSAGE(readonly_tools::has(n), n);
}

TEST_CASE("readonly tools: a shell is not read-only, whatever the command") {
    // Design 12, 3c: `exec_shell` can write anything the user can, so a "read-only"
    // agent holding it would be a lie. `task_output` is out too -- a sub-agent owns
    // no background tasks. Both are pinned here so the whitelist cannot grow by
    // accident when someone adds a tool to the registry.
    for (const char* n : {"exec_shell", "task_output", "write_file", "edit_file", "md_file",
                          "format_file", "update_memory", "absorb_report", ""})
        CHECK_MESSAGE(!readonly_tools::has(n), n);
}
