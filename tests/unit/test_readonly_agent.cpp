// proJV tests -- the read-only helper's ownership probe (the factory plan, §2.2).
//
// The plan in docs/archive/03_agent_factory.md stands on five symptoms it measured
// once. This file carries the one that can be reproduced deterministically and safely:
// an Agent registers update_todo / wish_decide on the ToolRegistry it is handed, so a
// helper built the way readonly_agent::ask() builds one -- an ordinary Agent over the
// SAME registry -- re-points those handlers at its own state. After that, the tool the
// main agent calls writes the helper's checklist, not the main agent's.
//
// It deliberately stops before the post-destruction half of the symptom: calling a
// handler that points into a destroyed Agent is undefined behaviour, and a test that
// provokes UB is a test that fails on somebody else's machine. The fix the plan
// prescribes (a private registry per agent) removes both halves at once.
//
// Since the factory landed (Phase 1), no production site takes this path any more:
// `readonly_agent::ask`, the squad's roles and the session's main agent all go through
// `agent_archetype::create`. The case stays as the statement of what the bare
// constructor still allows -- the constructor is public, so the hazard is public.
#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/agent/readonly_agent.h"
#include "core/tool/registry.h"

#include <string>

namespace {

std::string initArgs(const std::string& tasks) {
    return std::string("{\"action\":\"init\",\"tasks\":\"") + tasks + "\"}";
}

} // namespace

TEST_CASE("readonly probe: a helper on the shared registry takes update_todo over") {
    DeepSeekClient client;
    ToolRegistry reg;

    // The main agent owns the registry first, as it does in a real session: it
    // registers update_todo bound to its own todoData and wish_ (agent.cpp:64-65).
    Agent main(client, reg);
    reg.execute("update_todo", initArgs("1. Build\\n2. Test"));
    const std::string mainBefore = main.copyTodoData().pendingTodo;
    REQUIRE(mainBefore.find("Build") != std::string::npos);

    // A helper, built the way readonly_agent::ask() builds one: an ordinary Agent
    // handed the same registry. Its constructor re-registers the same two tools.
    {
        Agent helper(client, reg);
        reg.execute("update_todo", initArgs("1. Helper only"));

        // The handler now belongs to the helper...
        CHECK(helper.copyTodoData().pendingTodo.find("Helper only") != std::string::npos);
        // ...and the main agent's checklist -- the one the model is answering for --
        // did not move, even though it asked the same tool.
        CHECK(main.copyTodoData().pendingTodo == mainBefore);
    }
}
