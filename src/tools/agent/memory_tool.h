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
void registerMemoryTool(ToolRegistry& registry, const ToolPaths& paths);

} // namespace memory
