// The rule the user asked to have pinned: a checklist that HAD work and is then archived
// must end the wish with "todo:done" -- not with "idle", and not after two idle passes.
//
// Why this test exists: one session archived the list three times and the wish still did
// not end (the idle line kept arriving). Either the rule is wrong or that session ran
// something else. This decides it at the state-machine level, without a model:
//
//   pass 1  the model creates a checklist with open items   -> sawTodo must become true
//   pass 2  it finishes the work and archives the list       -> the list is empty
//   pass 3  it says nothing and calls no tool                -> todo:done, not idle
//
// No network, no turn loop: `endWishPass()` is exactly what the loop calls at the end of
// a pass, and `wishStopReason()` is exactly the predicate that decides.
#include "doctest/doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/agent/wish.h"
#include "core/context/todo.h"
#include "core/tool/registry.h"

namespace {

std::string todo(ToolRegistry& tools, const std::string& args) {
    return tools.execute("update_todo", args);
}

// Walk passes until the wish says why it stops (or three passes have gone by), and
// return that reason. Two is the idle ceiling, so three is enough to reach a verdict.
std::string stopAfterPasses(Agent& agent) {
    for (int i = 0; i < 3; ++i) {
        const Wish w = agent.endWishPass();
        const std::string reason = agent.wishStopReason(w);
        if (!reason.empty()) return reason;
    }
    return std::string();
}

} // namespace

TEST_CASE("wish: an archived checklist ends the wish with todo:done, not with idle") {
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    agent.startWish("finish the parser");

    // --- pass 1: a checklist with open items exists at the end of the pass ---------
    todo(tools, R"({"action":"init","tasks":"1. [ ] parse numbers\n2. [ ] parse strings"})");
    REQUIRE(agent.hasUnfinishedTodo());
    const Wish afterWork = agent.endWishPass();
    CHECK(agent.wishSnapshot().sawTodo);      // "there was something to finish"
    CHECK(agent.wishStopReason(afterWork).empty()); // a working pass ends nothing

    // --- pass 2: the work is done and the list is archived ------------------------
    // The first `done` with open items only asks for confirmation; the second archives.
    todo(tools, R"({"action":"done"})");
    todo(tools, R"({"action":"done"})");
    CHECK_FALSE(agent.hasUnfinishedTodo());

    // --- pass 3: no tool call at all ---------------------------------------------
    CHECK(stopAfterPasses(agent) == "todo:done");
}

TEST_CASE("wish: a checklist built and cleared in ONE pass is not a finished wish") {
    // The other half of the rule, and the reason `sawTodo` exists: a list created and
    // emptied inside one pass never showed real work, so "the list is empty" must not be
    // a completion signal. The idle rule is then the forcing function.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    agent.startWish("look busy");

    todo(tools, R"({"action":"init","tasks":"1. [ ] one thing"})");
    todo(tools, R"({"action":"done"})");
    todo(tools, R"({"action":"done"})");
    REQUIRE_FALSE(agent.hasUnfinishedTodo());
    CHECK_FALSE(agent.wishSnapshot().sawTodo);

    // It stops -- but by going idle, never by "the list is empty".
    const std::string reason = stopAfterPasses(agent);
    CHECK(reason.find("idle") == 0);
    CHECK(reason.find("todo:done") == std::string::npos);
}

TEST_CASE("wish: a `done` that is never confirmed does not archive the list") {
    // The soft check, pinned because it is a trap in practice: `done` with open items
    // asks for a second confirmation, and any other update resets that confirmation. A
    // session that alternates them can never archive -- one explanation for a wish that
    // keeps running after the work is finished.
    DeepSeekClient client;
    ToolRegistry tools;
    Agent agent(client, tools);
    agent.installStateTools();
    agent.startWish("confirm twice");

    todo(tools, R"({"action":"init","tasks":"1. [ ] a"})");
    const std::string first = todo(tools, R"({"action":"done"})");
    CHECK(first.find("not archived yet") != std::string::npos);
    CHECK(agent.hasUnfinishedTodo());

    // An unrelated update in between resets the confirmation, so the next `done` asks
    // again instead of archiving.
    todo(tools, R"({"action":"update","task":"a","status":"done"})");
    const std::string again = todo(tools, R"({"action":"done"})");
    CHECK(again.find("not archived yet") != std::string::npos);
    CHECK(agent.hasUnfinishedTodo());
}
