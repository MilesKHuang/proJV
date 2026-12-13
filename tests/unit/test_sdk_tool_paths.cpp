// The two places a squad worker's tools can come from (design "SDK", 6.3).
//
// This is the one seam the design calls a product choice rather than a fix:
//
//   path A (default) -- every worker's table is rebuilt at its own boundary, so a
//                       worker does NOT inherit the session's host-supplied tools;
//   path B           -- the workers forward the session's table, so they do.
//
// Both are exercised here with the same squad and the same script, and the observable
// is the host tool's own call counter: A never reaches it, B does. If somebody ever
// "simplifies" the two paths into one, one of these two numbers moves.
#include "doctest.h"

#include <projv/sdk.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

namespace fs = std::filesystem;

namespace {

const char* const kConfig = R"JSON({
  "name": "probe",
  "description": "One worker that can only call the host's tool",
  "tools": ["get_local_time"],
  "tool_mode": "auto",
  "max_tool_iters": 3,
  "max_rounds": 1,
  "converge": "none",
  "agents": [{"id": "w", "display_name": "W", "prompt": "w.md"}],
  "round_steps": [
    {"actions": [{"agent": "w", "tool": "report", "capture": "summary", "into": "w",
                  "emit": "message", "message": "ask the clock"}]}
  ]
}
)JSON";

const char* const kVerbSchema =
    R"JSON({"name":"report","parameters":[{"name":"summary","type":"string","required":true}]})JSON";

fs::path writeSquad(const std::string& tag) {
    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec) / ("projv_ab_" + tag);
    fs::remove_all(base, ec);
    fs::create_directories(base / "squads" / "probe" / "tools", ec);
    std::ofstream(base / "squads" / "probe" / "config.json") << kConfig;
    std::ofstream(base / "squads" / "probe" / "tools" / "report.json") << kVerbSchema;
    return base;
}

// One worker turn: use the host tool, then close with the verb.
projv::TestReply worker(const std::string& verb, const std::vector<projv::TestMessage>& msgs) {
    size_t assistants = 0;
    for (const auto& m : msgs)
        if (m.role == "assistant") ++assistants;
    projv::TestReply r;
    if (assistants == 0)
        r.calls.push_back(projv::ScriptedCall{"get_local_time", "{}"});
    else
        r.calls.push_back(projv::ScriptedCall{verb, "{\"summary\":\"done\"}"});
    return r;
}

int runSquad(bool shareTools, const std::string& tag) {
    const fs::path base = writeSquad(tag);
    int toolCalls = 0;
    projv::HarnessConfig cfg;
    cfg.workspace = base.string();
    cfg.dirs.squads_dir = (base / "squads").string();
    cfg.shareCustomToolsWithChildren = shareTools;
    cfg.customTools.push_back(projv::CustomTool{
        "get_local_time", "Return a fixed string.", {}, [&toolCalls](const std::string&) {
            ++toolCalls;
            return std::string("tick");
        }});
    cfg.testResponder = [](const std::vector<projv::TestMessage>&) {
        return projv::TestReply("ok");
    };
    cfg.squadResponders.push_back({"w", worker});

    projv::Harness h(cfg);
    REQUIRE(h.ok());
    const std::vector<projv::SquadInfo> squads = h.listSquads();
    REQUIRE(squads.size() == 1);
    REQUIRE(h.activate(projv::Func::Squad, squads[0], "probe"));
    h.waitIdle();

    std::error_code ec;
    fs::remove_all(base, ec);
    return toolCalls;
}

} // namespace

TEST_CASE("sdk: path A rebuilds a worker's tools, path B forwards the session's") {
    // A: the worker's table is built at its own boundary -- no host tool in it.
    CHECK(runSquad(false, "rebuild") == 0);
    // B: the same run, told to share the table -- the host tool is callable.
    CHECK(runSquad(true, "forward") == 1);
}
