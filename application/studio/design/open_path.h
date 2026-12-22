// proJV studio -- "open this file with the desktop's default program".
//
// Lives next to chrome.h, in the studio, and not in projv_harness/platform: the
// window is the only caller (a double-click in the file tree), and the studio tree
// is the one this round is allowed to change. ImGui-free: two platform calls behind
// one signature, so the draw code has no #ifdef in it.
//
// Windows uses ShellExecuteW (the WIDE entry point), not the ANSI ShellExecuteA of
// ISystemUtil::OpenUrl: a local path outside the ANSI codepage has to survive the
// trip to the shell. Linux and macOS use the desktop's own opener -- xdg-open and
// open -- exec'd directly, never through a shell string.
#pragma once

#include <string>

namespace studio {

// Open `path` with whatever the desktop uses for that file type. The process it
// starts is not waited for. False + `error` when the request could not be issued or
// the platform refused it; the caller puts that in its receipt and does not crash.
bool openLocalPath(const std::string& path, std::string* error);

} // namespace studio
