#include "core/agent/readonly_agent.h"

#include "core/agent/agent.h"
#include "core/agent/agent_archetypes.h"
#include "core/agent/readonly_tools.h"
#include "core/tool/registry.h"
#include "core/tool/tool_paths.h"

namespace readonly_agent {

namespace {

const char* kPrompt =
    "You are a read-only helper. You may read files, list directories, search files "
    "and content, and search or fetch the web. You cannot write, edit or run "
    "anything, and you have no background tasks.\n"
    "\n"
    "Answer the question you are given and stop. Be short: the answer goes back into "
    "another agent's context, so a paragraph that repeats the question is waste. Cite "
    "what you read as path:line. If something is not there, say so plainly -- that is "
    "a finding, not a failure.";

} // namespace

std::string ask(DeepSeekClient& client, ToolRegistry& tools, const ToolPaths& roots,
                const std::string& question, int maxIters) {
    // The helper now gets its OWN table and its OWN boundary (design "Agent 工厂化",
    // Phase 1). Before this it was built on the caller's registry, which cost two
    // things the caller had to work around:
    //   * its constructor re-registered update_todo/wish_decide on the caller's table,
    //     so the main agent's checklist stopped moving (test_readonly_agent.cpp pins
    //     that defect, and the fix is this file no longer doing it);
    //   * its destructor tripped the caller's cancel flag through the shared table, so
    //     every finished helper looked like a refused tool until the flag was reset.
    // The tools themselves still come from the caller's table -- they are the session's
    // tools -- but the helper's copy of the table is its own, and it captures the
    // boundary the caller gave it.
    agent_archetype::Spec spec = agent_archetype::readonlyWorkerSpec(roots, maxIters);
    spec.roleName = "reader";
    spec.systemPrompt = kPrompt;
    const agent_archetype::ToolBuilders builders = [&tools](ToolRegistry& own,
                                                            const agent_archetype::Spec& s) {
        for (const ToolDefinition& d : tools.getToolDefinitions()) {
            if (!readonly_tools::has(d.name)) continue;
            const std::string name = d.name;
            own.registerTool(
                d, [&tools, name](const std::string& args) { return tools.execute(name, args); });
        }
        (void)s;
    };

    agent_archetype::AgentHandle helper = agent_archetype::create(client, spec, builders);
    TurnParams params;
    params.maxToolIters = maxIters;
    params.depth = 1; // a dispatched helper may not dispatch further
    params.mayWrite = false;
    return helper.agent->runRoleTurn(question, params).text;
}

} // namespace readonly_agent
