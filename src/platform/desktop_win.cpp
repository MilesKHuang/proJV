// Windows desktop surfaces: the notification-area icon, a notification, and the
// login entry. Studio-only (the terminal front-end has none of these).
#include "platform/idesktop.h"

#include "debug_log.h"

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>
#include <shellapi.h>

#include <cstdio>
#include <string>

namespace {

constexpr UINT kTrayMessage = WM_APP + 17; // icon callback
constexpr UINT_PTR kMenuShow = 1;
constexpr UINT_PTR kMenuExit = 2;

// One tray instance at a time: the icon callback arrives through a window
// procedure, which has no user pointer of its own.
class TrayWin final : public ISystemTray {
  public:
    explicit TrayWin(void* window) : appWindow_(static_cast<HWND>(window)) {}
    ~TrayWin() override { hide(); }

    bool available() const override { return true; }

    void setHandlers(void (*onShow)(void*), void (*onExit)(void*), void* user) override {
        onShow_ = onShow;
        onExit_ = onExit;
        user_ = user;
    }

    void show() override {
        if (!createWindow()) return;
        if (added_) return;
        NOTIFYICONDATAW nid = {};
        nid.cbSize = sizeof(nid);
        nid.hWnd = hwnd_;
        nid.uID = 1;
        nid.uFlags = NIF_ICON | NIF_MESSAGE | NIF_TIP;
        nid.uCallbackMessage = kTrayMessage;
        nid.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
        wcscpy_s(nid.szTip, L"proJV");
        if (Shell_NotifyIconW(NIM_ADD, &nid)) {
            added_ = true;
            debugLog("[tray] icon added");
        } else {
            debugLogWarn("[tray] Shell_NotifyIcon(NIM_ADD) failed");
        }
    }

    void hide() override {
        if (added_) {
            NOTIFYICONDATAW nid = {};
            nid.cbSize = sizeof(nid);
            nid.hWnd = hwnd_;
            nid.uID = 1;
            Shell_NotifyIconW(NIM_DELETE, &nid);
            added_ = false;
        }
        if (hwnd_) {
            DestroyWindow(hwnd_);
            hwnd_ = nullptr;
        }
        if (classRegistered_) {
            UnregisterClassW(kClass, GetModuleHandleW(nullptr));
            classRegistered_ = false;
        }
    }

    // The UI thread drains its own queue for the tray window only. Nothing here
    // blocks: PeekMessage returns immediately when the queue is empty.
    void poll() override {
        if (!hwnd_) return;
        MSG msg;
        while (PeekMessageW(&msg, hwnd_, 0, 0, PM_REMOVE)) {
            TranslateMessage(&msg);
            DispatchMessageW(&msg);
        }
    }

    void fireShow() {
        if (onShow_) onShow_(user_);
    }
    void fireExit() {
        if (onExit_) onExit_(user_);
    }

    HWND appWindow() const { return appWindow_; }

  private:
    static LRESULT CALLBACK wndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l);
    bool createWindow();

    static constexpr const wchar_t* kClass = L"projvTrayWnd";
    static TrayWin* self;

    HWND appWindow_ = nullptr;
    HWND hwnd_ = nullptr;
    bool added_ = false;
    bool classRegistered_ = false;
    void (*onShow_)(void*) = nullptr;
    void (*onExit_)(void*) = nullptr;
    void* user_ = nullptr;
};

TrayWin* TrayWin::self = nullptr;

LRESULT CALLBACK TrayWin::wndProc(HWND hwnd, UINT msg, WPARAM w, LPARAM l) {
    if (msg == kTrayMessage && self) {
        switch (LOWORD(l)) {
        case WM_LBUTTONUP:
        case WM_LBUTTONDBLCLK:
            self->fireShow();
            return 0;
        case WM_RBUTTONUP: {
            POINT pt;
            GetCursorPos(&pt);
            HMENU menu = CreatePopupMenu();
            AppendMenuW(menu, MF_STRING, kMenuShow, L"Show");
            AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
            AppendMenuW(menu, MF_STRING, kMenuExit, L"Exit");
            // Required before TrackPopupMenu, or the menu does not dismiss when the
            // user clicks elsewhere.
            SetForegroundWindow(hwnd);
            const UINT_PTR cmd = TrackPopupMenu(menu, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y,
                                                0, hwnd, nullptr);
            DestroyMenu(menu);
            if (cmd == kMenuShow) self->fireShow();
            else if (cmd == kMenuExit) self->fireExit();
            PostMessageW(hwnd, WM_NULL, 0, 0);
            return 0;
        }
        default:
            break;
        }
        return 0;
    }
    return DefWindowProcW(hwnd, msg, w, l);
}

bool TrayWin::createWindow() {
    if (hwnd_) return true;
    HINSTANCE inst = GetModuleHandleW(nullptr);
    if (!classRegistered_) {
        WNDCLASSEXW wc = {};
        wc.cbSize = sizeof(wc);
        wc.lpfnWndProc = &TrayWin::wndProc;
        wc.hInstance = inst;
        wc.lpszClassName = kClass;
        if (!RegisterClassExW(&wc)) {
            debugLogWarn("[tray] RegisterClassEx failed");
            return false;
        }
        classRegistered_ = true;
    }
    // A message-only window: no pixels, and it cannot steal focus from the real one.
    hwnd_ = CreateWindowExW(0, kClass, L"projv-tray", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, inst,
                            nullptr);
    if (!hwnd_) {
        debugLogWarn("[tray] CreateWindowEx(message-only) failed");
        return false;
    }
    self = this;
    return true;
}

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

ISystemTray* CreateSystemTray(void* nativeWindow) { return new TrayWin(nativeWindow); }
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
