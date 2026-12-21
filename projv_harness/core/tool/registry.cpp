#include "core/tool/registry.h"
#include "platform/process/iprocess_runner.h"
#include <cstdio>

void ToolRegistry::registerTool(const ToolDefinition& def, ToolExecutor executor) {
    definitions[def.name] = def;
    executors[def.name] = executor;
}

bool ToolRegistry::registerToolIfAbsent(const ToolDefinition& def, ToolExecutor executor) {
    if (definitions.find(def.name) != definitions.end()) return false;
    definitions[def.name] = def;
    executors[def.name] = std::move(executor);
    return true;
}

size_t ToolRegistry::unregisterByNamePrefix(const std::string& prefix) {
    size_t removed = 0;
    for (auto it = definitions.begin(); it != definitions.end();) {
        if (it->first.rfind(prefix, 0) == 0) {
            executors.erase(it->first);
            it = definitions.erase(it);
            ++removed;
        } else {
            ++it;
        }
    }
    return removed;
}

bool ToolRegistry::unregister(const std::string& name) {
    const bool had = definitions.erase(name) > 0;
    executors.erase(name);
    return had;
}

std::vector<ToolDefinition> ToolRegistry::getToolDefinitions() const {
    std::vector<ToolDefinition> result;
    for (const auto& [name, def] : definitions) {
        result.push_back(def);
    }
    return result;
}

std::string ToolRegistry::execute(const std::string& name, const std::string& args) {
    auto it = executors.find(name);
    if (it == executors.end()) {
        return "Error: Unknown tool '" + name + "'";
    }
    try {
        return it->second(args);
    } catch (const std::exception& e) {
        return "Error executing " + name + ": " + e.what();
    }
}

void ToolRegistry::cancelAll() {
    // Set the shared cancel flag (Agent reads it to mark the tool result as
    // cancelled), then actually interrupt the running subprocess. Calling
    // IProcessRunner::Cancel() makes the runner's wait loop terminate the
    // whole process tree (TerminateJobObject on Windows / killpg on Linux)
    // instead of waiting for the timeout. Safe when idle: the runner resets
    // its cancel flag at the start of every Run().
    cancelRequested_.store(true, std::memory_order_release);
    if (procRunner_) procRunner_->Cancel();
    // The hooks hear the same cancel. Copied out under the lock and called outside
    // it: a hook cancels other Agents (whose tables are their own), and it is free
    // to touch this registry's other functions while it does.
    std::map<int, std::function<void()>> hooks;
    {
        std::lock_guard<std::mutex> lk(cancelHookMutex_);
        hooks = cancelHooks_;
    }
    for (auto& kv : hooks)
        if (kv.second) kv.second();
}

int ToolRegistry::addCancelHook(std::function<void()> hook) {
    if (!hook) return 0;
    std::lock_guard<std::mutex> lk(cancelHookMutex_);
    const int id = nextCancelHookId_++;
    cancelHooks_.emplace(id, std::move(hook));
    return id;
}

void ToolRegistry::removeCancelHook(int id) {
    if (id == 0) return;
    std::lock_guard<std::mutex> lk(cancelHookMutex_);
    cancelHooks_.erase(id);
}

bool ToolRegistry::isCancelled() const {
    return cancelRequested_.load(std::memory_order_acquire);
}

void ToolRegistry::resetCancel() {
    cancelRequested_.store(false, std::memory_order_release);
}
