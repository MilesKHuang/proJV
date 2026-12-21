#pragma once
#include "client/models.h"
#include <unordered_map>
#include <functional>
#include <map>
#include <mutex>
#include <string>
#include <atomic>

using ToolExecutor = std::function<std::string(const std::string& args)>;

class IProcessRunner; // platform/iprocess_runner.h

class ToolRegistry {
  public:
    void registerTool(const ToolDefinition& def, ToolExecutor executor);
    // Register only when the name is free. MCP uses this so an external server
    // can never silently take over a builtin: the mcp__<server>__<tool> prefix
    // makes a collision structurally impossible, but the guard is the cheap half
    // of that promise. Returns true when the tool was actually added.
    bool registerToolIfAbsent(const ToolDefinition& def, ToolExecutor executor);
    // Drop every tool whose name starts with `prefix`; returns how many went.
    // Used on a turn boundary when a server stops (see McpManager::syncTools).
    size_t unregisterByNamePrefix(const std::string& prefix);
    // Drop one tool by its exact name. Returns true when it was there. Used to
    // narrow a table that was built whole -- BuiltinTools::ReadOnly and None
    // (design "SDK", 6.3) are a filter over the same registration, not a second
    // assembly path that could fall behind it.
    bool unregister(const std::string& name);
    std::vector<ToolDefinition> getToolDefinitions() const;
    std::string execute(const std::string& name, const std::string& args);

    // Wire the platform process runner so cancelAll() can actually interrupt
    // a running subprocess (Agent::cancel() -> cancelAll() -> runner.Cancel()).
    void setProcessRunner(IProcessRunner* runner) { procRunner_ = runner; }

    // Cancel support: interrupt executing tool subprocesses
    void cancelAll();
    bool isCancelled() const;
    void resetCancel();

    // One more thing to tell when cancelAll() fires. A tool that fans work out to
    // Agents of its own (dispatch_agents) cannot be reached by Agent::cancel(): its
    // helpers live inside the tool call, each with its own client and its own table.
    // A hook is how such a tool hears the same ESC that set this registry's flag. It
    // runs on the cancelling thread and must only raise flags -- Agent::cancel()
    // does exactly that, and never waits on the network. Returns an id for
    // removeCancelHook (0 = nothing was registered).
    int addCancelHook(std::function<void()> hook);
    void removeCancelHook(int id);

    // Turn-end request: a tool may ask the Agent to stop after the current tool
    // round (run_squad -- the squad runs as its own phase outside the turn, so
    // the model must not be asked for another round in between). The Agent
    // checks it once, right after the tool results are written, so the
    // assistant(tool_calls) -> tool pairing stays intact.
    void requestTurnEnd() { turnEndRequested_.store(true, std::memory_order_release); }
    bool consumeTurnEndRequest() {
        return turnEndRequested_.exchange(false, std::memory_order_acq_rel);
    }

  private:
    std::unordered_map<std::string, ToolDefinition> definitions;
    std::unordered_map<std::string, ToolExecutor> executors;
    std::atomic<bool> cancelRequested_{false};
    std::atomic<bool> turnEndRequested_{false};
    IProcessRunner* procRunner_ = nullptr;
    std::mutex cancelHookMutex_;
    std::map<int, std::function<void()>> cancelHooks_;
    int nextCancelHookId_ = 1;
};
