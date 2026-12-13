// core/tool/workspace_lock.cpp -- see the header for why this is one map, not a pool.
#include "core/tool/workspace_lock.h"

#include "core/tool/delete_guard.h"

#include <unordered_map>
#include <vector>

namespace workspace_lock {

namespace {

std::mutex& mapMutex() {
    static std::mutex m;
    return m;
}

std::unordered_map<std::string, std::unique_ptr<std::mutex>>& table() {
    static std::unordered_map<std::string, std::unique_ptr<std::mutex>> t;
    return t;
}

// The build/test class: these rewrite the same output tree, so two of them in one
// workspace trample each other exactly like a delete would. Compared on the first
// token of each segment, after delete_guard has peeled wrappers (`cmd /c`, `sudo`).
bool isBuildOrTestCommand(const std::string& command) {
    static const char* kVerbs[] = {"cmake", "ninja",  "make",  "msbuild", "cargo",  "npm", "pnpm",
                                   "yarn",  "pytest", "ctest", "dotnet",  "gradle", "mvn"};
    for (const std::string& segment : delete_guard::splitSegments(command)) {
        const std::string token = delete_guard::firstCommandToken(segment);
        if (token.empty()) continue;
        for (const char* verb : kVerbs)
            if (token == verb) return true;
    }
    return false;
}

} // namespace

std::mutex& forWorkspace(const std::string& workspace) {
    std::lock_guard<std::mutex> lk(mapMutex());
    auto& slot = table()[workspace];
    if (!slot) slot = std::make_unique<std::mutex>();
    return *slot;
}

std::unique_lock<std::mutex> acquire(const std::string& workspace) {
    return std::unique_lock<std::mutex>(forWorkspace(workspace));
}

bool needsWorkspaceLock(const std::string& command) {
    if (command.empty()) return false;
    const delete_guard::Verdict v = delete_guard::evaluate(command);
    // Deny never runs, so it never needs the lock. Allow is the overwhelming case --
    // and it reports the classifier's fail-safe Kind, which is Destructive for
    // anything the classifier did not explicitly judge, so it must NOT be read as
    // "dangerous". Only a command that would ASK the user, and would ask because it
    // removes or replaces data, serialises.
    if (v.decision == delete_guard::Decision::Deny) return false;
    if (v.decision == delete_guard::Decision::Ask && v.kind == delete_guard::Kind::Destructive)
        return true;
    return isBuildOrTestCommand(command);
}

} // namespace workspace_lock
