// proJV -- Android system utilities, and the place where "no process runner"
// is decided for good.
//
// Two facts about Android decide this whole file:
//   1. There is no /bin/sh an app may exec, and SELinux forbids the exec
//      anyway. So there is NO process backend for Android -- not a stub that
//      half-works: CreateProcessRunner() at the bottom returns nullptr.
//   2. There is no exe directory. The host (the JNI entry point) hands the
//      library its two sandbox directories once, from Context.getFilesDir()
//      and Context.getCacheDir(); until it does, GetExeDir() answers "/" and
//      nothing in a configured Harness ever asks (every directory comes from
//      HarnessConfig::dirs).
#include "platform/process/isystem_util.h"

#if defined(__ANDROID__)

#include "platform/process/iprocess_runner.h"
#include "platform/process/system_util_android.h"

#include <functional>
#include <string>

namespace {
std::string g_filesDir;
std::string g_cacheDir;
} // namespace

void projv::android::setHostDirs(const std::string& filesDir, const std::string& cacheDir) {
    g_filesDir = filesDir;
    g_cacheDir = cacheDir;
}

std::string projv::android::filesDir() {
    return g_filesDir;
}

std::string projv::android::cacheDir() {
    return g_cacheDir;
}

class SystemUtilAndroid : public ISystemUtil {
  public:
    std::string GetExeDir() override { return g_filesDir.empty() ? std::string("/") : g_filesDir; }

    std::string GetUserConfigDir() override { return GetExeDir() + "/projv_files"; }

    // The app's own crash reporting owns the process: a signal handler here
    // would fight the Android runtime's tombstone writer and lose the stack.
    void InstallCrashHandler() override {}

    void InstallExitHandler(std::function<void()> onExit) override { (void)onExit; }

    std::string GetPathSeparator() override { return "/"; }

    // Opening a URL takes an Intent, which only the host has. The host opens
    // links itself; a library cannot.
    void OpenUrl(const std::string& url) override { (void)url; }
};

ISystemUtil* CreateSystemUtil() {
    return new SystemUtilAndroid();
}

// See the file comment: Android has no shell to run. Callers already treat a
// null runner as "this platform cannot run processes" (shell_tool.cpp), and
// BuiltinTools::NoShell never registers such a tool in the first place.
IProcessRunner* CreateProcessRunner() {
    return nullptr;
}

#endif // __ANDROID__
