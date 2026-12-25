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
// wired to that table and nothing else.
//
// The plan's section 5.2 keeps one exception: the MAIN agent borrows the session's table,
// because MCP syncs into it and the capability map describes it. That is the overload
// below -- same wiring, the handle just does not own the registry.
#include "core/agent/agent_archetypes.h"

#include <algorithm>

#include "core/tool/registry.h"
#include "platform/process/iprocess_runner.h"
#include "platform/process/isystem_util.h"

namespace agent_archetype {

AgentHandle::AgentHandle() = default;
AgentHandle::~AgentHandle() = default;
AgentHandle::AgentHandle(AgentHandle&&) noexcept = default;
AgentHandle& AgentHandle::operator=(AgentHandle&&) noexcept = default;

namespace {

// Everything both overloads do once a table exists.
void wire(AgentHandle& h, DeepSeekClient& client, const Spec& spec) {
    h.agent = std::make_unique<Agent>(client, *h.table);
    // The agent's own state tools go in here, once, on a table only this agent holds.
    // The constructor no longer does it (see agent.h): that is what let a helper built
    // over a shared table take update_todo away from the agent that owned it.
    h.agent->installStateTools();
    apply(*h.agent, spec.kind);
    // The two per-instance strings: who it is on the dock, and the prompt it carries.
    if (!spec.roleName.empty()) h.agent->setRoleName(spec.roleName);
    if (!spec.systemPrompt.empty()) h.agent->setRoleSystemPrompt(spec.systemPrompt);
    // A whitelist is a role's whole permission model; without one the agent keeps the
    // table it was given, which is what a main/daily agent wants.
    if (!spec.toolWhitelist.empty()) {
        const int iters =
            spec.defaultMaxIters > 0 ? spec.defaultMaxIters : decl(spec.kind).defaultMaxIters;
        // The schemas the model is shown must be the ones it may call. With an explicit
        // list (a squad's verbs + its roster) the caller decided; otherwise the table's
        // list is narrowed to the whitelist -- a read-only helper must not be offered
        // update_todo/wish_decide, which its own whitelist then refuses. Before this it
        // was shown the whole table, wish tools included, and every request carried a
        // tool it could never call.
        std::vector<ToolDefinition> shown =
            spec.toolDefs.empty() ? h.table->getToolDefinitions() : spec.toolDefs;
        if (spec.toolDefs.empty()) {
            std::vector<ToolDefinition> narrowed;
            for (const ToolDefinition& d : shown)
                if (std::find(spec.toolWhitelist.begin(), spec.toolWhitelist.end(), d.name) !=
                    spec.toolWhitelist.end())
                    narrowed.push_back(d);
            shown = std::move(narrowed);
        }
        h.agent->setRoleTools(std::move(shown), spec.toolWhitelist, iters);
    } else if (spec.defaultMaxIters > 0) {
        h.agent->setRoleMaxIters(spec.defaultMaxIters);
    }
    // Kept as the "where you are" line the loop prints when a tool goes outside the
    // roots; the enforcement itself is the ToolPaths the tools captured.
    if (!spec.workspace.empty()) h.agent->setWorkspacePath(spec.workspace);
}

// The boundary is rebuilt from the spec, not copied from the session: two agents from
// two specs cannot end up enforcing the same roots by accident.
ToolPaths boundaryFrom(const Spec& spec) {
    ToolPaths paths;
    if (!spec.workspace.empty()) paths.addRoot(spec.workspace, true);
    for (const std::string& root : spec.extraRoots)
        paths.addRoot(root, true);
    return paths;
}

} // namespace

ToolPaths boundaryOf(const Spec& spec) {
    return boundaryFrom(spec);
}
AgentHandle create(DeepSeekClient& client, const Spec& spec, const ToolBuilders& builders) {
    AgentHandle h;
    h.paths = boundaryFrom(spec);
    // The table belongs to the handle, and therefore to this agent. `builders` is the
    // assembly point's chance to register the physical tools; it is a callback because
    // core may not include tools/ (check_deps).
    // The runner first: the tools this agent's builders register capture it, so it has
    // to exist before they run and to outlive them (it does -- see AgentHandle).
    if (spec.ownsProcess) h.runner = std::unique_ptr<IProcessRunner>(CreateProcessRunner());
    h.tools = std::make_unique<ToolRegistry>();
    h.table = h.tools.get();
    if (builders) builders(*h.tools, spec, h.runner.get());
    wire(h, client, spec);
    return h;
}

AgentHandle create(DeepSeekClient& client, const Spec& spec, ToolRegistry& borrowed,
                   const ToolBuilders& builders) {
    AgentHandle h;
    h.paths = boundaryFrom(spec);
    h.table = &borrowed; // borrowed: `tools` stays null, so the handle frees nothing
    if (spec.ownsProcess) h.runner = std::unique_ptr<IProcessRunner>(CreateProcessRunner());
    if (builders) builders(borrowed, spec, h.runner.get());
    wire(h, client, spec);
    return h;
}

} // namespace agent_archetype
