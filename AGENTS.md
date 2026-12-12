# AGENTS.md

proJV is a native C++20 terminal agent for the DeepSeek API: one binary, deps vendored
under `external/`. The pages live in `docs/en/` (mirror: `docs/zh/`), numbered 01-08; this file
only carries what you cannot infer from code.

## Build and test

Windows (MSVC 2019 or newer, plain cmd prompt):

    call "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat" x64
    cmake -S . -B build -G "Visual Studio 16 2019" -A x64
    cmake --build build --config Release --parallel
    ctest --test-dir build -C Release --output-on-failure

Linux (needs `libcurl4-openssl-dev` and, for the GUI, `libsdl2-dev`):

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
    cmake --build build --parallel
    ctest --test-dir build --output-on-failure

- Changing code means building AND running the whole suite: CI runs the same `ctest` on
  every push and tag, so a red build is a broken release.
- New behaviour needs a test in `tests/unit/`, and the file must be added to one of the
  five explicit lists in `tests/CMakeLists.txt` (they are not globs): `ENGINE_TESTS`,
  `TOOLS_TESTS`, `CLIENT_TESTS`, `VIEW_TESTS`, `STUDIO_TESTS`. Each becomes its own
  executable with a ctest label, so `ctest -L engine` runs one module. A header with
  no test at all is grandfathered in `tests/unit/NO_TEST.md`; a *new* one fails
  `python scripts/doctor.py`.
- Two more gates, both cheap and both about the tree rather than the code:
  `python ci/check_deps.py` (which module may include which; the rule is in
  `docs/en/07_decisions.md` 14) and `python ci/check_includes.py`
  (a quoted include that resolves to nothing). `scripts/baselines.ps1 -Check`
  compares the event stream, the view model and the test counts against the recorded
  baselines -- the gate for a change that claims to be behaviour-neutral.
- First Windows build compiles libcurl and FTXUI from source: expect 15-25 minutes.
- The SDK has two folders with two readers, and they stay apart. `tests/sdk/` is the
  ACCEPTANCE: six goal files that assert, print PASS/FAIL per check, exit non-zero on
  failure and need no API key -- `ctest --test-dir build -C Release -L sdk`.
  `examples/` is for a PERSON: `ask`, `stream`, `tool`, `approve`, `squad`, `daily`,
  five to twenty lines each, no assertions, `-target projv_demos`, and with no key
  `demoConfig()` answers with a canned reply so they run anywhere. A demo that needs a
  fixture to grow has stopped being a demo: the fixture goes into a goal file instead.
  `projv::sdk` is an alias of `proJV_lib` -- one engine, no second build.
- Paths that need a live model (the `view_image` round, `F3` context injection) have
  a headless harness: build with `-DPROJV_BUILD_E2E=ON`, then run
  `powershell -NoProfile -ExecutionPolicy Bypass -File tests\e2e\run_e2e.ps1`. It drives the
  real `TuiApp` against `tests/e2e/fake_server.py` and prints one PASS/FAIL line per check.

## Do not

- Do not turn `IProcessRunner` into a pool or drop its lock. One child process at a
  time *per runner* is the design: `Run()` holds the runner's lock for the whole child
  and `Cancel()` only ever targets its own child. The TUI and the headless paths own
  one runner for the process; the studio owns one **per pane** (`Pane::runner`), so one
  pane's ESC cannot cancel another pane's shell. Adding a runner means adding an owner,
  never a pool. The reasoning is written out in `src/platform/process/iprocess_runner.h`.
- Every extension is a file: skills (prompt injection) and squads (multi-agent), roles, themes, pytool folders, prompt files, and MCP
  servers declared in `projv_files/mcp.json`. MCP servers are external processes spoken to over
  stdio JSON-RPC -- never loaded as code, never registered through a plugin registry, never
  installed through a package manager. Do not add a plugin registry, a package manager, or
  anything the binary loads as code.
- Do not introduce colors outside the theme system. A front-end may only read
  `ThemeColors` (`src/view/theme_colors.h`) or the theme JSON in `projv_files/theme/`;
  each front-end owns its own conversion (`theme_map.cpp` for FTXUI, the studio's own
  for ImGuiCol). A new visual element needs a theme field, never a hardcoded RGB.
- The two front-ends must not diverge. Anything the user reads -- a label, a colour
  reference, a derived summary, a row order -- comes from `src/view/view_model.h`,
  not from the front-end's own copy. `proJV_lib` stays front-end neutral: no FTXUI
  and no ImGui type in it, and imgui/SDL2 only appear in `studio/`. A change that
  alters what is on screen needs `tests/unit/test_view_model.cpp` to agree.
