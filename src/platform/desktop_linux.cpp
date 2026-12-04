// POSIX desktop surfaces.
//
// The interface exists on every platform so the studio compiles and behaves the
// same way; what differs is the answer available() gives. Here:
//
//   Tray        -- NOT implemented. A StatusNotifierItem needs an AppIndicator
//                  client library plus a running GTK main loop, and a tray that
//                  half-works is worse than none: the documented rule for "no
//                  tray" is that closing the window really quits, which is what
//                  the studio then does.
//   Notifier    -- NOT implemented either, for the same reason (libnotify pulls a
//                  GLib loop into the frame). The beep stays: it needs nothing.
//   Autostart   -- implemented: a .desktop file under ~/.config/autostart is the
//                  freedesktop convention and needs no library at all.
//
// Adding the two missing halves is a self-contained job: link
// libayatana-appindicator / libnotify, keep the same two functions, and report
// available() == true. Nothing above this file changes.
#include "platform/idesktop.h"

#include "debug_log.h"

#ifndef _WIN32

#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <string>

namespace fs = std::filesystem;

namespace {

class NoTray final : public ISystemTray {
  public:
    explicit NoTray(void*) {}
    bool available() const override { return false; }
    void setHandlers(void (*)(void*), void (*)(void*), void*) override {}
    void show() override {}
    void hide() override {}
    void poll() override {}
};

class NoNotifier final : public ISystemNotifier {
  public:
    explicit NoNotifier(void*) {}
    bool available() const override { return false; }
    void notify(const std::string& title, const std::string& body) override {
        // No desktop surface here: the caller still beeps, and the log line is the
        // only other trace.
        debugLogf("[notify] (no desktop notifier) %s: %s", title.c_str(), body.c_str());
    }
};

fs::path autostartFile() {
    const char* home = std::getenv("HOME");
    if (!home || !*home) return fs::path();
    return fs::path(home) / ".config" / "autostart" / "projv-studio.desktop";
}

std::string executablePath() {
    std::error_code ec;
    const fs::path self = fs::read_symlink("/proc/self/exe", ec);
    if (!ec && !self.empty()) return self.string();
    return std::string();
}

} // namespace

ISystemTray* CreateSystemTray(void* nativeWindow) { return new NoTray(nativeWindow); }
ISystemNotifier* CreateSystemNotifier(void* nativeWindow) { return new NoNotifier(nativeWindow); }

bool setAutostart(bool enabled, std::string* error) {
    const fs::path file = autostartFile();
    if (file.empty()) {
        if (error) *error = "HOME is not set";
        return false;
    }
    std::error_code ec;
    if (!enabled) {
        // Removing an entry that is not there is the state we wanted anyway.
        const bool removed = fs::remove(file, ec);
        if (ec) {
            if (error) *error = ec.message();
            return false;
        }
        debugLogf("[autostart] %s (%s)", removed ? "entry removed" : "no entry to remove",
                  file.string().c_str());
        return true;
    }
    const std::string exe = executablePath();
    if (exe.empty()) {
        if (error) *error = "cannot resolve the executable path";
        return false;
    }
    fs::create_directories(file.parent_path(), ec);
    if (ec) {
        if (error) *error = ec.message();
        return false;
    }
    std::ofstream out(file, std::ios::trunc);
    if (!out) {
        if (error) *error = "cannot write " + file.string();
        return false;
    }
    out << "[Desktop Entry]\n"
           "Type=Application\n"
           "Name=proJV studio\n"
           "Comment=proJV desktop assistant\n"
           "Exec=\""
        << exe
        << "\"\n"
           "Terminal=false\n"
           "X-GNOME-Autostart-enabled=true\n";
    debugLogf("[autostart] entry written (%s)", file.string().c_str());
    return true;
}

bool autostartEnabled() {
    const fs::path file = autostartFile();
    if (file.empty()) return false;
    std::error_code ec;
    return fs::is_regular_file(file, ec);
}

#endif // !_WIN32
