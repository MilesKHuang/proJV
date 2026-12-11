// Where each part of an install lives, decided in one place (design "SDK", 6.4).
//
// Before this file every consumer asked getProjvDir() itself: prompts in
// prompts_loader, squads and skills in initialize(), the memory file in memory.cpp,
// pytool in PythonToolManager, mcp.json in mcp_config. That is fine while the answer
// is always "next to the exe" and impossible as soon as a host embeds the engine: an
// SDK session that wants its own prompts/ and its own sessions/ had no way to say so
// short of rewriting those five modules.
//
// So: `Directories{configured = false}` (the default, what the TUI and the studio
// leave it at) derives every path exactly as before. `configured = true` means "use
// exactly these, and an empty field is a subsystem that is off" -- not "fall back to
// the exe", because a fallback is how a library silently writes into the folder of
// the program that happens to load it.
#include "core/mcp/mcp_config.h"
#include "core/runtime/session_runtime.h"
#include "platform/app/paths.h"

#include <filesystem>

namespace fs = std::filesystem;

namespace {

std::string under(const std::string& root, const char* leaf) {
    if (root.empty()) return std::string();
    return (fs::path(root) / leaf).string();
}

} // namespace

// The projv_files folder itself: the writable install root the tool boundary takes
// and the path [ENVIRONMENT] names. Empty for an SDK session that never had one.
std::string SessionRuntime::installRoot() const {
    if (dirs_.configured) return dirs_.root;
    return getProjvDir();
}

std::string SessionRuntime::promptsDir() const {
    if (dirs_.configured) return dirs_.prompts;
    return under(getProjvDir(), "prompts");
}

std::string SessionRuntime::squadsDirPath() const {
    if (dirs_.configured) return dirs_.squads;
    return under(getProjvDir(), "squads");
}

std::string SessionRuntime::skillsDirPath() const {
    if (dirs_.configured) return dirs_.skills;
    return under(getProjvDir(), "skills");
}

std::string SessionRuntime::pytoolDirPath() const {
    if (dirs_.configured) return dirs_.pytool;
    return getPytoolDir();
}

std::string SessionRuntime::mcpFilePath() const {
    if (dirs_.configured) return dirs_.mcpFile;
    return mcp::configPath();
}

std::string SessionRuntime::memoryFilePath() const {
    if (dirs_.configured) return dirs_.memoryFile;
    return under(getProjvDir(), "memory.md");
}

void SessionRuntime::setSquadResponders(
    std::vector<std::pair<std::string, SquadResponder>> rs,
    std::vector<std::pair<std::string, SquadTextResponder>> ts) {
    squadResponders_ = std::move(rs);
    squadTextResponders_ = std::move(ts);
}
