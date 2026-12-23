// The SDK's read-only view of the squad run in flight (design 05, P1).
//
// A host that wants to bind a card or a window to "this run" needs the run's
// identity: which squad, which topic, and the run id stamped on every message the
// run writes. squadRun() answers with a snapshot of exactly that and nothing else,
// checked here before a run, from inside a scripted worker turn (the "during"
// snapshot), and after the run has ended.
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
  "description": "One worker that closes its turn with the verb",
  "tools": ["report"],
  "tool_mode": "auto",
  "max_tool_iters": 2,
  "max_rounds": 1,
  "converge": "none",
  "agents": [{"id": "w", "display_name": "W", "prompt": "w.md"}],
  "round_steps": [
    {"actions": [{"agent": "w", "tool": "report", "capture": "summary", "into": "w",
                  "emit": "message", "message": "say something"}]}
  ]
}
)JSON";

const char* const kVerbSchema =
    R"JSON({"name":"report","parameters":[{"name":"summary","type":"string","required":true}]})JSON";

fs::path writeSquad(const std::string& tag) {
    std::error_code ec;
    const fs::path base = fs::temp_directory_path(ec) / ("projv_squadrun_" + tag);
    fs::remove_all(base, ec);
    fs::create_directories(base / "squads" / "probe" / "tools", ec);
    std::ofstream(base / "squads" / "probe" / "config.json") << kConfig;
    std::ofstream(base / "squads" / "probe" / "tools" / "report.json") << kVerbSchema;
    return base;
}

} // namespace

TEST_CASE("squadRun(): empty before the run, the run's identity during it, empty after") {
    const fs::path base = writeSquad("view");
    projv::SquadRunView during;
    int answered = 0;
    projv::HarnessConfig cfg;
    cfg.workspace = base.string();
    cfg.dirs.root = (base / "projv_files").string();
    cfg.dirs.squads_dir = (base / "squads").string();
    cfg.dirs.sessions_dir = (base / "sessions").string();
    cfg.persistToDisk = true; // the transcript (and its squad_run_id) is read from the DB
    cfg.testResponder = [](const std::vector<projv::TestMessage>&) {
        return projv::TestReply("ok");
    };
    // The worker responder runs INSIDE the squad run, on its turn thread: that is
    // where the "during" snapshot is taken.
    projv::Harness* hp = nullptr;
    cfg.squadResponders.push_back(
        {"w", [&during, &answered, &hp](const std::string& verb,
                                        const std::vector<projv::TestMessage>&) {
             if (hp) during = hp->squadRun();
             ++answered;
             projv::TestReply r;
             r.calls.push_back(projv::ScriptedCall{verb, "{\"summary\":\"done\"}"});
             return r;
         }});

    projv::Harness h(cfg);
    hp = &h;
    REQUIRE(h.ok());

    // Before anything runs: not running, no identity.
    const projv::SquadRunView before = h.squadRun();
    CHECK_FALSE(before.running);
    CHECK(before.name.empty());
    CHECK(before.topic.empty());
    CHECK(before.runId.empty());

    const std::vector<projv::SquadInfo> squads = h.listSquads();
    REQUIRE(squads.size() == 1);
    REQUIRE(h.activate(projv::Func::Squad, squads[0], "probe the run view"));
    h.waitIdle();

    // During the run (read from the worker's own turn).
    CHECK(answered >= 1);
    CHECK(during.running);
    CHECK(during.name == "probe");
    CHECK(during.topic == "probe the run view");
    CHECK(during.runId.rfind("squad-", 0) == 0);
    CHECK(during.runId.size() > 6);

    // The run id is the same one the run's messages carry (ChatItem::squadRunId).
    int runRows = 0, matching = 0;
    for (const projv::ChatItem& c : h.transcriptSince(0)) {
        if (c.squadRunId.empty()) continue;
        ++runRows;
        if (c.squadRunId == during.runId) ++matching;
    }
    CHECK(runRows >= 1);
    CHECK(matching == runRows);

    // After the run: not running, every field cleared.
    const projv::SquadRunView after = h.squadRun();
    CHECK_FALSE(after.running);
    CHECK(after.name.empty());
    CHECK(after.topic.empty());
    CHECK(after.runId.empty());

    std::error_code ec;
    fs::remove_all(base, ec);
}
