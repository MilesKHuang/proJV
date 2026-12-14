#pragma once
#include "core/tool/tool_paths.h"

#include <string>

class ToolRegistry;

// projv_files/memory.md -- the ONE cross-session memory file (design 09, P0).
//
// What it holds: how this user works (profile), what they are doing lately
// (doing), results they accepted (achievement). What it must NOT hold: project
// architecture, directory trees, file lists, class/function names, code, logs or
// config bodies -- all of that is either in AGENTS.md, in the [PROJECT] block or
// one read_file away, and a memory file that repeats it grows without a bound.
//
// The model maintains it through the update_memory tool; Engine injects
// the (trimmed) content as the [MEMORY] system block once per turn. The block is
// byte-stable for a given file: no clock, no random order, so the KV prefix cache
// survives a turn that did not touch the file.
namespace memory {

// -- contract ------------------------------------------------------------
// Total file size, at most one item's length, and one section's item count.
constexpr size_t kMaxFileBytes = 4096;
constexpr size_t kMaxItemChars = 120; // UTF-8 code points, not bytes
constexpr size_t kMaxProfile = 10;
constexpr size_t kMaxDoing = 7;
constexpr size_t kMaxAchievement = 10;

// Absolute path of projv_files/memory.md ("" when projv_files is missing).
// `file` non-empty is an embedded session's own memory file (design "SDK", 6.4);
// empty keeps the install's, exactly as before.
std::string memoryPath(const std::string& file = std::string());

// Write the three-heading skeleton when the file does not exist yet. Never
// overwrites: a file the user edited by hand is theirs. False when the file
// could neither be found nor created.
bool ensureMemoryFile(const std::string& file = std::string());

// The [MEMORY] block for one request. Empty when no item is stored: a fresh
// install must send exactly the bytes it sent before this feature existed.
// `prompt` (PlatformHooks' memoryPrompt / HarnessConfig::memoryPrompt) replaces
// the built-in block header; empty keeps it verbatim.
std::string buildMemoryBlock(const std::string& file = std::string(),
                             const std::string& prompt = std::string());

// -- pure core (tested without touching the disk) ------------------------
// Parse `text`, drop the oldest items until every cap holds, and render the
// [MEMORY] block. Empty when nothing is stored. `prompt` as in buildMemoryBlock.
std::string buildBlockFromText(const std::string& text,
                               const std::string& prompt = std::string());

// Apply one update to the file's text and return the new text. `section` is
// profile|doing|achievement, `action` is append|replace; `itemText` is one line
// for append and the section's whole new body for replace. On a bad argument the
// returned text equals the input and `error` is set.
std::string applyUpdate(const std::string& text, const std::string& section,
                        const std::string& action, const std::string& itemText, int& pruned,
                        std::string& error);
// Apply one update to the file and write it. The result string is the one the model
// reads: "ok section=... action=... items=N pruned=M bytes=B", or "Error: ...".
// The path check stays with the tool: only the tool has the session's ToolPaths.
std::string applyUpdateToFile(const std::string& section, const std::string& action,
                              const std::string& text, const std::string& file = std::string());

} // namespace memory