- Do not let a squad write outside the tool roots. squads may write the workspace and
  `projv_files` (prompts, skills, squads, theme, pytool, `mcp.json`) -- the same roots as the main
  agent, enforced by `ToolPaths` -- but must report which files they changed, and never touch
  `projv_files/sessions/` or `projv_files/logs/` (read-only). A squad's own `config.json`
  decides which tools it gets; a squad with `exec_shell` has the full power of the shell.
- Prompt text is not a documentation site. The per-turn capability map
  (`src/core/context/context_assembler.cpp`) is the only list of tools the model reads: do not
  re-add a tool inventory to `prompts/*.md`, and never let the seed contain the allowlist
  trigger literally (`parseAvailableTools` would read the prose as a tool list).
- `include/projv/sdk.h` is the ONE public header and it includes nothing from the tree. A
  second header under `include/` needs the same rule (self-contained) and a line in
  `docs/en|zh/engine.md`; the internal glue stays in `projv_harness/sdk/harness_impl.h`,
  which nothing outside `sdk/` may include (`check_deps.py` module `sdk`).
- Do not change the version anywhere except `project(proJV VERSION ...)` in `CMakeLists.txt`.
- Do not modify `external/` (vendored third-party code). A new vendored directory is
  allowed only by adding a row to the "Vendored dependencies" table below; once it
  lands it is read-only -- local fixes go upstream, not into the copy.

## Vendored dependencies

One row per directory in `external/`: version, license, and the target that needs it.
A directory without a row is a review rejection.

| Directory | Version | License | Used by |
|---|---|---|---|
| `FTXUI-7.0.3` | 7.0.3 | MIT | `proJV_tui` |
| `imgui-1.93.0-docking` | 1.93.0 (docking branch) | MIT | `proJV_studio` |
| `SQLiteCpp-3.3.3` | 3.3.3 | MIT | `proJV_lib` |
| `curl-8.21.0` | 8.21.0 | curl | `proJV_lib` (Windows only) |

`proJV_studio`'s Linux half links the SYSTEM SDL2 (`libsdl2-dev`), the same
treatment libcurl gets there, so SDL2 is not a vendored directory.

## Docs and commits

- Every user-facing change lands in both `docs/en/` and `docs/zh/` (same for `README.md` and
  `README_zh.md`). A one-language change is incomplete.
- Never commit an API key, `config.toml`, `projv_files/sessions/` or logs.
- `CONTRIBUTING.md` / `CONTRIBUTING_zh.md` stay the full human-facing guide; this file is the
  short version for agents. When build steps or prohibitions change there, change them here too.
- `docs/archive/` is gitignored design notes: never commit it (no `git add -f`,
  no `!` exception) and never link it from a committed file (`README*`, code
  comments, release notes, CMake comments). Rationale that must be public goes
  to `docs/en/` + `docs/zh/`.

## Layout

```
projv_harness/            # the library: everything a host links
  external/               # vendored deps, beside the code that is built against them
  include/projv/sdk.h     # the installed header
  common/ client/ core/ platform/ sdk/ tools/ view/
application/              # the hosts
  tui/                    # FTXUI + the `run` subcommand (headless shares the binary)
  studio/                 # ImGui
example/                  # the numbered demos (01_ask .. 11_daily) + README.md
application/projv_files/  # what the program READS at run time (prompts, squads, skills...)
tests/                    # ctest targets; tests/baseline/ owns the runner AND its expected files
scripts/                  # for a person: doctor.py, clean_and_build, the doc generator
ci/                       # for the gate: module boundaries, include resolution
docs/  cmake/  assets/
```

Three points that are easy to get wrong:

- **No source file prefixes its includes with a tree name.** `SRC_DIR` is `projv_harness/` and
  `APP_DIR` is `application/`, both on the include path, so `"core/agent/agent.h"` and
  `"tui/app_tui.h"` resolve as written. Moving a module means editing CMake, not 300 includes.
- **`cmake/` stays at the root.** It is the build *of the whole tree* (one `CMakeLists.txt`
  includes `cmake/sources/*.cmake`), so it cannot live inside the library it also builds the
  hosts for. A shipped package is unaffected: it carries `projv_files/` next to the binary,
  which is why the source copy lives under `assets/`.
- **`scripts/` is for a person, `ci/` is for the gate.** `scripts/doctor.py` checks a machine
  against what the build needs; `scripts/clean_and_build.*` is the one build command; `ci/` holds
  the two rules CI enforces. A third folder of checks would be a second place to keep true, so a
  new rule goes in `ci/` only when a user can observe what it protects.
