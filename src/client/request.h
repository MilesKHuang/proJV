#pragma once
#include "client/models.h"

#include <string>
#include <vector>

// One way to fill the fields every chat/completions request fills the same way.
//
// Two callers assemble a request today: `Agent` (a main turn: prefix, injected
// blocks, the title question) and `SubAgent` (a role: a tool_choice and a thinking
// flag). Everything else about the request is identical, and when it was written
// twice the two copies drifted -- a stream flag here, a temperature default there.
//
// Design 11, P4: this is the first block of the unified agent in design 12. It stays
// a function, not a builder object: there are two call sites, and a caller that
// needs one more field assigns it afterwards, in the one place that cares.
ChatRequest buildBaseRequest(const std::string& model, int maxTokens, double temperature,
                             std::vector<Message> messages, std::vector<ToolDefinition> tools);
