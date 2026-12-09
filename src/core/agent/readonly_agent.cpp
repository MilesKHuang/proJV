#include "core/agent/readonly_agent.h"

#include "core/agent/agent.h"
#include "core/agent/agent_archetypes.h"
#include "core/agent/readonly_tools.h"
#include "core/tool/registry.h"

namespace readonly_agent {

namespace {

// The definitions the helper is allowed to see: exactly its whitelist, taken from
// the session's registry so the two can never disagree.
std::vector<ToolDefinition> defsFor(const ToolRegistry& tools) {
    std::vector<ToolDefinition> out;
    for (const auto& d : tools.getToolDefinitions())
        if (readonly_tools::has(d.name)) out.push_back(d);
    return out;
}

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

std::unique_ptr<Agent> make(DeepSeekClient& client, ToolRegistry& tools, Responder responder) {
    auto agent = std::make_unique<Agent>(client, tools);
    agent->setRoleName("reader");
    agent->setRoleSystemPrompt(kPrompt);
    agent->setRoleThinking(true);
    std::vector<std::string> whitelist = readonly_tools::names();
    agent->setRoleTools(defsFor(tools), whitelist, 4);
    if (responder) agent->setRoleResponder(std::move(responder));
    return agent;
}

std::string ask(DeepSeekClient& client, ToolRegistry& tools, const std::string& question,
                int maxIters) {
    // setRoleTools once, here: the iteration cap is this call's, so re-setting it
    // over make()'s default would be a second write of the same field.
    auto agent = std::make_unique<Agent>(client, tools);
    agent->setRoleName("reader");
    agent->setRoleSystemPrompt(kPrompt);
    agent->setRoleThinking(true);
    agent->setRoleTools(defsFor(tools), readonly_tools::names(), maxIters);
    TurnParams params;
    params.maxToolIters = maxIters;
    params.depth = 1; // a dispatched helper may not dispatch further
    params.mayWrite = false;
    agent_archetype::apply(*agent, agent_archetype::Kind::Worker);
    const std::string out = agent->runRoleTurn(question, params).text;
    // The helper is thrown away at the end of this call, and ~Agent() cancels what it
    // holds -- including the registry, which belongs to the CALLER's session. Left
    // alone, every finished helper would leave the caller's tool table marked
    // cancelled, and the caller's turn would look like the user had refused a tool.
    // The caller's own cancel flag is unaffected: that is the one that ends a turn.
    agent.reset();
    tools.resetCancel();
    return out;
}

} // namespace readonly_agent
