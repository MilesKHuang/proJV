#include "platform/app/paths.h"

#include "platform/process/isystem_util.h"

#include <filesystem>

namespace fs = std::filesystem;

std::string getConfigPath() {
    return SystemUtil::Instance().GetUserConfigDir() + "/config.toml";
}

std::string getExeDir() {
    return SystemUtil::Instance().GetExeDir();
}

// Workspace == the launch directory. One source for every file tool, the shell
// CWD, the pytool sandbox and the project/AGENTS.md context, on both platforms:
//     cd WORKDIR && projv_tui      -> WORKDIR
//     double-click projv_tui.exe   -> the exe dir (Windows default start dir)
// If the launch directory cannot be resolved (deleted, unreadable, exotic
// cwd), fall back to the exe dir -- the pre-existing default.
std::string getWorkspaceDir() {
    std::error_code ec;
    const fs::path cwd = fs::current_path(ec);
    if (ec || cwd.empty()) return getExeDir();
    std::error_code ec2;
    const fs::path canon = fs::weakly_canonical(cwd, ec2);
    if (ec2 || canon.empty()) return cwd.lexically_normal().string();
    return canon.string();
}

std::string getProjvDir() {
    return (fs::path(getExeDir()) / "projv_files").string();
}

std::string getThemeDir() {
    return (fs::path(getExeDir()) / "projv_files" / "theme").string();
}

std::string getPromptsDir() {
    return (fs::path(getExeDir()) / "projv_files" / "prompts").string();
}

std::string getPytoolDir() {
    return (fs::path(getExeDir()) / "projv_files" / "pytool").string();
}

std::string getSessionsDir() {
    return (fs::path(getExeDir()) / "projv_files" / "sessions").string();
}
