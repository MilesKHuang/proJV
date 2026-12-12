#include "client/request.h"

#include <utility>

ChatRequest buildBaseRequest(const std::string& model, int maxTokens, double temperature,
                             std::vector<Message> messages, std::vector<ToolDefinition> tools) {
    ChatRequest req;
    req.model = model;
    req.maxTokens = maxTokens;
    req.temperature = temperature;
    // Every request this program makes is streamed: the UI reads deltas, and the
    // headless event stream reads the same ones.
    req.stream = true;
    req.messages = std::move(messages);
    req.tools = std::move(tools);
    return req;
}
