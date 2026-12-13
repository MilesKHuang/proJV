# proJV 0.9.0

0.9 is **feature complete, one step short of a 1.0 promise**. What 1.0 will add is not code: an external
consumer compiled against the released SDK, one more toolchain, a package-manager entry, and a written
stability policy. Until those exist the API may still move in a minor release — that is what 0.9 means.

## The release now carries the library half

`sdk/` travels with the binaries: `include/projv/sdk.h`, the static library, a CMake package config and
the link line per platform. Downloading the archive is enough to embed the engine — no clone.

```cmake
find_package(projv REQUIRED)      # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

## What is new since 0.8.8

- **SDK**: `Harness` is the whole surface — `ask`, a queue, events, three-state approval, sessions with
  undo, a tool table a host fills itself, and a scheduler that drives a harness. Eleven runnable demos in
  `example/`, six to twenty-two lines each.
- **wish mode**: `/wish <goal>` writes its own checklist and keeps taking turns until it is empty, or
  until two replies in a row carry no tool call.
- **squads stay file-driven**: five ship, each a `config.json` plus one prompt per role.
- **a tenth theme**, `proJV`, drawn from the project's own palette.
- **the window** no longer writes `wnd.log` or `frame_cost.txt` on every run; `--frame-stats` is the
  switch that asks for the measurement.
- **docs rewritten** around the five things people come to do, in both languages, plus six depth pages
  under `docs/<lang>/advanced/`.

## Fixes worth naming

- **Linux tests: a same-size rewrite could be invisible to `/undo`.** The snapshot scanner compares
  mtime + size, and WSL2's filesystem hands out an identical stamp for several writes in one tick, so
  the change was missed. The tests now stamp every write distinctly, which is what a human edit looks
  like; the scanner's behaviour is unchanged and the limitation is written down where it lives.
- the config key for the startup theme is `theme` (the docs said `theme_name`, which nothing read).

## Compatibility

- C++20, MSVC 2019+ and gcc 11+; Windows x64 and Linux x64 archives are built by CI from the tag.
- `config.toml` and the session databases from 0.8.x load unchanged.
- No ABI promise: rebuild the library with the same toolchain as your program.

## What is next (the 1.0 gate)

1. a consumer project outside this repository that links the **released** SDK, built in CI;
2. clang or MinGW in that job, so the header proves it is self-contained;
3. vcpkg/conan + a `pkg-config` file;
4. `docs/<lang>/07_decisions.md` grown into a stability policy: what is public, and how a deprecation
   works.
