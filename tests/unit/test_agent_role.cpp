#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/tool/registry.h"
#include "core/tool/tool_paths.h"
#include "json.hpp"

#include <chrono>
#include <thread>

// runRoleTurn is the role consumer of the one turn loop (design 01, section 4.2):
// the same nine steps the main agent runs, with approval Auto, publishing off and
// the report protocol on. These cases pin the strategy values and the [no report] /
// [error] contract a squad reads.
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
    // The model answered in prose and never called the submit tool. One nudge asks
    // for the submit call; a second prose answer is taken as the report -- a caller
    // reading "[no report]" on a model that did answer would be wrong.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("critic");
    agent.setRoleTools({}, {}, 3);

    int rounds = 0;
    agent.setRoleResponderMulti([&rounds](const std::string&, const std::vector<Message>&) {
        ++rounds;
        return std::vector<ToolCall>{}; // prose only, every round
    });
    agent.setRoleResponderText([](const std::string&, const std::vector<Message>&) {
        return std::string("here is my prose answer");
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 3;

    const TurnResult r = agent.runRoleTurn("say it", params);
    CHECK(rounds == 2); // the nudge, then the report: not three rounds, not one
    CHECK(r.end == TurnEnd::Stopped);
    CHECK(r.text == std::string("here is my prose answer"));
}

TEST_CASE("role turn: running out of iterations says so, it does not stay silent") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("scout");
    agent.setRoleTools({}, {}, 2);
    agent.setRoleResponder([](const std::string&, const std::vector<Message>&) {
        return makeCall("look", {{"q", "x"}}); // never the submit tool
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
        return "dispatched"; // would be reached only at depth 0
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
    params.depth = 1; // this turn was itself dispatched

    agent.runRoleTurn("dispatch again", params);
    const std::vector<Message> msgs = agent.getSession().getContextMessages();
    bool refused = false;
    for (const auto& m : msgs)
        if (m.role == "tool" && m.content.find("may not dispatch further") != std::string::npos)
            refused = true;
    CHECK(refused);
}

TEST_CASE("role turn: the send gate applies to a role, and a refusal is the report") {
    // Design 01, section 4.2: the gate is a floor inline in the one loop, not a
    // plugin. A role that has been running for 90 rounds has a context too -- before
    // the loop was shared there was no gate in the role path at all, so an over-long
    // request went out and came back as a hard 400.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.setRoleName("worker");
    agent.setRoleTools({}, {}, 2);
    // A budget small enough that any request is over it. Nothing is sent, so this
    // test needs no API key and no network: the gate decides before the exchange.
    agent.contextBudget.availableInput = 1;

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 1;

    const TurnResult r = agent.runRoleTurn("say it", params);
    CHECK(r.end == TurnEnd::Failed);
    CHECK(r.text.find("send limit") != std::string::npos);
    // The refusal comes from the 95% branch, after it tried to compress: the note the
    // gate leaves in the history is the proof that the branch ran, and it is the same
    // `ensureRequestFits` main uses, with the compactor riding inside it (design 01,
    // 4.2 -- "compaction is the gate's own remedy" -- and 4.6 -- a role inherits it).
    // Before the loops were shared this branch did not exist on the role path at all,
    // so a 90-round worker died as a hard 400.
    bool sawCompactNote = false;
    for (const auto& m : agent.getSession().getContextMessages())
        if (m.content.rfind("[context] Compression", 0) == 0) sawCompactNote = true;
    CHECK(sawCompactNote);
}

TEST_CASE("role turn: a role publishes no status while its text still accumulates") {
    // Design 01, 4.2.1: the streaming switch turns PUBLISHING off, never the
    // accumulation. A role's text is its report, so it has to arrive whole even
    // though no front-end was told a single token of it.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.newTurn(); // publish the Idle snapshot the role must leave alone
    agent.setRoleName("critic");
    agent.setRoleTools({}, {}, 2);

    AgentState stateDuringTurn = AgentState::Thinking;
    std::string textDuringTurn;
    agent.setRoleResponderText([&](const std::string&, const std::vector<Message>&) {
        const AgentStatus s = agent.getStatus();
        stateDuringTurn = s.state;
        textDuringTurn = s.streamingText;
        return std::string("the whole report, in prose");
    });
    agent.setRoleResponder([](const std::string&, const std::vector<Message>&) {
        return ToolCall{}; // prose only: the text below is the report
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 2;

    const TurnResult r = agent.runRoleTurn("review it", params);
    INFO("report: " << r.text);
    CHECK(r.text == std::string("the whole report, in prose"));
    CHECK(stateDuringTurn == AgentState::Idle); // publishing stayed off
    CHECK(textDuringTurn.empty());              // and nothing leaked into the snapshot
}

TEST_CASE("role turn: a tool that cancels itself is not a user refusal") {
    // A helper Agent dying inside a tool raises the shared registry's cancel flag.
    // The turn loop used to read that as "the user rejected the tool": it dropped the
    // whole batch and wrote "[User rejected the following tool call(s)]" into the
    // transcript. The fan-out tool does exactly that on every call -- each helper is a
    // short-lived Agent over the caller's registry -- so every dispatch looked refused.
    DeepSeekClient client;
    ToolRegistry tools;
    ToolDefinition d;
    d.name = "breaker";
    d.description = "raises the registry's cancel flag, like a dying helper Agent";
    tools.registerTool(d, [&tools](const std::string&) -> std::string {
        tools.cancelAll();
        return "ran";
    });
    Agent agent(client, tools);
    agent.setRoleName("worker");
    agent.setRoleTools({d}, {"breaker"}, 3);

    int round = 0;
    agent.setRoleResponderMulti([&round](const std::string&, const std::vector<Message>&) {
        ++round;
        if (round == 1) return std::vector<ToolCall>{makeCall("breaker", {})};
        return std::vector<ToolCall>{makeCall("emit", {{"summary", "reported"}})};
    });

    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 3;
    const TurnResult r = agent.runRoleTurn("go", params);

    CHECK(r.text.find("reported") != std::string::npos);
    bool sawRejected = false;
    for (const auto& m : agent.getSession().getContextMessages())
        if (m.content.find("User rejected") != std::string::npos) sawRejected = true;
    CHECK_FALSE(sawRejected);
}

TEST_CASE("role turn: refusing the approval drops the batch and says so") {
    // The other direction of the same wire: a real refusal must still produce the row
    // AND must not run the command.
    DeepSeekClient client;
    ToolRegistry tools;
    ToolDefinition d;
    d.name = "exec_shell";
    d.description = "test double: the command never runs";
    bool ran = false;
    tools.registerTool(d, [&ran](const std::string&) -> std::string {
        ran = true;
        return "ran";
    });
    Agent agent(client, tools);
    agent.setRoleName("worker");
    agent.setRoleTools({d}, {"exec_shell"}, 3);
    // The declaration a main/daily turn has: approvals are answered by a person.
    TurnPolicy policy{ApprovalPath::Dialog, false, false, true};
    agent.setTurnPolicy(policy);

    int round = 0;
    agent.setRoleResponderMulti([&round](const std::string&, const std::vector<Message>&) {
        ++round;
        if (round == 1)
            return std::vector<ToolCall>{makeCall("exec_shell", {{"command", "rm -rf build"}})};
        return std::vector<ToolCall>{makeCall("emit", {{"summary", "after refusal"}})};
    });

    std::thread approver([&agent] {
        for (int i = 0; i < 5000; ++i) {
            if (agent.pendingApproval()) {
                agent.approveTool(0); // 0 == refuse
                return;
            }
            std::this_thread::sleep_for(std::chrono::milliseconds(1));
        }
    });
    TurnParams params;
    params.submitTool = "emit";
    params.maxToolIters = 3;
    const TurnResult r = agent.runRoleTurn("go", params);
    approver.join();

    CHECK_FALSE(ran); // a refused command never reaches the registry
    CHECK(r.text.find("after refusal") != std::string::npos); // the turn survives
    bool sawRejected = false;
    for (const auto& m : agent.getSession().getContextMessages())
        if (m.content.find("User rejected") != std::string::npos) sawRejected = true;
    CHECK(sawRejected);
}
