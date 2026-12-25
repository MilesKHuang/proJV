// E6 -- a multi-agent workflow with no Harness at all (design 9, path B).
//
//   ToolTable tools;              // the host's own table
//   SquadRunner sr(cfg, &tools);  // no session, no database, no turn loop of ours
//   sr.run("counting", "count 1..10");
//
// The job is counting on purpose: three workers report consecutive ranges, the
// supervisor adds them up, so "no gaps, no overlaps, the sum is right" is arithmetic
// rather than a model being clever -- it measures the ORCHESTRATOR.
//
// It also pins path B (design 6.3): the workers have no tools of their own, they
// forward the table they were handed. If that broke, report_numbers would never run.
#include "support.h"

#include <algorithm>

namespace {

// A squad is a folder, so the example reads one instead of embedding its JSON. The
// config is data, not code: `examples/data/counting/`.
void installSquad(const std::filesystem::path& root) {
    std::error_code ec;
    std::filesystem::create_directories(root, ec);
    std::filesystem::copy(PROJV_EXAMPLE_DATA_DIR "/counting", root / "counting",
                          std::filesystem::copy_options::recursive, ec);
}

struct Range {
    int from = 0;
    int to = 0;
};

} // namespace

int main(int argc, char** argv) {
    ex::Checks t;
    const auto ws = ex::tmpDir("projv_e6_squad");
    installSquad(ws / "squads");

    // The host's one capability, and the record of what it was asked.
    std::vector<Range> reported;
    projv::ToolTable tools;
    tools.registerTool(
        {"report_numbers",
         "Report the range of integers this worker counted.",
         {{"from", "integer", "first integer", true}, {"to", "integer", "last integer", true}},
         [&reported](const std::string& args) {
             Range r;
             // This file writes the arguments itself, so the shape is known.
             std::sscanf(args.c_str(), "{\"from\":%d,\"to\":%d}", &r.from, &r.to);
             reported.push_back(r);
             return std::to_string(r.from) + "-" + std::to_string(r.to);
         }});

    projv::HarnessConfig cfg;
    cfg.workspace = ws.string();
    cfg.dirs.squads_dir = (ws / "squads").string();
    if (argc > 1) cfg.apiKey = argv[1];

    projv::SquadRunner sr(cfg, &tools, "count 1..10, one range per worker");
    std::vector<projv::SquadRoleEvent> events;
    sr.onEvent = [&events](const projv::SquadRoleEvent& e) { events.push_back(e); };

    // Each worker reports its own range through the tool, then closes with the verb;
    // the supervisor adds up what arrived.
    const std::vector<std::pair<std::string, Range>> assignment = {
        {"w1", {1, 3}}, {"w2", {4, 6}}, {"w3", {7, 10}}};
    for (const auto& [id, range] : assignment)
        sr.setResponder(id, [range, &reported](const std::string& verb,
                                               const std::vector<projv::TestMessage>&) {
            for (const auto& got : reported)
                if (got.from == range.from && got.to == range.to) {
                    projv::TestReply done;
                    done.calls.push_back({verb, "{\"summary\":\"reported\"}"});
                    return done;
                }
            projv::TestReply r;
            r.calls.push_back({"report_numbers", "{\"from\":" + std::to_string(range.from) +
                                                     ",\"to\":" + std::to_string(range.to) + "}"});
            return r;
        });
    sr.setResponder(
        "boss", [&reported](const std::string& verb, const std::vector<projv::TestMessage>&) {
            long long total = 0;
            for (const auto& r : reported)
                for (int i = r.from; i <= r.to; ++i)
                    total += i;
            projv::TestReply reply;
            reply.calls.push_back({verb, "{\"summary\":\"total=" + std::to_string(total) + "\"}"});
            return reply;
        });

    sr.run("counting", "count 1..10");

    // The assertion: the table was really used, and the arithmetic is right.
    t.check(reported.size() == 3, "all three workers reached report_numbers (path B)");
    std::sort(reported.begin(), reported.end(),
              [](const Range& a, const Range& b) { return a.from < b.from; });
    bool tiled = !reported.empty() && reported.front().from == 1 && reported.back().to == 10;
    long long sum = 0;
    int covered = 0;
    for (size_t i = 0; i < reported.size(); ++i) {
        covered += reported[i].to - reported[i].from + 1;
        for (int n = reported[i].from; n <= reported[i].to; ++n)
            sum += n;
        if (i > 0 && reported[i].from != reported[i - 1].to + 1) tiled = false;
    }
    t.check(tiled, "no gap and no overlap: the ranges tile 1..10");
    t.check(covered == 10, "exactly ten integers were reported");
    t.check(sum == 55, "the sum is 55");
    if (argc == 1) {
        t.check(sr.lastDoc().find("total=55") != std::string::npos,
                "the supervisor's document carries the sum");
        bool document = false;
        for (const auto& e : events)
            document |= e.kind == "document";
        t.check(document, "the document came out as a squad event");
    }

    std::error_code ec;
    std::filesystem::remove_all(ws, ec);
    return t.exitCode("e6");
}
