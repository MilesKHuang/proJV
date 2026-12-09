// SquadRunner tests: byte-level parity with the original /bigbang output, plus
// the convergence contract (unanimous / round cap / loop detection). Scripted
// responders, no API. The literals below are the frozen reference bytes.
#include "doctest.h"

#include "core/agent/squad_runner.h"
#include "core/store/config.h"
#include "platform/process/isystem_util.h"
#include "json.hpp"

#include <string>
#include <vector>

namespace {

void ensureSysUtil() {
    static bool once = [] {
        SystemUtil::Init(CreateSystemUtil());
        return true;
    }();
    (void)once;
}

ToolCall makeCall(const std::string& name, const nlohmann::json& args) {
    ToolCall tc;
    tc.id = "call_" + name;
    tc.name = name;
    tc.arguments = args.dump();
    tc.index = 0;
    tc.valid = true;
    return tc;
}
ToolCall turnCall(const std::string& s) {
    return makeCall("bigbang_turn", nlohmann::json{{"statement", s}});
}
ToolCall voteCall(bool agree) {
    nlohmann::json j;
    j["agree"] = agree;
    j["agreed_points"] = nlohmann::json::array();
    j["concerns"] = nlohmann::json::array();
    j["suggested_tweak"] = "none";
    return makeCall("bigbang_vote", j);
}
ToolCall docCall(const std::string& md) {
    return makeCall("write_bigbang_doc", nlohmann::json{{"doc_markdown", md}});
}
ToolCall noCall() {
    ToolCall b;
    b.valid = false;
    return b;
}

std::string lastUser(const std::vector<Message>& msgs) {
    for (auto it = msgs.rbegin(); it != msgs.rend(); ++it)
        if (it->role == "user") return it->content;
    return "";
}

AppConfig testConfig() {
    AppConfig c;
    c.model = "deepseek-flash";
    return c;
}

bool hasEvent(const std::vector<std::string>& ev, const std::string& s) {
    for (const auto& e : ev)
        if (e == s) return true;
    return false;
}

} // namespace

TEST_CASE("squad: round-1 unanimous matches golden bytes + events") {
    ensureSysUtil();

    std::vector<std::string> cap[3];
    std::vector<std::string> events;
    auto role = [&](int i, const char* stmt, bool agree) {
        return [&cap, i, stmt, agree](const std::string& tool, const std::vector<Message>& m) {
            cap[i].push_back(lastUser(m));
            if (tool == "bigbang_turn") return turnCall(stmt);
            if (tool == "bigbang_vote") return voteCall(agree);
            if (tool == "write_bigbang_doc") return docCall("# EXEC");
            return noCall();
        };
    };
    SquadRunner::Callbacks cbs;
    cbs.onEvent = [&events](const std::string& role, const std::string& kind,
                            const std::string& text) {
        events.push_back(role + "|" + kind + "|" + text);
    };

    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    sr.setResponder("sheldon", role(0, "S1", true));
    sr.setResponder("penny", role(1, "P1", true));
    sr.setResponder("leonard", role(2, "L1", true));
    sr.run("bigbang", "T");

    CHECK(cap[0][0] == "Topic: T\n\nCall bigbang_turn with your proposal.");
    CHECK(cap[1][0] == "Topic: T\n\nCall bigbang_turn with your proposal.");
    CHECK(cap[2][0] == "Topic: T\n\n=== Round 1 Integrate "
                       "===\n\nSheldon:\nS1\n\nPenny:\nP1\n\nCall bigbang_turn.");
    CHECK(cap[0][1] ==
          "Topic: T\n\n=== Round 1 Vote ===\n\nProposal under vote:\nL1\n\nFor reference - Sheldon "
          "position:\nS1\n\nFor reference - Penny position:\nP1\n\nCall bigbang_vote.");
    CHECK(cap[2][2] == "Topic: T\n\nFinal approved proposal:\nL1\n\nResidual "
                       "concerns:\n(none)\n\n\n"
                       "FIRST write the deliverable to disk: derive an ASCII slug from the "
                       "topic (lowercase, hyphens, 30 chars max), then md_file action=write "
                       "path=docs/reports/bigbang-<slug>.md; if the file exceeds 8KB, continue "
                       "with action=append chunks, then read the tail back with read_file to "
                       "prove it survived. Only then call write_bigbang_doc with the same "
                       "Markdown.");

    CHECK(sr.converged());
    CHECK(sr.lastRounds() == 1);
    CHECK(hasEvent(events, "Sheldon|message|S1"));
    CHECK(hasEvent(events, "Leonard|message|L1"));
    CHECK(hasEvent(events, "Sheldon|vote|AGREE"));
    CHECK(hasEvent(events, "Leonard|document|# EXEC"));
}

