#pragma once
#include <string>

// The desktop's two surfaces (design 09, P3). Interfaces only: the studio owns the
// window, the platform layer owns the native calls, and projv_lib never sees an
// ImGui or SDL type.
//
// Both are best-effort by contract. A missing tray icon, a notification the
// desktop drops, a login item Windows refuses to write: none of them may take the
// window down, and none of them is allowed to block the UI thread.

// The window's icon in the notification area (Windows) / system tray (Linux).
// ONE instance per window, created with it and destroyed with it.
struct ISystemTray {
    virtual ~ISystemTray() = default;

    // False when this desktop has no tray at all (a bare-window environment).
    // The caller then keeps "close = quit", so the app can never become a process
    // nobody can see or reach.
    virtual bool available() const = 0;

    // `onShow`: bring the window back. `onExit`: really quit. Both are called from
    // poll(), which the window's frame loop calls on the UI thread -- they are
    // never invoked from a native callback thread.
    virtual void setHandlers(void (*onShow)(void*), void (*onExit)(void*), void* user) = 0;

    // Create the icon / remove it. Idempotent.
    virtual void show() = 0;
    virtual void hide() = 0;

    // Drain native events. Called once per frame; must be non-blocking.
    virtual void poll() = 0;
};

// A desktop notification. Implementations are free to degrade to a flash plus the
// system beep: the contract is "the user notices something finished", not "a toast
// with a picture appears".
struct ISystemNotifier {
    virtual ~ISystemNotifier() = default;
    virtual bool available() const = 0;
    virtual void notify(const std::string& title, const std::string& body) = 0;
};

// `nativeWindow` is an HWND on Windows (0 = none) and the SDL window on Linux.
ISystemTray* CreateSystemTray(void* nativeWindow);
ISystemNotifier* CreateSystemNotifier(void* nativeWindow);

// Login start-up (desktop_autostart). Writes the entry when `enabled`, REMOVES it
// when not, so turning the switch off leaves nothing behind. False + `error` when
// the platform refused; the caller logs it and keeps running.
bool setAutostart(bool enabled, std::string* error);
// True when an entry exists right now (the F2 checkbox shows the truth).
bool autostartEnabled();
