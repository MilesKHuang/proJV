#pragma once

// The pytool sandbox caches what it found out about the host Python (interpreter
// path, module list). Changing `python_path` has to clear it, or the next detection
// answers from the old interpreter.
//
// Declared here and implemented in tools/shell/python_tool_manager.cpp: the runtime
// that reacts to the config change is core, and core does not include tools
// (design 11, P3/P4).
void resetPytoolCache();
