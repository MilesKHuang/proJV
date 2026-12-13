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

TEST_CASE("report turn: with no verb, the first prose answer is the report") {
    // The read-only helper's shape. It used to be nudged with "please call the '' tool",
    // which named nothing: the model complained about an empty tool name and the turn
    // burned iterations it did not have.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    agent.setRoleName("reader");
    agent.setRoleTools({}, {"read_file"}, 4);
    int calls = 0;
    agent.setRoleResponderMulti([&calls](const std::string&, const std::vector<Message>&) {
        ++calls;
        return std::vector<ToolCall>{}; // prose only
    });
    agent.setRoleResponderText([](const std::string&, const std::vector<Message>&) {
        return std::string("a.txt has three lines");
    });

    TurnParams params;
    params.maxToolIters = 4;
    params.submitTool = std::string(); // no verb
    const TurnResult r = agent.runRoleTurn("what is in a.txt?", params);
    CHECK(r.end == TurnEnd::Stopped);
    const bool answered = r.text.find("three lines") != std::string::npos;
    CHECK(answered);
    const bool oneExchange = calls == 1;
    CHECK(oneExchange);
    // And nothing in the transcript asks for a nameless tool.
    bool askedEmpty = false;
    for (const Message& m : agent.getSession().getContextMessages())
        if (m.content.find("call the '' tool") != std::string::npos) askedEmpty = true;
    const bool clean = !askedEmpty;
    CHECK(clean);
}
