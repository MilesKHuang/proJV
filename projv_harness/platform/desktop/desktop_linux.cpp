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
//   Autostart   -- implemented on Linux: a .desktop file under ~/.config/autostart
//                  is the freedesktop convention and needs no library at all.
//                  NOT on macOS: it starts login items from launchd agents under
//                  ~/Library/LaunchAgents and never reads a .desktop file, so
//                  setAutostart refuses there instead of writing an entry that
//                  would never run.
//
// Adding the two missing halves is a self-contained job: link
// libayatana-appindicator / libnotify, keep the same two functions, and report
// available() == true. Nothing above this file changes.
#include "platform/desktop/idesktop.h"

#include "common/debug_log.h"

#ifndef _WIN32

#include <cstdlib>
#include "platform/app/paths.h"
#include "platform/fs_compat.h"
#include <fstream>
#include <string>


namespace {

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
    // macOS has no /proc; getExecutablePath() resolves the binary on every
    // platform (Linux /proc/self/exe, macOS _NSGetExecutablePath).
    return getExecutablePath();
}

} // namespace

ISystemNotifier* CreateSystemNotifier(void* nativeWindow) {
    return new NoNotifier(nativeWindow);
}

bool setAutostart(bool enabled, std::string* error) {
#if defined(__APPLE__)
    // macOS does not read freedesktop autostart entries, so writing one would
    // report success for a setting that never takes effect. Before the
    // executable path could be resolved on macOS this returned false by
    // accident ("cannot resolve the executable path"); say why instead, until a
    // launchd LaunchAgent implementation exists.
    (void)enabled;
    if (error)
        *error = "autostart is not supported on macOS yet (it needs a launchd LaunchAgent)";
    debugLogf("[autostart] refused on macOS: no LaunchAgent support");
    return false;
#else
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
#endif
}

bool autostartEnabled() {
#if defined(__APPLE__)
    // No entry can be written on macOS (setAutostart refuses), so the login item
    // is never on: say so even if an old ~/.config/autostart file is lying around.
    return false;
#else
    const fs::path file = autostartFile();
    if (file.empty()) return false;
    std::error_code ec;
    return fs::is_regular_file(file, ec);
#endif
}

#endif // !_WIN32
