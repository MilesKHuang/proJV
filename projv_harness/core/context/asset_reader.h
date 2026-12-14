#pragma once
#include <functional>
#include <string>
#include <vector>

// Read-only resources that live inside the host's package instead of on disk:
// Android assets have no readable filesystem path, so a host that ships its
// prompts (or any other read-only text) in an APK lends the engine a reader.
//
// One process-wide reader, not thread_local: reading an asset is a pure lookup
// with no per-turn state, and prompts may be loaded from whichever thread is
// assembling a turn. Installing a reader is the host's setup step, before any
// harness exists.
//
// The reader's contract (PlatformHooks::readAsset in projv/sdk.h):
//   read("prompts/assistant.md") -> the file's bytes, or "" when there is none;
//   read("prompts/")             -> the entries of that directory, one per line.
// A path is relative to the harness install root and uses '/'.
namespace asset_reader {

// Empty function = no reader installed (the desktop behaviour).
void set(std::function<std::string(const std::string&)> reader);
bool active();

// "" when no reader is installed or the host has no such resource.
std::string read(const std::string& path);

// The entries of `dir` (trailing '/' added when missing); empty when no reader.
std::vector<std::string> list(const std::string& dir);

} // namespace asset_reader
