// Engine capability tests: tool_mode=auto (capability tools reachable),
// configurable max_tool_iters, and stop_when early stop. Scripted responders.
#include "doctest.h"

#include "core/agent/squad_runner.h"
#include "core/store/config.h"
#include "core/tool/registry.h"
#include "platform/process/isystem_util.h"
#include "json.hpp"

#include <filesystem>
#include <fstream>
#include <string>
#include <vector>
#include "platform/app/paths.h"

namespace {

void ensureSysUtil() {
    static bool once = [] {
        SystemUtil::Init(CreateSystemUtil());
        return true;
    }();
    (void)once;
}
ToolCall makeCall(const std::string& name, const nlohmann::json& args) {
    ToolCall tc;
    tc.id = "call_" + name;
    tc.name = name;
    tc.arguments = args.dump();
    tc.index = 0;
    tc.valid = true;
    return tc;
}
AppConfig testConfig() {
    AppConfig c;
    c.model = "deepseek-v4-flash";
    return c;
}

// Writes a temp skill (config + tools/emit.json) and returns the skills root.
std::string makeSkill(const std::string& name, const std::string& cfg) {
    std::error_code ec;
    std::string root = getProjvDir() + "/_enginetest";
    std::string sd = root + "/" + name;
    std::filesystem::create_directories(sd + "/tools", ec);
    {
        std::ofstream f(sd + "/config.json");
        f << cfg;
    }
    {
        std::ofstream f(sd + "/tools/emit.json");
        f << R"JSON({"name":"emit","parameters":[{"name":"summary","type":"string","required":true}]})JSON";
    }
    return root;
}

const char* CFG_AUTO = R"JSON({
  "name": "t_auto",
  "tools": ["cap"],
  "tool_mode": "auto",
  "max_tool_iters": 5,
  "max_rounds": 1,
  "converge": "none",
  "agents": [{"id": "a", "display_name": "A", "prompt": "a.md"}],
  "round_steps": [
    {"actions": [{"agent": "a", "tool": "emit", "capture": "summary", "into": "a", "emit": "message", "message": "go"}]}
  ]
}
)JSON";

const char* CFG_STOP = R"JSON({
  "name": "t_stop",
  "tool_mode": "auto",
  "max_rounds": 5,
  "converge": "none",
  "stop_when": {"slot": "a", "equals": "STOP"},
  "agents": [{"id": "a", "display_name": "A", "prompt": "a.md"}],
  "round_steps": [
    {"actions": [{"agent": "a", "tool": "emit", "capture": "summary", "into": "a", "emit": "message", "message": "r{{round}}"}]}
  ]
}
)JSON";

const char* CFG_MULTI = R"JSON({
  "name": "t_multi",
  "tools": ["cap_a", "cap_b"],
  "tool_mode": "auto",
  "max_tool_iters": 5,
  "max_rounds": 1,
  "converge": "none",
  "agents": [{"id": "a", "display_name": "A", "prompt": "a.md"}],
  "round_steps": [
    {"actions": [{"agent": "a", "tool": "emit", "capture": "summary", "into": "a", "emit": "message", "message": "go"}]}
  ]
}
)JSON";

} // namespace

TEST_CASE("engine: tool_mode=auto reaches capability tools, max_tool_iters honored") {
    ensureSysUtil();
    std::string root = makeSkill("t_auto", CFG_AUTO);

    ToolRegistry reg;
    int capCalls = 0;
    {
        ToolDefinition d;
        d.name = "cap";
        d.description = "cap";
        reg.registerTool(d, [&capCalls](const std::string&) {
            ++capCalls;
            return std::string("cap-ok");
        });
    }

    int n = 0;
    auto a = [&n](const std::string&, const std::vector<Message>&) {
        if (++n <= 4) return makeCall("cap", nlohmann::json{{"i", n}}); // 4 capability calls
        return makeCall("emit", nlohmann::json{{"summary", "done"}});
    };
    std::vector<std::string> events;
    SquadRunner::Callbacks cbs;
    cbs.onEvent = [&events](const std::string& r, const std::string& k, const std::string& t) {
        events.push_back(r + "|" + k + "|" + t);
    };
    SquadRunner sr(testConfig(), &reg, cbs, "", root);
    sr.setResponder("a", a);
    sr.run("t_auto", "T");

    CHECK(capCalls == 4); // max_tool_iters=5 allowed 4 caps + 1 emit
    bool found = false;
    for (auto& e : events)
        if (e == "A|message|done") found = true;
    CHECK(found);
}

