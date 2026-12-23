# AGENTS.md

proJV is a native C++20 terminal agent for the DeepSeek API: one engine, three front-ends, every
dependency vendored under `projv_harness/external/`. This file carries three things: how to build
and test, what each directory is for, and where the rules live.

## Build and test

Windows (a plain prompt; the script loads the Visual Studio environment itself):

    scripts\clean_and_build.bat            :: configure + build + ctest + package

Linux:

    ./scripts/clean_and_build.sh

Driving the steps yourself:

    cmake -S . -B build -DCMAKE_BUILD_TYPE=Release   # Windows: -G "Visual Studio 16 2019" -A x64
    cmake --build build --parallel                   # Windows: --config Release
    ctest --test-dir build -C Release --output-on-failure

`ctest -L engine` runs one module; `ctest -L sdk` runs the SDK acceptance. The first Windows build
compiles libcurl and FTXUI from source: 15-25 minutes. CI builds and tests Windows and Linux on
every push, so a red build is a broken release.

## What each directory is for

| Path | What lives there |
|---|---|
| `projv_harness/core/agent/` | the one turn loop, roles, squads, wish |
| `projv_harness/core/runtime/` | `Engine` (turns, sessions, tool assembly), the turn chain, the shell |
| `projv_harness/core/context/` | prompts, memory, skills, compaction, token estimate |
| `projv_harness/core/store/` | config, SQLite, snapshots (`/undo`) |
| `projv_harness/core/tool/`, `tools/` | the tool table, and the tools themselves |
| `projv_harness/sdk/` | `Harness` (the only door), the shell glue, squad + daily controllers |
| `projv_harness/view/` | the single derivation every front-end paints |
| `projv_harness/{client,platform,common}/` | DeepSeek HTTP, OS services, small utilities |
| `projv_harness/include/projv/` | `sdk.h`, the one public header |
| `projv_harness/external/` | vendored dependencies (read-only) |
| `application/tui/` | the FTXUI front-end, and the headless `run` subcommand |
| `application/studio/` | the Dear ImGui window |
| `application/projv_files/` | runtime data shipped next to the binary: prompts, squads, theme, pytool |
| `example/` | eleven numbered demos, no assertions, `-target projv_demos` |
| `tests/` | ctest targets; `tests/baseline/` owns the runner and its expected files; `tests/sdk/` the acceptance |
| `scripts/` | `clean_and_build.{bat,sh}` |
| `cmake/` | per-module source lists; `cmake/sdk/` the packaged config |
| `docs/` | `en/` + `zh/`, numbered 01-08; 07 is the rules |

## Test standards

- **Where.** `tests/unit/` for logic (one file per concern), `tests/golden/` for rendered text
  frames, `tests/sdk/` for goal files (assert, print PASS/FAIL, exit non-zero, no API key),
  `tests/e2e/` for the real TUI against a fake API.
- **Filing.** A new test file goes into one of the five explicit lists in `tests/CMakeLists.txt`
  (`ENGINE_TESTS`, `TOOLS_TESTS`, `CLIENT_TESTS`, `VIEW_TESTS`, `STUDIO_TESTS`) -- they are not
  globs. Each list is its own executable with a ctest label.
- **What a test asserts.** Behaviour a user could observe, phrased so its name says what breaks
  when it fails. Not private members, not log lines, not absolute paths, not frame timings.
- **No network, no sleeping.** Use the scripted seams (`testResponder`, `squadResponders`) or the
  fake API in `tests/e2e/fake_server.py`; drive time through an injected clock.
- **A bug fix comes with the test that failed before it.** A behaviour-neutral change makes
  `python tests/baseline/run.py --check` identical; when a baseline moves on purpose, read the diff
  and re-record it in the same commit.

## When a change is done

- **Done means seen to be right.** Compiling and a green ctest are not it: a change is done
  when it has been checked the way a user sees it -- for the window, a screenshot of the real
  running app compared against the same part of the existing GUI.
- **Changing the UI? Read the component that already does it.** `drawHeader`, `drawChatRow`, the
  dialogs in `studio_modals.cpp` and `studio/design/tokens.h` are the reference. Use the same
  geometry and the same tokens; do not write a parallel way to draw the same thing.
- **No number that tokens already name.** `spacePx` / `radiusPx` / `linePx` / `typePx`, and the
  component metrics (`gridGap`, `pagePad`, `iconButton`, `chipH`, `cardH`) are the only place a
  size is chosen; a literal typed at a call site is how misaligned margins happen.
- **Nothing speculative.** No unused helper, no fallback for a case that does not exist.
- **Before the commit.** Read `git diff`, check `git status` has no untracked leftovers, and say
  where it was verified.

## Where the rules live

| If you are | Read |
|---|---|
| building it, or the build says no | `docs/en/01_build.md` |
| changing the TUI or the window | `docs/en/04_front_end.md` |
| changing the engine, or adding a tool | `docs/en/05_engine.md` and `docs/en/advanced/` |
| looking for the rule behind a review comment | `docs/en/07_decisions.md`, and "Things that will be declined" in `CONTRIBUTING.md` |
| running or writing a squad | `application/projv_files/squads/_authoring/squad-authoring.md` |

## Commits and docs

- A user-facing change lands in `docs/en/` and `docs/zh/` (same for `README.md` and
  `README_zh.md`). One language is incomplete.
- Never commit an API key, `config.toml`, `projv_files/sessions/` or logs. `docs/archive/` is local
  design notes: never commit it, never link it from a committed file.
