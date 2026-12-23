// core/agent/compactor.cpp -- see the header: one model call, no state.
#include "core/agent/compactor.h"

#include "client/deepseek.h"
#include "common/debug_log.h"

namespace compactor {

std::string summarize(DeepSeekClient& client, const std::string& model,
                      const std::string& systemPrompt, const std::string& input, int maxTokens) {
    if (input.size() < 200) {
        debugLogWarnf("[Compact] skipped: compaction input too small (%zu bytes)", input.size());
        return std::string();
    }
    ChatRequest req;
    req.model = model;
    req.messages.push_back(Message::System(systemPrompt));
    req.messages.push_back(Message::User(input));
    req.stream = false;
    req.maxTokens = maxTokens;
    req.temperature = 0.0;
    std::string err;
    ChatResponse resp = client.sendMessage(req, &err);
    if (!err.empty() || resp.messages.empty()) {
        debugLogWarnf("[Compact] LLM call failed: %s",
                      err.empty() ? "empty response" : err.c_str());
        return std::string();
    }
    std::string s = resp.messages.back().content;
    if (s.size() < 50) {
        debugLogWarnf("[Compact] summary too short (%zu bytes)", s.size());
        return std::string();
    }
    return s;
}

} // namespace compactor
