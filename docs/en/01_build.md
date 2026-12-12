# 01 · Build

**The short version: run `scripts/clean_and_build.bat` (Windows) or `./scripts/clean_and_build.sh` (Linux).** It
checks the environment, configures, builds, runs the 21 test targets and packs a release. The
rest of this page is what to do when one of those steps says no.

## 1. Environment: what must exist, and how to be sure

Both scripts stop at the first missing piece and name it. To check by hand, run these; the right
column is the fix.

| Check | Windows | Linux | If it fails |
|---|---|---|---|
| CMake 3.16+ | `cmake --version` | `cmake --version` | install CMake, or `winget install Kitware.CMake` |
| a C++20 compiler | `cl` (from a VS prompt) | `g++ --version` (11+) | install VS 2019+ Build Tools / `apt install build-essential` |
| the VS environment | `vcvarsall.bat x64` already called | — | `scripts/clean_and_build.bat` calls it for you; a bare `cmake` from a plain prompt has no compiler |
| python 3 (tests only) | `py -3 --version` | `python3 --version` | optional: without it the end-to-end harness and the docs map are skipped, the suite still runs |
| SDL2 (window only) | bundled via ImGui + Win32, nothing to install | `pkg-config --exists sdl2` | `apt install libsdl2-dev`; without it the window is skipped (`-DPROJV_BUILD_STUDIO=OFF`) |
| libcurl (Linux only) | built from `projv_harness/external/` | `curl-config --version` | `apt install libcurl4-openssl-dev` |

Nothing else is fetched: FTXUI, Dear ImGui, SQLiteCpp, json, doctest and libcurl's Windows build
all live in `projv_harness/external/`. There are no submodules and no package manager step, so a
clone plus the table above is a complete build environment.

**Self-correct rules** — the three that actually happen:

- *"cmake: command not found"* → CMake is not on `PATH`. Reinstall it "for all users", or use the
  full path; do not copy a `cmake.exe` into the tree.
- *"No CMAKE_CXX_COMPILER could be found"* → the VS environment was not loaded. Run
  `scripts/clean_and_build.bat`, or `call vcvarsall.bat x64` in this shell first.
- *"Could not find SDL2"* → the window cannot build here. Either install it, or pass
  `-DPROJV_BUILD_STUDIO=OFF` and everything else still builds.

## 2. Build it

Windows, from a plain prompt (the script loads the VS environment itself):

```bat
git clone https://github.com/MilesKHuang/proJV && cd proJV
scripts/clean_and_build.bat
```

Linux:

```bash
git clone https://github.com/MilesKHuang/proJV && cd proJV
./scripts/clean_and_build.sh
```

Both end with `ctest` and `cpack`. The first Windows build compiles libcurl and FTXUI from
source (15-25 minutes); later ones are seconds. To drive the steps yourself:

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release     # Windows: -G "Visual Studio 16 2019" -A x64
cmake --build build --parallel                     # Windows: --config Release
ctest --test-dir build -C Release --output-on-failure
cpack --config build/CPackConfig.cmake -B dist
```

## 3. What a release ships — and what it does not

`cpack` produces `proJV-<version>-<platform>.zip|tar.gz` containing exactly this:

```
proJV_tui            proJV_studio            projv_files/{squads,theme,pytool}
README.md  README_zh.md  LICENSE
```

Created on first run, deliberately not shipped: `config.toml` (your key), `prompts/` (you may
have edited it), `mcp.json`, `memory.md`, `sessions/`, `logs/`.

**The release also carries the library half**, under `sdk/`:

```
sdk/include/projv/sdk.h                    the whole public surface, one header
sdk/lib/libprojv_lib.a | proJV_lib.lib     the engine as a static library
sdk/lib/cmake/projv/projv-config.cmake     a package config
sdk/README.md                              the link line per platform
```

So a consumer who downloads the archive can embed the engine without cloning anything:

```cmake
find_package(projv REQUIRED)      # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>
projv::Harness h({.apiKey = key, .workspace = "."});
```

The library needs what the app needs at link time — curl (the vendored static lib on Windows, the
system's on Linux) and the system frameworks listed in `sdk/README.md`; SQLite is compiled in. The
window half (Dear ImGui, SDL2, OpenGL) is **not** in the library: a host draws its own interface.

What is not promised: ABI stability. The header is source-compatible, the library is C++20 built
with MSVC 2019+ or gcc 11 — rebuild it with the same toolchain as your program. Inside:
[05_engine](05_engine.md).

## 4. Options worth knowing

| Switch | Effect |
|---|---|
| `-DPROJV_BUILD_TESTS=OFF` | no test targets (faster configure, same binaries) |
| `-DPROJV_BUILD_EXAMPLES=OFF` | no `projv_demos` target |
| `-DPROJV_BUILD_STUDIO=OFF` | no window; the library, the TUI and the tests are unaffected |
| `-DPROJV_BUILD_E2E=ON` | the end-to-end harness (`tests/e2e/run_e2e.ps1` drives the real TUI against a fake API) |

## 5. What you get

| Target | What it is |
|---|---|
| `proJV_lib` | the engine, one static library |
| `projv::sdk` | an alias of `proJV_lib` — the library half of the SDK, no second build |
| `proJV_tui` | the terminal UI, including the headless `run` subcommand |
| `proJV_studio` | the window (skipped when SDL2 is absent) |
| `projv_demos` | the eleven programs in `example/`, each runnable with no key |
