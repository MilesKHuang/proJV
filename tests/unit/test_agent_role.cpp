#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/tool/registry.h"
#include "core/tool/tool_paths.h"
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

TEST_CASE("role turn: the fan-out cap refuses the extra targets and says so") {
    // Design 12, section 4.4: a reply may dispatch to at most maxChildren agents
    // (4 by default, never more than 8). Cost grows linearly with fan-out, so the
    // cap is enforced by the mechanism, not by asking the prompt nicely.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("lead");
    agent.setRoleTools({}, {}, 2);
    agent.setToolInterceptor([](const std::string&, const std::string& args) -> std::string {
        return std::string("[error] undicipered: ") + args;
    });
    // One reply that names six different workers: the multi-call seam.
    agent.setRoleResponderMulti([](const std::string&, const std::vector<Message>&) {
        std::vector<ToolCall> calls;
        for (const char* id : {"w1", "w2", "w3", "w4", "w5", "w6"}) {
            ToolCall c;
            c.id = std::string("c_") + id;
            c.name = "request_agent";
            c.arguments = std::string("{\"agent_id\":\"") + id + "\",\"message\":\"go\"}";
            c.valid = true;
            calls.push_back(c);
        }
        return calls;
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 1;
    params.maxChildren = 4;

    const TurnResult r = agent.runRoleTurn("fan out", params);
    // The turn runs out of iterations (no submit call), and the transcript holds the
    // refusals: four dispatched, two refused with the cap in the sentence.
    CHECK(r.end == TurnEnd::IterationsExhausted);
    const std::vector<Message> msgs = agent.getSession().getContextMessages();
    int refused = 0;
    for (const auto& m : msgs)
        if (m.role == "tool" && m.content.find("fan-out limit reached") != std::string::npos)
            ++refused;
    CHECK(refused == 2);
}

TEST_CASE("role turn: the batch write scope is installed for the turn and cleared after") {
    // Design 12, 4.3: the dispatcher declares the files, the mechanism enforces
    // them. Both halves are pinned here -- during the turn the scope is the declared
    // list, and after it no scope is left behind on this thread.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("worker");
    agent.setRoleTools({}, {}, 2);

    bool sawAllowed = false;
    bool sawOther = false;
    agent.setRoleResponder([&](const std::string&, const std::vector<Message>&) {
        sawAllowed = writeScopeAllows("/tmp/batch/a.cpp");
        sawOther = writeScopeAllows("/tmp/batch/other.cpp");
        return makeCall("emit", {{"summary", "done"}});
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 2;
    params.writeFiles = {"/tmp/batch/a.cpp"};

    const TurnResult r = agent.runRoleTurn("do it", params);
    CHECK(r.end == TurnEnd::Stopped);
    CHECK(sawAllowed); // the declared file is writable during the turn
    CHECK_FALSE(sawOther);
    CHECK_FALSE(writeScopeActive()); // and nothing leaks to the next turn
}

TEST_CASE("role turn: a dispatched turn may not dispatch again (depth 1)") {
    // Design 12, 4.4: dispatch is one level deep. Before this it was enforced by
    // construction -- a worker simply never got the tool -- which the next person to
    // hand a worker `request_agent` would have broken silently.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("worker");
    agent.setRoleTools({}, {}, 2);
    agent.setToolInterceptor([](const std::string&, const std::string&) -> std::string {
        return "dispatched";  // would be reached only at depth 0
    });
    agent.setRoleResponder([](const std::string&, const std::vector<Message>&) {
        ToolCall c;
        c.id = "c1";
        c.name = "request_agent";
        c.arguments = "{\"agent_id\":\"w2\",\"message\":\"go\"}";
        c.valid = true;
        return c;
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 1;
    params.maxChildren = 4;
    params.depth = 1;  // this turn was itself dispatched

    agent.runRoleTurn("dispatch again", params);
    const std::vector<Message> msgs = agent.getSession().getContextMessages();
    bool refused = false;
    for (const auto& m : msgs)
        if (m.role == "tool" && m.content.find("may not dispatch further") != std::string::npos)
            refused = true;
    CHECK(refused);
}
