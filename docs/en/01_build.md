# Build it: clone → binary → package

You need CMake 3.16+, a compiler and nothing else. Every dependency ships in
`projv_harness/external/` (FTXUI, Dear ImGui, libcurl on Windows, SQLiteCpp, json, doctest): no
package manager, no submodules, no network beyond the clone.

## Windows (MSVC 2019+)

```bat
git clone https://github.com/MilesKHuang/proJV && cd proJV
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat" x64
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

First build compiles libcurl and FTXUI from source: 15-25 minutes. Later ones take seconds.

`clean_and_build.bat` is the same four steps plus `cpack`, from an empty `build/`.

## Linux (gcc 11 / Ubuntu 22.04 tested)

```bash
sudo apt-get install -y libcurl4-openssl-dev libsdl2-dev   # curl is the system's; SDL2 is the window's
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

`libsdl2-dev` is optional: without it the window is skipped (`PROJV_BUILD_STUDIO=OFF`) and the
library, the TUI and every test still build. `clean_and_build.sh` is the same, plus `cpack`.

## What you get

| Target | What it is |
|---|---|
| `proJV_lib` | the engine, one static library |
| `projv::sdk` | an ALIAS of `proJV_lib` — the library half of the SDK, no second build |
| `proJV_tui` | the terminal UI, includes the headless `run` subcommand |
| `proJV_studio` | the window (skipped when SDL2 is absent) |
| `projv_demos` | the eleven demos in `example/`, each runnable with no key |

Useful switches: `-DPROJV_BUILD_TESTS=OFF`, `-DPROJV_BUILD_EXAMPLES=OFF`,
`-DPROJV_BUILD_STUDIO=OFF`, `-DPROJV_BUILD_E2E=ON` (the end-to-end harness).

## Package a release

```bash
cpack --config build/CPackConfig.cmake -B dist      # proJV-<version>-<platform>.zip / .tar.gz
```

The archive holds `proJV_tui`, `proJV_studio`, `projv_files/{squads,theme,pytool}`, `README*.md`
and `LICENSE`. `prompts/`, `mcp.json`, `memory.md`, `sessions/` and `logs/` are created on the
first run — shipping them would ship somebody's history. See [first-run](02_first_run.md) for what
the person unzipping it sees.

## Embedding the engine in your own program

The library half, in four lines of CMake:

```cmake
add_subdirectory(projv)                       # this repository
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>                        // the one public header
projv::Harness h({.apiKey = key, .workspace = "."});
std::puts(h.ask("Hello proJV").c_str());
```

The include path is already on the target (`include/` is `PUBLIC`), and `example/` holds eleven
working programs from six lines to twenty. `example/README.md` says which one to open for what;
[engine](05_engine.md) explains what each part is.

**Not there yet, stated plainly:** `cmake --install` ships the binaries, not the header and not a
`projv::sdk` package config. A consumer vendors this repository and uses `add_subdirectory`. If
you need `find_package(projv)`, that work is not done.
