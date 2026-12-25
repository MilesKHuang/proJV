// core/tool/workspace_lock -- one mutex per workspace for destructive shell commands.
//
// Why this exists (design "Agent factory", 5.7). Agents are isolated by their file
// boundary, so two agents with different workspaces cannot fight. Two agents with the
// SAME workspace can: one is building while the other removes the build directory, and
// neither tool can see the other. The plan rejects solving that in the dispatcher (it
// would put coordination in the manager and cost concurrency); it belongs at the tool,
// where the command is already being classified.
//
// The lock is deliberately narrow:
//   * granularity is the workspace, so different panes never block each other;
//   * only DESTRUCTIVE commands take it (delete_guard's verdict, plus the build/test
//     class, which rewrites the same output tree) -- a read-only grep never waits;
//   * the map grows with the number of workspaces a process ever touches, which is a
//     handful, and the mutexes are never destroyed, so a lock cannot dangle.
#pragma once

#include <memory>
#include <mutex>
#include <string>

namespace workspace_lock {

// The mutex for this workspace, created on first use. Empty key means "no workspace
// known": the caller gets a mutex that guards nothing in particular rather than a
// crash -- the same "no boundary means allow" reading ToolPaths uses.
std::mutex& forWorkspace(const std::string& workspace);

// Take the lock. Returns a lock_guard-shaped object the caller holds for the duration
// of the command. Exposed as a function so a test can hold it too.
std::unique_lock<std::mutex> acquire(const std::string& workspace);

// True when a command should serialise: the classifier says it removes/replaces data,
// or it is a build/test command (those rewrite the same output tree).
bool needsWorkspaceLock(const std::string& command);

} // namespace workspace_lock
