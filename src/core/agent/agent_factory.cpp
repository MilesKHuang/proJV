// core/agent/agent_factory -- the one way to build an agent (Phase 1 of the plan in
// docs/archive/03_agent_factory.md).
//
// Two things used to be shared that belong to an instance: the tool table and the
// file boundary. Every Agent took a `ToolRegistry&` from whoever made it, so a helper
// built over the session's table re-registered update_todo/wish_decide on it and took
// them over (the probe in test_readonly_agent.cpp pins exactly that), and every tool
// captured one session-wide `ToolPaths`, so "this agent may write here" was really
// "this session may write here".
//
// `create()` turns both into per-agent state: the handle owns the table, the table's
// tools are registered against the boundary built from the Spec, and the agent is
// wired to that table and nothing else. The three construction sites move here next;
// this file changes no behaviour on its own.
#include "core/agent/agent_archetypes.h"

#include "core/tool/registry.h"

namespace agent_archetype {

AgentHandle create(DeepSeekClient& client, const Spec& spec, const ToolBuilders& builders) {
    AgentHandle h;
    // The boundary is rebuilt from the spec, not copied from the session: two agents
    // from two specs cannot end up enforcing the same roots by accident.
    if (!spec.workspace.empty()) h.paths.addRoot(spec.workspace, true);
    for (const std::string& root : spec.extraRoots)
        h.paths.addRoot(root, true);

    // The table belongs to the handle, and therefore to this agent. `builders` is the
    // assembly point's chance to register the physical tools; it is a callback because
    // core may not include tools/ (check_deps).
    h.tools = std::make_unique<ToolRegistry>();
    if (builders) builders(*h.tools, spec);

    h.agent = std::make_unique<Agent>(client, *h.tools);
    apply(*h.agent, spec.kind);
    // The two per-instance strings: who it is on the dock, and the prompt it carries.
    if (!spec.roleName.empty()) h.agent->setRoleName(spec.roleName);
    if (!spec.systemPrompt.empty()) h.agent->setRoleSystemPrompt(spec.systemPrompt);
    // A whitelist is a role's whole permission model; without one the agent keeps the
    // table it was given, which is what a main/daily agent wants.
    if (!spec.toolWhitelist.empty()) {
        const int iters =
            spec.defaultMaxIters > 0 ? spec.defaultMaxIters : decl(spec.kind).defaultMaxIters;
        h.agent->setRoleTools(spec.toolDefs.empty() ? h.tools->getToolDefinitions() : spec.toolDefs,
                              spec.toolWhitelist, iters);
    } else if (spec.defaultMaxIters > 0) {
        h.agent->setRoleMaxIters(spec.defaultMaxIters);
    }
    // Kept as the "where you are" line the loop prints when a tool goes outside the
    // roots; the enforcement itself is the ToolPaths the tools captured.
    if (!spec.workspace.empty()) h.agent->setWorkspacePath(spec.workspace);
    return h;
}

} // namespace agent_archetype
