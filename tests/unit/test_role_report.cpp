// proJV tests -- a report turn with no submit verb says so, and asks for prose.
//
// The fan-out's helpers are read-only: their whitelist holds no verb to call, so the
// turn ends with an answer written in prose. The loop used to assume every report turn
// has a verb, and both of its messages printed an empty name:
//
//   "Tool budget nearly exhausted (...). Stop exploring and call the '' tool now"
//   "[no report] '' ran out of tool budget (4 iterations) and never called ''"
//
// The first one is worse than useless -- the model is told to call a tool that has no
// name, keeps exploring, and the second message is what the caller sees. These cases
// pin the wording on both paths, with and without a verb.
#include "doctest.h"

#include "core/agent/agent.h"

#include <string>

namespace {

// The nudge and the final marker both live in the turn loop, so the cheapest way to
// see them without a model is to let the turn run out of iterations immediately:
// maxToolIters = 1 with a responder that always returns a tool call.
ToolCall readCall() {
    ToolCall c;
    c.id = "c1";
    c.name = "read_file";
    c.arguments = "{\"path\":\"a.txt\"}";
    c.valid = true;
    return c;
}

} // namespace

TEST_CASE("report turn: running out of budget without a verb names the helper, not ''") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    agent.setRoleName("reader");
    agent.setRoleTools({}, {"read_file"}, 1);
    agent.setRoleResponder(
        [](const std::string&, const std::vector<Message>&) { return readCall(); });

    TurnParams params;
    params.maxToolIters = 1;
    params.submitTool = std::string(); // no verb: the read-only helper's shape
    const TurnResult r = agent.runRoleTurn("look at a.txt", params);
    CHECK(r.end == TurnEnd::IterationsExhausted);
    const bool namesWho = r.text.find("'reader'") != std::string::npos;
    CHECK(namesWho);
    const bool noEmptyVerb = r.text.find("''") == std::string::npos;
    CHECK(noEmptyVerb);
    const bool saysWhy = r.text.find("never answered") != std::string::npos;
    CHECK(saysWhy);
}

TEST_CASE("report turn: with a verb, the marker still names the tool it wanted") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    agent.setRoleName("worker");
    agent.setRoleTools({}, {"read_file"}, 1);
    agent.setRoleResponder(
        [](const std::string&, const std::vector<Message>&) { return readCall(); });

    TurnParams params;
    params.maxToolIters = 1;
    params.submitTool = "emit";
    const TurnResult r = agent.runRoleTurn("do the thing", params);
    CHECK(r.end == TurnEnd::IterationsExhausted);
    const bool namesTool = r.text.find("'emit'") != std::string::npos;
    CHECK(namesTool);
}
