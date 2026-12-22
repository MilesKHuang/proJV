# proJV 0.9.3

0.9.3 is the first release built and run on a Mac, and it rebuilds the studio's home page:
the left column becomes two tabs, every pane gets a numbered identity and a real sleep,
and the desk comes back after a restart.

## macOS

- **The first real build on an Apple Silicon Mac** — thanks to 于鹏飞 (PengFei Yu), who
  compiled, ran and debugged it. What that first run exposed, fixed here:
  - `getExecutablePath()` (`platform/app/paths`): `GetModuleFileNameW` on Windows,
    `_NSGetExecutablePath` + `realpath` on macOS, `/proc/self/exe` on Linux — used by
    `--post-install`, the POSIX autostart path and the MCP test's fake server path
    (macOS has no `/proc`);
  - the studio's macOS font list (Menlo / STHeiti / Hiragino / Songti / Helvetica);
  - a 3.2 Core + forward-compatible GL context with `#version 150`, and the UI scale
    fixed at 1.0 (Retina points — `SDL_GetDisplayDPI` reports the panel's physical DPI);
  - `absorb_report`: an empty reports folder stays empty (`fs::absolute("")` is the
    current directory under libc++);
  - the copy probe injects Cmd on macOS and loads the platform's own CJK face;
  - the Files panel's trailing zero-size `Dummy` (the ImGui "cursor past content max"
    assert);
  - "start at login" is refused on macOS with an explicit message: a login item there is
    a launchd LaunchAgent, not the Linux `.desktop` entry.
- `docs/<lang>/10_platforms.md` and both READMEs say macOS is compiled and tested.

## Studio

- **Pane cards say what they are**: `#<slot+1> <workspace>: <session title>`, the state
  word (`Idle`, `starting...`, `failed`, `Sleeping zzZ`) and the three resource bars. A
  sleeping pane shows `-` for all three.
- **The left column has two tabs**, Sessions (default) and Files, under the Daily card.
  The Sessions/Files splitter is gone; the fold chevron lives on the tab strip, and a
  folded column keeps a rail with the expand chevron.
- **Double-click a file to open it** with the desktop's default program (`ShellExecuteW`
  on Windows, `xdg-open` on Linux, `open` on macOS). The `>`/`@` row icons and the
  context menu still send the path / `@path`.
- **A 15-slot pane table**: the slot index is the pane's identity across restarts. A new
  pane takes the smallest free slot; `+ New` at 15 refuses with a receipt.
- **Sleep and wake**: a non-focused, ready, idle pane sleeps after 15 minutes out of
  focus (the runtime and the runner are released; identity, draft and transcript stay).
  Focusing it wakes it and reopens its session; focusing is the only wake trigger.
- **The desk survives a restart**: `projv_files/studio_state.json` records each pane
  (`id`, `workspace`, `session`, `title`, `sleeping`) and the focused slot. Start-up shows
  every card first, then initialises the awake ones one per frame; an interrupted turn is
  not resumed (the engine starts from Idle).
- `--demo-sleep` and `--tab files` for acceptance screenshots.

## Daily

- `DailyScheduler` has no thread of its own: the host drives `pollOnce` (the Studio's
  daily tick, the phone's daily lane). One day-roll covers every host.
- A day roll no longer races the harness worker on the session storage.

## Fixes

- ESC and quit reach the helpers a `dispatch_agents` batch sent out.

## Compatibility

- `config.toml` and the session databases from 0.8.x / 0.9.x load unchanged.
- No ABI promise: rebuild the library with the same toolchain as your program.
