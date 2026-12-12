# AGENTS.md

proJV is a native C++20 terminal agent for the DeepSeek API: one engine, three front-ends, every
dependency vendored under `projv_harness/external/`. The pages live in `docs/en/` (mirror
`docs/zh/`), numbered 01-08. This file carries only what you cannot infer from the code.

## Commands

Windows (a plain prompt; the script loads the Visual Studio environment itself):

    scripts\clean_and_build.bat            :: configure + build + ctest + package

Linux:

    ./scripts/clean_and_build.sh

Driving the steps yourself:

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release   # Windows: -G "Visual Studio 16 2019" -A x64
    cmake --build build --parallel                   # Windows: --config Release
    ctest --test-dir build -C Release --output-on-failure

- Changing code means building and running the whole suite: CI builds and tests Windows and
  Linux on every push, so a red build is a broken release.
- New behaviour needs a test filed in one of the five explicit lists in `tests/CMakeLists.txt`
  (`ENGINE_TESTS`, `TOOLS_TESTS`, `CLIENT_TESTS`, `VIEW_TESTS`, `STUDIO_TESTS`) -- they are not
  globs. Each list is its own executable with a ctest label.
- A change that claims to be behaviour-neutral must leave `python tests/baseline/run.py --check`
  identical: event stream, view model, request shape, counts.
- Paths that need a live model have a headless harness: build with `-DPROJV_BUILD_E2E=ON`, then
  `powershell -NoProfile -ExecutionPolicy Bypass -File tests\e2e\run_e2e.ps1`.
- The first Windows build compiles libcurl and FTXUI from source: 15-25 minutes.

## Rejected in review

- **`IProcessRunner` is not a pool.** One child at a time per runner, and one owner per runner:
  `Run()` holds the lock for the whole child, `Cancel()` only targets its own. The TUI and the
  headless path own one for the process, the studio one per pane, a squad worker its own.
  Adding a runner means adding an owner.
- **No source file prefixes its include with a tree name.** `projv_harness/` and `application/`
  are both include roots, so `"core/agent/agent.h"` and `"tui/app_tui.h"` resolve as written.
  Moving a module edits CMake, not three hundred includes.
- **Every extension is a file.** Skills, squads, roles, themes, pytool folders, prompt files, and
  MCP servers declared in `projv_files/mcp.json` (external processes over stdio JSON-RPC). No
  plugin registry, no package manager, nothing the binary loads as code.
- **No colour outside the theme system.** A front-end reads `ThemeColors`
  (`projv_harness/view/theme_colors.h`) or a theme JSON; a new visual element needs a theme field,
  never a literal RGB.
- **The two front-ends do not diverge.** Everything a user reads comes from
  `projv_harness/view/view_model.h`, and `proJV_lib` stays front-end neutral (no FTXUI, no ImGui
  type in it). A change that alters what is on screen needs `tests/unit/test_view_model.cpp` to
  agree.
- **A squad never writes outside the tool roots** (`ToolPaths`): the workspace and `projv_files`,
  never `sessions/` or `logs/`.
- **Prompt text is not a tool inventory.** The per-turn capability map is the only list the model
  reads (`projv_harness/core/context/context_assembler.cpp`); never let a seeded prompt contain
  the `tools available:` trigger literally -- `parseAvailableTools` would read the prose as a list.
- **`projv_harness/include/projv/sdk.h` is the one public header** and includes nothing from the
  tree. A second one needs the same rule plus a line in `docs/<lang>/05_engine.md`; the internal
  glue (`projv_harness/sdk/harness_impl.h`) is included by nothing outside `sdk/`.
- **The version lives in one place**: `project(proJV VERSION ...)` in `CMakeLists.txt`.
- **`projv_harness/external/` is read-only.** A new directory needs a row in the table below, and
  the row is part of the change; local fixes go upstream.

## Vendored dependencies

| Directory | Version | License | Used by |
|---|---|---|---|
| `FTXUI-7.0.3` | 7.0.3 | MIT | `proJV_tui` |
| `imgui-1.93.0-docking` | 1.93.0 (docking) | MIT | `proJV_studio` |
| `SQLiteCpp-3.3.3` | 3.3.3 | MIT | `proJV_lib` |
| `curl-8.21.0` | 8.21.0 | curl | `proJV_lib` (Windows only) |

Linux links the system SDL2 (`libsdl2-dev`) the way it links the system curl, so SDL2 is not a
vendored directory.

## Commits and docs

- A user-facing change lands in `docs/en/` and `docs/zh/` (same for `README.md` and
  `README_zh.md`). One language is incomplete.
- Never commit an API key, `config.toml`, `projv_files/sessions/` or logs.
- `docs/archive/` is local design notes: never commit it, never link it from a committed file.
  Rationale that has to be public goes to `docs/en/` + `docs/zh/`.

## Where to look

| If you are | Read |
|---|---|
| building it, or the build says no | `docs/en/01_build.md` |
| changing the TUI or the window | `docs/en/04_front_end.md` |
| changing the engine, or adding a tool | `docs/en/05_engine.md` and `docs/en/advanced/` |
| looking for the rule behind a review comment | `docs/en/07_decisions.md` |
