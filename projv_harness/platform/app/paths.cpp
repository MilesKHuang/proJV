#include "platform/app/paths.h"

#include "platform/process/isystem_util.h"

#include "platform/fs_compat.h"

#if defined(_WIN32)
#include <windows.h>
#elif defined(__APPLE__)
#include <climits>       // PATH_MAX
#include <cstdint>       // uint32_t
#include <cstdlib>       // realpath
#include <mach-o/dyld.h> // _NSGetExecutablePath
#endif

std::string getExecutablePath() {
#if defined(_WIN32)
    wchar_t buf[MAX_PATH * 2] = {};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH * 2);
    return fs::path(std::wstring(buf, n)).string();
#elif defined(__APPLE__)
    // macOS has no /proc. _NSGetExecutablePath gives the path as invoked (it may
    // hold ".."), so realpath() normalises it first -- the same dance as
    // SystemUtilLinux::GetExeDir.
    char raw[PATH_MAX] = {};
    uint32_t size = sizeof(raw);
    if (_NSGetExecutablePath(raw, &size) == 0) {
        char resolved[PATH_MAX] = {};
        if (realpath(raw, resolved) != nullptr) return std::string(resolved);
        return std::string(raw);
    }
    return std::string();
#else
    std::error_code ec;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    return ec ? std::string() : self.string();
#endif
}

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
