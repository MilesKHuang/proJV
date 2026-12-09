#include "doctest.h"

#include "client/deepseek.h"
#include "core/agent/agent.h"
#include "core/agent/readonly_agent.h"
#include "core/tool/registry.h"

namespace {

ToolCall emit(const std::string& text) {
    ToolCall c;
    c.id = "c1";
    c.name = "read_file";
    c.arguments = std::string("{\"path\":\"") + text + "\"}";
    c.valid = true;
    return c;
}

} // namespace
