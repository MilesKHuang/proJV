#pragma once
#include "core/context/memory.h"

class ToolPaths;
class ToolRegistry;

namespace memory {

// Register `update_memory`. Only memoryPath() can be written; the write goes
// through ToolPaths, so a session whose roots do not include projv_files is
// refused with the same sentence every other tool uses.
//
// The document format lives in core/context/memory.h: the file is context state
// that the runtime injects every turn, and only one of its writers is a tool.
//
// `file` empty = the install's own memory.md; non-empty = an embedded session's
// (design "SDK", 6.4). The tool refuses "" outright, so "no memory file" is a
// missing tool rather than a write into somebody else's install.
void registerMemoryTool(ToolRegistry& registry, const ToolPaths& paths,
                        const std::string& file = std::string());

} // namespace memory
