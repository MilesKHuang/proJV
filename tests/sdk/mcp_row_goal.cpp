// goal: the MCP row a dialog paints -- a configured server is a row even before it runs.
//
// This is the regression that emptied the F5 panel: the snapshot was built from
// `serverPurposes()` (the servers that had finished their handshake), so a fresh session
// showed nothing, and `enabled` was hard-coded true, so the first toggle switched a server
// off for good. A configured-but-disabled server pins both, and needs no process or key.
#include "support.h"

#include <fstream>

namespace {

void writeConfig(const std::filesystem::path& file, bool enabled) {
    std::ofstream out(file);
    out << R"({"servers":[{"name":"quiet","command":"cmd","args":[],"enabled":)"
        << (enabled ? "true" : "false") << R"(,"trusted":true,"description":"a test server"}]})";
}

} // namespace

int main() {
    ex::Checks c;
    const std::filesystem::path root = ex::tmpDir("projv_mcp_row_goal");
    writeConfig(root / "mcp.json", /*enabled=*/false);

    projv::HarnessConfig cfg;
    cfg.workspace = root.string();
    cfg.dirs.root = root.string();
    cfg.dirs.mcp_file = (root / "mcp.json").string();
    cfg.testResponder = [](const std::vector<projv::TestMessage>&) {
        return projv::TestReply("ok");
    };
    projv::Harness h(cfg);
    c.check(h.ok(), "harness initialized");

    const std::vector<projv::McpServerState> rows = h.mcpServers();
    c.check(rows.size() == 1, "one configured server is one row");
    if (!rows.empty()) {
        c.check(rows[0].name == "quiet", "the row carries the configured name");
        c.check(rows[0].description == "a test server", "and its description");
        // The two fields the dialog toggles with: hard-coding them was the bug.
        c.check(rows[0].enabled == false, "a disabled server reports disabled");
        c.check(rows[0].trusted == true, "and its trust as configured");
    }

    // And a disabled server offers no tools, so the row is honest about what is running.
    if (!rows.empty()) c.check(rows[0].tools.empty(), "nothing is registered for it");
    return c.exitCode("mcp_row_goal");
}
