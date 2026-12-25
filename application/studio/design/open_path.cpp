#include "studio/design/open_path.h"

#include "common/debug_log.h"

#if defined(_WIN32)
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <string>
#else
#include <cerrno>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>
#endif

namespace studio {

#if defined(_WIN32)
namespace {

// UTF-8 -> UTF-16 for the wide Win32 entry points. Empty on a failed conversion.
std::wstring widen(const std::string& utf8) {
    if (utf8.empty()) return std::wstring();
    const int n = MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, nullptr, 0);
    if (n <= 1) return std::wstring();
    std::wstring out(static_cast<size_t>(n - 1), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, utf8.c_str(), -1, out.data(), n);
    return out;
}

// The system's own sentence for one ShellExecute error code, without the trailing CRLF.
std::string systemError(DWORD code) {
    wchar_t* buf = nullptr;
    const DWORD len = FormatMessageW(FORMAT_MESSAGE_ALLOCATE_BUFFER | FORMAT_MESSAGE_FROM_SYSTEM |
                                         FORMAT_MESSAGE_IGNORE_INSERTS,
                                     nullptr, code, 0, reinterpret_cast<LPWSTR>(&buf), 0, nullptr);
    std::wstring msg =
        (len > 0 && buf) ? std::wstring(buf, len) : L"the system refused the request";
    if (buf) LocalFree(buf);
    while (!msg.empty() && (msg.back() == L'\r' || msg.back() == L'\n' || msg.back() == L' '))
        msg.pop_back();
    const int n = WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, nullptr, 0, nullptr, nullptr);
    if (n <= 1) return std::string();
    std::string out(static_cast<size_t>(n - 1), '\0');
    WideCharToMultiByte(CP_UTF8, 0, msg.c_str(), -1, out.data(), n, nullptr, nullptr);
    return out;
}

} // namespace
#endif

bool openLocalPath(const std::string& path, std::string* error) {
    if (path.empty()) {
        if (error) *error = "empty path";
        return false;
    }
#if defined(_WIN32)
    const std::wstring wide = widen(path);
    if (wide.empty()) {
        if (error) *error = "the path is not valid UTF-8";
        return false;
    }
    const HINSTANCE rc =
        ShellExecuteW(nullptr, L"open", wide.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    // The documented contract: a value above 32 is a handle, anything else is an
    // error code (0 = out of memory, 2 = file not found, ...).
    if (reinterpret_cast<INT_PTR>(rc) > 32) return true;
    const DWORD code = static_cast<DWORD>(reinterpret_cast<INT_PTR>(rc));
    if (error) *error = systemError(code);
    debugLogf("[open] ShellExecuteW failed for %s (code %lu)", path.c_str(),
              static_cast<unsigned long>(code));
    return false;
#else
    // The desktop's own opener, never a shell string: `open` on macOS, `xdg-open` on
    // Linux (the same pair ISystemUtil::OpenUrl uses for URLs). Forked twice so the
    // opener is not a child this process has to reap, and the window does not wait
    // for the viewer to exit.
#if defined(__APPLE__)
    const char* opener = "open";
#else
    const char* opener = "xdg-open";
#endif
    const pid_t first = fork();
    if (first < 0) {
        if (error) *error = "cannot fork";
        return false;
    }
    if (first == 0) {
        setsid();
        const pid_t second = fork();
        if (second != 0) _exit(second < 0 ? 1 : 0);
        execlp(opener, opener, path.c_str(), static_cast<char*>(nullptr));
        _exit(127); // exec failed: the opener is not installed
    }
    int status = 0;
    while (waitpid(first, &status, 0) < 0) {
        if (errno != EINTR) break;
    }
    debugLogf("[open] %s %s", opener, path.c_str());
    return true;
#endif
}

} // namespace studio