TEST_CASE("squad: round-2 repeat matches golden bytes") {
    ensureSysUtil();

    std::vector<std::string> cap[3];
    int sc = 0, pc = 0, lc = 0;
    auto role = [&](int i, int* counter, const char* pfx) {
        return [&cap, i, counter, pfx](const std::string& tool, const std::vector<Message>& m) {
            cap[i].push_back(lastUser(m));
            if (tool == "bigbang_turn") {
                *counter += 1;
                return turnCall(std::string(pfx) + std::to_string(*counter));
            }
            if (tool == "bigbang_vote") return voteCall(*counter >= 2);
            if (tool == "write_bigbang_doc") return docCall("# EXEC");
            return noCall();
        };
    };
    SquadRunner::Callbacks cbs;
    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    sr.setResponder("sheldon", role(0, &sc, "S"));
    sr.setResponder("penny", role(1, &pc, "P"));
    sr.setResponder("leonard", role(2, &lc, "L"));
    sr.run("bigbang", "T");

    const std::string VS1 = "Sheldon: dissent (concerns: none); tweak: none\n"
                            "Penny: dissent (concerns: none); tweak: none\n"
                            "Leonard: dissent (concerns: none); tweak: none\n";

    CHECK(cap[0][2] == "Topic: T\n\n=== Round 2 ===\n\nLeonard compromise from previous "
                       "round:\nL1\n\nPrevious vote results:\n" +
                           VS1 + "\n\nPenny's previous proposal:\nP1\n\nCall bigbang_turn.");
    CHECK(cap[1][2] == "Topic: T\n\n=== Round 2 ===\n\nLeonard compromise from previous "
                       "round:\nL1\n\nPrevious vote results:\n" +
                           VS1 + "\n\nSheldon's previous proposal:\nS1\n\nCall bigbang_turn.");
    CHECK(cap[2][2] == "Topic: T\n\n=== Round 2 Integrate "
                       "===\n\nSheldon:\nS2\n\nPenny:\nP2\n\nPrevious vote results:\n" +
                           VS1 + "\n\nCall bigbang_turn.");
    CHECK(cap[2][3] ==
          "Topic: T\n\n=== Round 2 Vote ===\n\nProposal under vote:\nL2\n\nFor reference - Sheldon "
          "position:\nS2\n\nFor reference - Penny position:\nP2\n\nCall bigbang_vote.");
    CHECK(cap[2][4] == "Topic: T\n\nFinal approved proposal:\nL2\n\nResidual "
                       "concerns:\n(none)\n\n\n"
                       "FIRST write the deliverable to disk: derive an ASCII slug from the "
                       "topic (lowercase, hyphens, 30 chars max), then md_file action=write "
                       "path=docs/reports/bigbang-<slug>.md; if the file exceeds 8KB, continue "
                       "with action=append chunks, then read the tail back with read_file to "
                       "prove it survived. Only then call write_bigbang_doc with the same "
                       "Markdown.");

    CHECK(sr.converged());
    CHECK(sr.lastRounds() == 2);
}

TEST_CASE("squad: persistent dissent stops at the round cap and still emits a doc") {
    ensureSysUtil();
    int sc = 0, pc = 0, lc = 0;
    auto role = [](int* counter, const char* pfx) {
        return [counter, pfx](const std::string& tool, const std::vector<Message>&) {
            if (tool == "bigbang_turn") {
                *counter += 1;
                return turnCall(std::string(pfx) + std::to_string(*counter));
            }
            if (tool == "bigbang_vote") return voteCall(false); // never agree
            if (tool == "write_bigbang_doc") return docCall("# EXEC");
            return noCall();
        };
    };
    SquadRunner::Callbacks cbs;
    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    sr.setResponder("sheldon", role(&sc, "S"));
    sr.setResponder("penny", role(&pc, "P"));
    sr.setResponder("leonard", role(&lc, "L"));
    sr.run("bigbang", "T");

    CHECK(sr.lastRounds() == 8); // max_rounds from the built-in config
    CHECK_FALSE(sr.converged());
    CHECK_FALSE(sr.lastDoc().empty()); // doc is still produced at the cap
}

