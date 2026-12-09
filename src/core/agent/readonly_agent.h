#pragma once
#include "client/models.h"

#include <functional>
#include <memory>
#include <string>
#include <vector>

class Agent;
class DeepSeekClient;
class ToolRegistry;

// The read-only helper the main agent can dispatch a question to (design 12, 3c).
//
// Off by default: nothing calls this until the host registers a tool for it. The
// helper is an ordinary role `Agent` -- same turn loop, same result contract -- with
// three things fixed and one thing absent:
//
//   * its whitelist is `readonly_tools::names()` and nothing else;
//   * `depth = 1`, so it cannot dispatch further (3a's rule, not an accident);
//   * `mayWrite = false`;
//   * no storage and no snapshot store. Its conversation dies with the call.
namespace readonly_agent {

// The response seam, so the helper can be tested without a model. Empty == real API.
using Responder = std::function<ToolCall(const std::string&, const std::vector<Message>&)>;

// Build the configured helper. The caller owns it; `client` and `tools` must outlive
// it (Agent holds references, which is what keeps the client per role at the host --
// design 12, 6.1).
std::unique_ptr<Agent> make(DeepSeekClient& client, ToolRegistry& tools, Responder responder = {});

// One task of a fan-out batch: one question, one answer. Returns the helper's text,
// including the `[no report]` / `[error]` prefixes a role already produces.
//
// There is no single-question TOOL any more (design 01, section 6): the tool is
// `dispatch_agents`, which runs a batch, and a lone question is a batch of one task.
// This function is the batch's per-task primitive, not a second entry point.
std::string ask(DeepSeekClient& client, ToolRegistry& tools, const std::string& question,
                int maxIters = 4);

} // namespace readonly_agent
