// Windows desktop surfaces: the notification-area icon, a notification, and the
// login entry. Studio-only (the terminal front-end has none of these).
#include "platform/desktop/idesktop.h"

#include "common/debug_log.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <string>

namespace {

class NotifierWin final : public ISystemNotifier {
  public:
    explicit NotifierWin(void* window) : window_(static_cast<HWND>(window)) {}
    bool available() const override { return window_ != nullptr; }

    void notify(const std::string& title, const std::string& body) override {
        if (!window_) return;
        // A real toast needs a registered AppUserModelID and a packaged identity.
        // What this promises instead is "you noticed something finished": the
        // taskbar button flashes and the system plays its notification sound.
        // Cheap, synchronous, and it cannot fail in a way that matters.
        FLASHWINFO info = {};
        info.cbSize = sizeof(info);
        info.hwnd = window_;
        info.dwFlags = FLASHW_ALL;
        info.uCount = 3;
        FlashWindowEx(&info);
        MessageBeep(MB_ICONASTERISK);
        debugLogf("[notify] %s: %s", title.c_str(), body.c_str());
    }

  private:
    HWND window_ = nullptr;
};

} // namespace

ISystemNotifier* CreateSystemNotifier(void* nativeWindow) { return new NotifierWin(nativeWindow); }

bool setAutostart(bool enabled, std::string* error) {
    HKEY key = nullptr;
    const wchar_t* kRun = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
    if (RegCreateKeyExW(HKEY_CURRENT_USER, kRun, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key,
                        nullptr) != ERROR_SUCCESS) {
        if (error) *error = "cannot open HKCU\\...\\Run";
        return false;
    }
    bool ok = true;
    if (enabled) {
        wchar_t exe[MAX_PATH] = {};
        if (GetModuleFileNameW(nullptr, exe, MAX_PATH) == 0) {
            ok = false;
            if (error) *error = "cannot resolve the executable path";
        } else {
            const std::wstring value = L"\"" + std::wstring(exe) + L"\"";
            // REG_SZ, quoted: an unquoted path with a space is a hijack vector and
            // Explorer will not start it.
            ok = RegSetValueExW(key, L"proJV studio", 0, REG_SZ,
                                reinterpret_cast<const BYTE*>(value.c_str()),
                                static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) ==
                 ERROR_SUCCESS;
            if (!ok && error) *error = "RegSetValueEx failed";
        }
    } else {
        const LSTATUS rc = RegDeleteValueW(key, L"proJV studio");
        // Deleting an entry that is not there is the state we wanted anyway.
        ok = rc == ERROR_SUCCESS || rc == ERROR_FILE_NOT_FOUND;
        if (!ok && error) *error = "RegDeleteValue failed";
    }
    RegCloseKey(key);
    if (ok) debugLogf("[autostart] %s", enabled ? "entry written" : "entry removed");
    return ok;
}

bool autostartEnabled() {
    HKEY key = nullptr;
    if (RegOpenKeyExW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Run", 0,
                      KEY_QUERY_VALUE, &key) != ERROR_SUCCESS)
        return false;
    const LSTATUS rc = RegQueryValueExW(key, L"proJV studio", nullptr, nullptr, nullptr, nullptr);
    RegCloseKey(key);
    return rc == ERROR_SUCCESS;
}

#endif // _WIN32
