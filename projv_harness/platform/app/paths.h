#pragma once
#include <string>

// Every path proJV derives from where its own binary sits.
//
// These used to be declared in core/config.h, which made them look like
// configuration. They are not: none of them is a config key, the workspace is the
// launch directory and everything else hangs off the exe. They live here so a tool
// that needs the workspace does not have to link the config parser to get it.
//
// One source per path, on both platforms:
//     {exeDir}/projv_files/config.toml      getConfigPath()
//     {exeDir}/projv_files/                 getProjvDir()
//     {exeDir}/projv_files/{theme,prompts,pytool,sessions}
//     the launch directory                  getWorkspaceDir()

std::string getExeDir();
// Absolute path of the running executable, resolved directly from the OS and
// therefore usable before SystemUtil::Init() (tests, --post-install). macOS:
// _NSGetExecutablePath; Linux: /proc/self/exe; Windows: GetModuleFileNameW.
std::string getExecutablePath();
std::string getConfigPath();
std::string getProjvDir();
std::string getThemeDir();
std::string getPromptsDir();
std::string getPytoolDir();
std::string getSessionsDir();
// The workspace: the directory proJV was launched from (fs::current_path,
// canonicalized). Falls back to the exe dir when the launch directory cannot be
// resolved. This is the only source -- it is NOT a config key.
std::string getWorkspaceDir();