TEST_CASE("squad: identical integrator statement twice triggers early stop") {
    ensureSysUtil();
    auto role = [](const std::string& tool, const std::vector<Message>&) {
        if (tool == "bigbang_turn") return turnCall("CONST"); // constant -> loop detect
        if (tool == "bigbang_vote") return voteCall(false);   // never agree
        if (tool == "write_bigbang_doc") return docCall("# EXEC");
        return noCall();
    };
    SquadRunner::Callbacks cbs;
    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    sr.setResponder("sheldon", role);
    sr.setResponder("penny", role);
    sr.setResponder("leonard", role);
    sr.run("bigbang", "T");

    CHECK(sr.lastRounds() == 2); // round-2 leonard == round-1 leonard -> stop
    CHECK(sr.converged());
}

TEST_CASE("squad: a round where every action failed is a wall, an empty round is not") {
    // The rule that stops a squad after one round of 401s instead of ten. Both halves
    // matter, and the second one is the easy mistake: a converge step with nothing to
    // do produces no actions and no errors, and must never stop the run.
    CHECK(roundIsWalled(3, 3));       // every action failed -> stop
    CHECK_FALSE(roundIsWalled(3, 2)); // one succeeded -> keep going
    CHECK_FALSE(roundIsWalled(0, 0)); // nothing ran -> not a wall
    CHECK_FALSE(roundIsWalled(1, 0)); // clean round
}

TEST_CASE("squad: a role's dock cell is the same AgentStatus the main agent publishes") {
    // Design 01, 4.4: one status type for the whole tree. The dock used to read
    // SquadRunner::AgentSnapshot -- a second type saying the same thing, which is how
    // the strip and the status line could disagree about the same agent.
    ensureSysUtil();

    SquadRunner* runner = nullptr;
    std::vector<AgentStatus> during;
    std::vector<AgentStatus> afterTurn;
    SquadRunner::Callbacks cbs;
    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    runner = &sr;
    // After a role's turn: its narration is what the dock shows next, so this is
    // where the text is expected to be there.
    cbs.onEvent = nullptr;
    sr.setCancelProbe(nullptr);
    sr.setResponder("sheldon", [&](const std::string& tool, const std::vector<Message>&) {
        if (during.empty()) during = runner->agentStatuses();
        if (tool == "bigbang_turn") return turnCall("S1");
        if (tool == "bigbang_vote") return voteCall(true);
        if (tool == "write_bigbang_doc") return docCall("# EXEC");
        return noCall();
    });
    sr.setResponder("penny", [&](const std::string& tool, const std::vector<Message>&) {
        if (tool == "bigbang_turn") return turnCall("P1");
        if (tool == "bigbang_vote") return voteCall(true);
        if (tool == "write_bigbang_doc") return docCall("# EXEC");
        return noCall();
    });
    sr.setResponder("leonard", [&](const std::string& tool, const std::vector<Message>&) {
        if (tool == "bigbang_turn") return turnCall("L1");
        if (tool == "bigbang_vote") return voteCall(true);
        if (tool == "write_bigbang_doc") return docCall("# EXEC");
        return noCall();
    });
    sr.run("bigbang", "T");
    // Read once more after the run: the narration each role last produced is what
    // a dock cell keeps showing between turns.
    afterTurn = sr.agentStatuses();

    REQUIRE(during.size() == 3);
    bool sawBusy = false, sawCount = false, sawName = false;
    for (const AgentStatus& s : during) {
        CHECK_FALSE(s.id.empty()); // the roster id the squad dispatches by
        if (s.activity == AgentActivity::Working) sawBusy = true;
        if (s.msgCount > 0) sawCount = true;
        if (!s.displayName.empty()) sawName = true;
    }
    CHECK(sawBusy);  // the role answering right now is "working"
    CHECK(sawCount); // and its conversation is not empty
    CHECK(sawName);  // "Sheldon", not "sheldon"
    bool sawText = false;
    for (const AgentStatus& s : afterTurn)
        if (!s.statusMessage.empty()) sawText = true;
    CHECK(sawText); // the narration the dock shows between turns
    CHECK(sr.converged());
}
