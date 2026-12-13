# proJV SDK (the library half of this release)

This folder ships the engine as a library: an installed header and one static library.

```
sdk/include/projv/sdk.h          the whole public surface -- one header, no internal includes
sdk/lib/libprojv_lib.a          Linux
sdk/lib/proJV_lib.lib           Windows (MSVC)
sdk/lib/cmake/projv/            a package config: find_package(projv) works with -Dprojv_DIR=<this>
```

## Link it

```cmake
find_package(projv REQUIRED)                    # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>

projv::Harness h({.apiKey = key, .workspace = "."});
std::puts(h.ask("Hello proJV").c_str());
```

No key needed while you are wiring it up: `projv::demoConfig()` answers with a canned reply.

## What it needs at link time

| Platform | Link line beyond `projv::sdk` |
|---|---|
| Windows (MSVC) | `libcurl.lib` (Schannel build), `crypt32 ole32 shell32 comctl32 comdlg32 gdi32 user32 dbghelp advapi32 pdh psapi` |
| Linux | `-lcurl -lpthread -ldl` |

SQLite is compiled into the library; nothing to add. The window half (Dear ImGui, SDL2, OpenGL) is
**not** in the library — a host draws its own interface, or uses the two front-ends in this
release.

## What is not promised

No ABI stability: the header is source-compatible and the library is built with MSVC
2019+/gcc 11+ and C++20. Rebuild the library with the same toolchain as your program.
