#pragma once
#include <string>

// The desktop's surfaces (design 09, P3). Interfaces only: the studio owns the
// window, the platform layer owns the native calls, and projv_lib never sees an
// ImGui or SDL type.
//
// Best-effort by contract. A notification the desktop drops, a login item Windows
// refuses to write: neither may take the window down, and neither is allowed to
// block the UI thread.
//
// There is deliberately no tray icon here. 0.8.6 had one, and it made "the window
// exists but cannot be presented" a state a user reaches on purpose; the frame
// loop's present then has nowhere to go and the window stops answering. Closing
// the window quits (see studio/main_studio.cpp), which is the rule 0.8.4 shipped.

// A desktop notification. Implementations are free to degrade to a flash plus the
// system beep: the contract is "the user notices something finished", not "a toast
// with a picture appears".
struct ISystemNotifier {
    virtual ~ISystemNotifier() = default;
    virtual bool available() const = 0;
    virtual void notify(const std::string& title, const std::string& body) = 0;
};

// `nativeWindow` is an HWND on Windows (0 = none) and the SDL window on Linux.
ISystemNotifier* CreateSystemNotifier(void* nativeWindow);

// Login start-up (desktop_autostart). Writes the entry when `enabled`, REMOVES it
// when not, so turning the switch off leaves nothing behind. False + `error` when
// the platform refused; the caller logs it and keeps running.
bool setAutostart(bool enabled, std::string* error);
// True when an entry exists right now (the F2 checkbox shows the truth).
bool autostartEnabled();
