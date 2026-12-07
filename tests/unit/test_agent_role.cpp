#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/tool/registry.h"
#include "json.hpp"

// runRoleTurn is the port of SubAgent::turn() onto Agent (design 12, stage 2b). It
// has no caller yet, so this test is the only thing that proves the port works
// before the runner switches types: if the swap goes red later, the port is not the
// suspect.
namespace {

ToolCall makeCall(const std::string& name, const nlohmann::json& args) {
    ToolCall c;
    c.id = "call_1";
    c.name = name;
    c.arguments = args.dump();
    c.valid = true;
    return c;
}

} // namespace

TEST_CASE("role turn: a scripted submit call comes back as the report") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);

    agent.setRoleName("writer");
    agent.setRoleSystemPrompt("You are a writer.");
    agent.setRoleTools({}, {}, 4);
    agent.setRoleResponder([](const std::string&, const std::vector<Message>&) {
        return makeCall("emit", {{"summary", "done"}});
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 4;

    const TurnResult r = agent.runRoleTurn("say it", params);
    CHECK(r.end == TurnEnd::Stopped);
    CHECK(r.text.find("\"summary\":\"done\"") != std::string::npos);
    CHECK(agent.roleMessageCount() > 0);
    CHECK(agent.roleLastIterations() == 1);
}

TEST_CASE("role turn: prose with no tool call is nudged once, then reported") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("critic");
    agent.setRoleTools({}, {}, 3);

    int n = 0;
    agent.setRoleResponder([&n](const std::string&, const std::vector<Message>&) {
        ++n;
        // First answer is prose only; the nudge has no responder answer, so the
        // second call submits.
        if (n == 1) return ToolCall{};
        return makeCall("emit", {{"summary", "second try"}});
    });
    agent.setRoleResponderText([&n](const std::string&, const std::vector<Message>&) {
        return n == 1 ? std::string("here is my prose answer") : std::string();
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 3;

    const TurnResult r = agent.runRoleTurn("say it", params);
    CHECK(n >= 2);
    CHECK(r.end == TurnEnd::Stopped);
    CHECK(r.text.find("second try") != std::string::npos);
}

TEST_CASE("role turn: running out of iterations says so, it does not stay silent") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("scout");
    agent.setRoleTools({}, {}, 2);
    agent.setRoleResponder([](const std::string&, const std::vector<Message>&) {
        return makeCall("look", {{"q", "x"}});  // never the submit tool
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 2;

    const TurnResult r = agent.runRoleTurn("look around", params);
    CHECK(r.end == TurnEnd::IterationsExhausted);
    CHECK(r.text.find("[no report]") == 0);
}
