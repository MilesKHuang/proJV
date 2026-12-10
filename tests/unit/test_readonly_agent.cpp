// proJV tests -- the read-only helper's ownership probe (the factory plan, §2.2 and §5.4).
//
// The plan in docs/archive/03_agent_factory.md stands on five symptoms it measured
// once. The one that can be reproduced deterministically is the tool table: an Agent
// registers update_todo / wish_decide into whatever ToolRegistry it is handed, so a
// helper built over the SAME table can take those tools away from the agent that owned
// it.
//
// Since the factory landed (Phase 1) the constructor no longer registers anything --
// the assembly point calls installStateTools() on a table only that agent holds. This
// file pins both halves of that:
//
//   * the safe default: two agents on one table, neither installing, steal nothing;
//   * the hazard is now OPT-IN: an agent that installs into a shared table takes
//     update_todo over, which is why the factory never hands out a shared one.
//
// It deliberately stops before the post-destruction half of the symptom: calling a
// handler that points into a destroyed Agent is undefined behaviour, and a test that
// provokes UB is a test that fails on somebody else's machine.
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

TEST_CASE("readonly probe: a bare Agent no longer registers into the table it is given") {
    DeepSeekClient client;
    ToolRegistry reg;
    Agent main(client, reg);
    main.installStateTools(); // the assembly point's job, done by hand here
    reg.execute("update_todo", initArgs("1. Build\\n2. Test"));
    const std::string mainBefore = main.copyTodoData().pendingTodo;
    REQUIRE(mainBefore.find("Build") != std::string::npos);

    // A helper built the way readonly_agent::ask() builds one -- an ordinary Agent on
    // the same registry -- and NOT installed: it must change nothing. The tool is
    // still main's, so the call lands in main's checklist and never in the helper's.
    {
        Agent helper(client, reg);
        reg.execute("update_todo", initArgs("1. Helper only"));
        const bool stillMainWrites =
            main.copyTodoData().pendingTodo.find("Helper only") != std::string::npos;
        CHECK(stillMainWrites);
        const bool helperEmpty = helper.copyTodoData().pendingTodo.empty();
        CHECK(helperEmpty);
    }
}

TEST_CASE("readonly probe: installing into a shared table is the hazard, and it is opt-in") {
    DeepSeekClient client;
    ToolRegistry reg;
    Agent main(client, reg);
    main.installStateTools();
    reg.execute("update_todo", initArgs("1. Build\\n2. Test"));
    const std::string mainBefore = main.copyTodoData().pendingTodo;
    REQUIRE(mainBefore.find("Build") != std::string::npos);

    // The old behaviour, now spelled out by the caller: this is exactly what the
    // factory avoids by giving every agent its own table.
    {
        Agent helper(client, reg);
        helper.installStateTools();
        reg.execute("update_todo", initArgs("1. Helper only"));
        const bool helperHasIt =
            helper.copyTodoData().pendingTodo.find("Helper only") != std::string::npos;
        CHECK(helperHasIt);
        const bool mainUntouched = main.copyTodoData().pendingTodo == mainBefore;
        CHECK(mainUntouched);
    }
}
