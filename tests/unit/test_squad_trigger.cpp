// Tests for the squad trigger chain (doc 02):
//   - "/<squad> <topic>" resolution rules (squad_trigger::parse)
//   - SquadRunner::setCancelProbe: an external cancel source stops the run
//   - the run_squad invariant: no events -> the agent still gets lastDoc()
#include "doctest.h"

#include "core/agent/squad_runner.h"
#include "core/agent/squad_trigger.h"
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

AppConfig testConfig() {
    AppConfig c;
    c.model = "deepseek-v4-flash";
    return c;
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

std::vector<std::string> installed() {
    return {"bigbang", "monica"};
}

// Scripted bigbang run: every role answers in one round and converges, so the
// document tool fires and lastDoc() is set. No API, no key needed.
void scriptBigbang(SquadRunner& sr, const std::string& doc) {
    auto responder = [doc](const std::string& tool, const std::vector<Message>&) {
        if (tool == "bigbang_turn")
            return makeCall("bigbang_turn", nlohmann::json{{"statement", "S"}});
        if (tool == "bigbang_vote") {
            nlohmann::json v;
            v["agree"] = true;
            v["agreed_points"] = nlohmann::json::array();
            v["concerns"] = nlohmann::json::array();
            v["suggested_tweak"] = "none";
            return makeCall("bigbang_vote", v);
        }
        return makeCall("write_bigbang_doc", nlohmann::json{{"doc_markdown", doc}});
    };
    sr.setResponder("sheldon", responder);
    sr.setResponder("penny", responder);
    sr.setResponder("leonard", responder);
}

// Minimal single-role script for the cancel-probe test (never reached).
void scriptSheldonOnly(SquadRunner& sr) {
    sr.setResponder("sheldon", [](const std::string&, const std::vector<Message>&) {
        return makeCall("bigbang_turn", nlohmann::json{{"statement", "S"}});
    });
}

} // namespace

TEST_CASE("trigger: /<installed> <topic> fires") {
    const auto r = squad_trigger::parse("/monica D:\\ws\\proj", installed());
    CHECK(r.kind == squad_trigger::Result::Kind::Trigger);
    CHECK(r.name == "monica");
    CHECK(r.topic == "D:\\ws\\proj");
}

TEST_CASE("trigger: case-insensitive on the skill name only") {
    const auto r = squad_trigger::parse("/Monica Tidy Up", installed());
    CHECK(r.kind == squad_trigger::Result::Kind::Trigger);
    CHECK(r.name == "monica");
    CHECK(r.topic == "Tidy Up");
}

TEST_CASE("trigger: /squad lists squads, /skill lists or injects market skills") {
    // Two species since design 13: an orchestration is listed by /squad, a market
    // skill by /skill, and a skill is injected by name.
    CHECK(squad_trigger::parse("/squad", installed()).kind == squad_trigger::Result::Kind::List);
    CHECK(squad_trigger::parse("/skill", installed()).kind ==
          squad_trigger::Result::Kind::SkillList);
    CHECK(squad_trigger::parse("/skills", installed()).kind ==
          squad_trigger::Result::Kind::SkillList);

    const std::vector<std::string> skills = {"pdf-extract"};
    const auto inject = squad_trigger::parse("/skill pdf-extract read it", installed(), skills);
    CHECK(inject.kind == squad_trigger::Result::Kind::SkillTrigger);
    CHECK(inject.name == "pdf-extract");
    CHECK(inject.topic == "read it");
}

TEST_CASE("trigger: unknown names pass through as ordinary messages") {
    // The whole point of the "/" domain: nothing is ever intercepted with an
    // error, so natural text and paths keep working.
    const char* lines[] = {
        "/mica hey",           // typo / unknown skill
        "/usr/bin/env python", // absolute path
        "//just a comment",    // C++ comment
        "./relative/path.txt", // relative path
        "/clear",              // reserved backend command
        "/help",
        "/workspace",
        "/compress",
        "no slash at all",
        "/" // bare slash
    };
    for (const char* line : lines) {
        const auto r = squad_trigger::parse(line, installed());
        CHECK_MESSAGE(r.kind == squad_trigger::Result::Kind::None, line);
    }
}

TEST_CASE("trigger: reserved commands win over a shadowing skill folder") {
    const std::vector<std::string> shadowed = {"clear", "help"};
    CHECK(squad_trigger::parse("/clear", shadowed).kind == squad_trigger::Result::Kind::None);
    CHECK(squad_trigger::parse("/help", shadowed).kind == squad_trigger::Result::Kind::None);
    CHECK(squad_trigger::isReservedCommand("compress"));
    CHECK_FALSE(squad_trigger::isReservedCommand("monica"));
}

TEST_CASE("trigger: empty topic is reported, not guessed") {
    const auto r = squad_trigger::parse("/monica", installed());
    CHECK(r.kind == squad_trigger::Result::Kind::Trigger);
    CHECK(r.topic.empty());
}

TEST_CASE("cancel probe: an external flag stops the run at the first boundary") {
    ensureSysUtil();

    SquadRunner::Callbacks cbs;
    std::string progress;
    cbs.onProgress = [&progress](const std::string& s) { progress = s; };

    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    // If the probe is ignored, the scripted responders would run to completion.
    scriptSheldonOnly(sr);
    sr.setCancelProbe([]() { return true; });
    sr.run("bigbang", "T");

    CHECK(sr.lastRounds() == 0); // nothing ran
    CHECK_FALSE(sr.converged());
    CHECK(progress == "Cancelled");
}

TEST_CASE("cancel probe: a false probe lets the run proceed") {
    ensureSysUtil();

    SquadRunner::Callbacks cbs;
    std::string progress;
    cbs.onProgress = [&progress](const std::string& s) { progress = s; };

    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    scriptBigbang(sr, "# DOC");
    int probeCalls = 0;
    sr.setCancelProbe([&probeCalls]() {
        ++probeCalls;
        return false;
    });
    sr.run("bigbang", "T");

    CHECK(probeCalls > 0);
    CHECK(sr.lastDoc() == "# DOC");
}

TEST_CASE("run_squad invariant: no onEvent still yields the final document") {
    ensureSysUtil();

    std::vector<std::string> events;
    SquadRunner::Callbacks cbs;
    // onEvent deliberately empty -- this is exactly what the run_squad tool
    // executor does so squad chatter never enters the main session.
    cbs.onEvent = [&events](const std::string& role, const std::string& kind,
                            const std::string& text) {
        events.push_back(role + "|" + kind + "|" + text);
    };

    SquadRunner sr(testConfig(), nullptr, cbs, "", PROJV_EXAMPLE_SQUADS_DIR);
    scriptBigbang(sr, "# EXEC DOC");
    sr.run("bigbang", "T");

    CHECK(sr.lastDoc() == "# EXEC DOC");
    CHECK(sr.converged());
}