TEST_CASE("engine: stop_when halts the round loop early") {
    ensureSysUtil();
    std::string root = makeSkill("t_stop", CFG_STOP);
    auto a = [](const std::string&, const std::vector<Message>&) {
        return makeCall("emit", nlohmann::json{{"summary", "STOP"}}); // slot a == "STOP"
    };
    SquadRunner::Callbacks cbs;
    SquadRunner sr(testConfig(), nullptr, cbs, "", root);
    sr.setResponder("a", a);
    sr.run("t_stop", "T");
    CHECK(sr.lastRounds() == 1); // stopped at round 1, not max_rounds=5
}

TEST_CASE("engine: a response with multiple tool_calls executes ALL of them") {
    ensureSysUtil();
    std::string root = makeSkill("t_multi", CFG_MULTI);

    ToolRegistry reg;
    int a = 0, b = 0;
    {
        ToolDefinition d;
        d.name = "cap_a";
        d.description = "a";
        reg.registerTool(d, [&a](const std::string&) {
            ++a;
            return std::string("a");
        });
    }
    {
        ToolDefinition d;
        d.name = "cap_b";
        d.description = "b";
        reg.registerTool(d, [&b](const std::string&) {
            ++b;
            return std::string("b");
        });
    }

    int n = 0;
    SquadRunner::Callbacks cbs;
    SquadRunner sr(testConfig(), &reg, cbs, "", root);
    sr.setResponderMulti(
        "a", [&n](const std::string&, const std::vector<Message>&) -> std::vector<ToolCall> {
            if (++n == 1)
                return {makeCall("cap_a", nlohmann::json{{"i", 1}}),
                        makeCall("cap_b", nlohmann::json{{"i", 2}})};
            return {makeCall("emit", nlohmann::json{{"summary", "done"}})};
        });
    sr.run("t_multi", "T");

    CHECK(a == 1); // both parallel calls ran, not just the first
    CHECK(b == 1);
}

TEST_CASE("engine: mcp__ tools never reach a skill subagent") {
    ensureSysUtil();
    // A skill lists an MCP tool that DOES exist in the main registry. The
    // subagents run concurrently (max_parallel), so handing them one MCP server
    // would mean two of them writing the same stdin. The loader drops the name;
    // this asserts the drop, not just the log line.
    const std::string cfg = R"JSON({
  "name": "t_mcp",
  "tools": ["mcp__fake__echo"],
  "tool_mode": "auto",
  "max_tool_iters": 5,
  "max_rounds": 1,
  "converge": "none",
  "agents": [{"id": "a", "display_name": "A", "prompt": "a.md"}],
  "round_steps": [
    {"actions": [{"agent": "a", "tool": "emit", "capture": "summary", "into": "a", "emit": "message", "message": "go"}]}
  ]
})JSON";
    std::string root = makeSkill("t_mcp", cfg);

    ToolRegistry reg;
    int mcpCalls = 0;
    {
        ToolDefinition d;
        d.name = "mcp__fake__echo";
        d.description = "an MCP tool the main agent may use";
        reg.registerTool(d, [&mcpCalls](const std::string&) {
            ++mcpCalls;
            return std::string("mcp-ok");
        });
    }

    // The subagent tries the MCP tool twice, then answers with its verb.
    int n = 0;
    auto a = [&n](const std::string&, const std::vector<Message>&) {
        if (++n <= 2) return makeCall("mcp__fake__echo", nlohmann::json{{"msg", "x"}});
        return makeCall("emit", nlohmann::json{{"summary", "done"}});
    };
    SquadRunner::Callbacks cbs;
    SquadRunner sr(testConfig(), &reg, cbs, "", root);
    sr.setResponder("a", a);
    sr.run("t_mcp", "T");

    CHECK(mcpCalls == 0); // never dispatched to the server
}
