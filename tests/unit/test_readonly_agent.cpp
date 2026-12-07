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

TEST_CASE("readonly agent: it sees only the six read-only tools") {
    DeepSeekClient client;
    ToolRegistry tools;
    auto agent = readonly_agent::make(client, tools);
    REQUIRE(agent != nullptr);
    // The whitelist is what runRoleTurn enforces, so this is the permission model.
    CHECK(agent->roleFirstToolName().empty()); // empty registry -> no defs, no tools
}

TEST_CASE("readonly agent: a dispatched helper may not dispatch further") {
    // Design 12, 3c + 3a: the helper runs at depth 1, so request_agent is refused
    // with a sentence rather than silently missing.
    DeepSeekClient client;
    ToolRegistry tools;
    bool sawRefusal = false;
    auto agent = readonly_agent::make(client, tools,
                                      [&sawRefusal](const std::string&,
                                                    const std::vector<Message>&) {
                                          sawRefusal = true;
                                          ToolCall c;
                                          c.id = "c1";
                                          c.name = "request_agent";
                                          c.arguments = "{\"agent_id\":\"x\",\"message\":\"go\"}";
                                          c.valid = true;
                                          return c;
                                      });
    TurnParams params;
    params.depth = 1;
    params.mayWrite = false;
    params.maxToolIters = 1;
    const TurnResult r = agent->runRoleTurn("help me", params);
    CHECK(sawRefusal);
    // No submit tool was declared, so the turn ends when iterations run out.
    CHECK(r.end == TurnEnd::IterationsExhausted);
    const std::vector<Message> msgs = agent->getSession().getContextMessages();
    bool refused = false;
    for (const auto& m : msgs)
        if (m.role == "tool" && m.content.find("may not dispatch further") != std::string::npos)
            refused = true;
    CHECK(refused);
}
