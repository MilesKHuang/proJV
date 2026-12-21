// tests/unit/test_dispatch_cancel.cpp
//
// ESC during a dispatch_agents batch. The helpers of a batch are private Agents --
// their own client, their own table -- built inside the tool call, so Agent::cancel()
// on the session agent never reached one: a helper already running ran to its last
// round while the status line said "Stopping...". The batch now hangs a cancel hook
// on the session's registry; cancelAll() runs it, and it calls Agent::cancel() on
// every helper still in flight (what SquadRunner::cancel() does for its workers).
#include "doctest.h"

#include "core/runtime/engine.h"
#include "json.hpp"

#include <atomic>
#include <chrono>
#include <filesystem>
#include <string>
#include <thread>
#include <vector>

namespace fs = std::filesystem;

namespace {

fs::path freshDir(const std::string& tag) {
    std::error_code ec;
    const fs::path p = fs::temp_directory_path(ec) / ("projv_dispatch_" + tag);
    fs::remove_all(p, ec);
    fs::create_directories(p, ec);
    return p;
}

ToolCall scriptedCall(const std::string& name, const std::string& args) {
    ToolCall tc;
    tc.id = "call_" + name;
    tc.name = name;
    tc.arguments = args;
    tc.index = 0;
    tc.valid = true;
    return tc;
}

// {"tasks":[{"id":"a","prompt":"q-a"}, ...]}
std::string dispatchArgs(const std::vector<std::string>& ids) {
    nlohmann::json tasks = nlohmann::json::array();
    for (const std::string& id : ids)
        tasks.push_back({{"id", id}, {"prompt", "q-" + id}});
    return nlohmann::json{{"tasks", tasks}}.dump();
}

// An engine with no install behind it: one workspace, no persistence, no snapshots.
void initialize(Engine& rt, const fs::path& ws) {
    AppConfig cfg;
    cfg.apiKey = "test";
    cfg.model = "deepseek-flash";
    cfg.subagentFanout = true;
    cfg.loaded = true;

    rt.setWorkspace(ws.string());
    rt.setPersistToDisk(false);
    rt.setSnapshotsEnabled(false);
    Engine::Directories dirs;
    dirs.configured = true; // every part empty: nothing of the real install is read
    rt.setDirectories(dirs);
    REQUIRE(rt.initializeWithConfig(cfg));
}

size_t assistantTurns(const std::vector<Message>& msgs) {
    size_t n = 0;
    for (const Message& m : msgs)
        if (m.role == "assistant") ++n;
    return n;
}

} // namespace

TEST_CASE("dispatch_agents: a cancel reaches the helpers already running") {
    const fs::path ws = freshDir("cancel");

    Engine rt;
    initialize(rt, ws);

    // Round 0 asks for a batch of two tasks; the turn is not supposed to reach round 1.
    rt.agent()->setTurnResponder([&](const std::vector<Message>& msgs) {
        Agent::ScriptedReply r;
        if (assistantTurns(msgs) == 0)
            r.calls.push_back(scriptedCall("dispatch_agents", dispatchArgs({"a", "b"})));
        else
            r.text = "done";
        return r;
    });

    std::atomic<bool> helperEntered{false};
    std::atomic<bool> helperSawCancel{false};
    std::atomic<int> helperCalls{0};
    rt.onSubagent = [&](Agent& helper) {
        Agent* h = &helper;
        helper.setRoleResponder([&, h](const std::string&, const std::vector<Message>&) {
            ++helperCalls;
            helperEntered = true;
            // A real helper sits in its HTTP stream here, and the client's callbacks
            // abort on the Agent's cancel flag. The scripted seam watches that same
            // flag: a cancelled Agent reports cancelling on its status.
            for (int i = 0; i < 1000 && !h->getStatus().cancelling; ++i)
                std::this_thread::sleep_for(std::chrono::milliseconds(5));
            helperSawCancel = h->getStatus().cancelling;
            return ToolCall{}; // no call: the helper's turn ends on its (empty) prose
        });
    };

    REQUIRE(rt.submit("look it up"));
    std::thread turn([&] { rt.run(); });
    for (int i = 0; i < 2000 && !helperEntered.load(); ++i)
        std::this_thread::sleep_for(std::chrono::milliseconds(5));
    REQUIRE(helperEntered.load());

    rt.cancel(); // what ESC does
    turn.join();

    CHECK(helperSawCancel.load()); // the helper in flight was cancelled, not left running
    CHECK(helperCalls.load() >= 1);
    CHECK_FALSE(rt.isBusy());
    rt.shutdown();

    std::error_code ec;
    fs::remove_all(ws, ec);
}

TEST_CASE("dispatch_agents: a batch answers each task keyed by id") {
    const fs::path ws = freshDir("answers");

    Engine rt;
    initialize(rt, ws);
    rt.agent()->setTurnResponder([&](const std::vector<Message>& msgs) {
        Agent::ScriptedReply r;
        if (assistantTurns(msgs) == 0)
            r.calls.push_back(scriptedCall("dispatch_agents", dispatchArgs({"a", "b"})));
        else
            r.text = "done";
        return r;
    });
    // A helper's answer is its prose: the scripted seam needs the text responder and
    // a role responder that says "no tool call" (exchangeOnce takes that pair).
    rt.onSubagent = [&](Agent& helper) {
        helper.setRoleResponder(
            [](const std::string&, const std::vector<Message>&) { return ToolCall{}; });
        helper.setRoleResponderText([](const std::string&, const std::vector<Message>& msgs) {
            std::string q;
            for (const Message& m : msgs)
                if (m.role == "user") q = m.content;
            return "answer for " + q;
        });
    };

    REQUIRE(rt.submit("look it up"));
    rt.run();

    // The batch result is the tool message the main agent was handed: both ids, in
    // the order they were asked, each with its own helper's prose.
    std::string toolResult;
    for (const Message& m : rt.agent()->getSession().getContextMessages())
        if (m.role == "tool" && m.name == "dispatch_agents") toolResult = m.content;
    CHECK(toolResult.find("[a]") != std::string::npos);
    CHECK(toolResult.find("[b]") != std::string::npos);
    CHECK(toolResult.find("answer for q-a") != std::string::npos);
    CHECK(toolResult.find("answer for q-b") != std::string::npos);
    CHECK(toolResult.find("[a]") < toolResult.find("[b]"));
    rt.shutdown();

    std::error_code ec;
    fs::remove_all(ws, ec);
}
