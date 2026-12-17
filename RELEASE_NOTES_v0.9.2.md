# proJV 0.9.2

0.9.2 takes the engine **off the desktop**: the same `projv::Harness` now builds for Android, and a
sibling host application (`android-projv`) runs it on a phone. C++17 becomes the default standard so
the old macOS toolchains the project is ported to can build the same sources.

## Android

- **`proJV_lib` builds for Android with the NDK** (arm64-v8a and x86_64): `-DANDROID` selects the
  ANDROID branch of `CMakeLists.txt` — the library only, no TUI, studio, tests or packaging — and the
  host passes its own TLS-enabled libcurl (`-DCURL_INCLUDE_DIR`, `-DCURL_LIBRARY`).
  `android/` + `scripts/build_android.sh|bat` build both ABIs; CI has an `android` job and the release
  ships `proJV-<version>-android.tar.gz` (the static library per ABI plus `sdk.h`).
- **`BuiltinTools::NoShell`** — a host without a shell removes `exec_shell`, `task_output`,
  `format_file` and the python tools from the tool table *and* from the capability map the model sees.
- **`PlatformHooks`** — `canWrite` (the host's write veto, installed on the turn thread for each turn)
  and `readAsset` (prompts and other read-only resources served from the host package, e.g. APK
  assets, instead of the file system).
- **`HarnessConfig::memoryPrompt`** — the host's wording for the `[MEMORY]` block header; a host prompt
  is injected even while the memory file has no items (the built-in header stays absent then).
- **`HarnessConfig::turnBlock`** — host text that rides on every request without ever being stored
  (a fresh device location, for example); `HarnessConfig::maxToolIters` puts a visible per-turn tool
  budget in the request (and strips the tools once it is spent).
- **`PROJV_CA_BUNDLE`** — an extra PEM bundle trusted by the HTTP client (Android's mbedTLS has no
  system trust store).

## macOS

- An APPLE branch in `cmake/sources/platform.cmake` (the POSIX sources are reused) and
  `-DPROJV_LEGACY_FS=ON`, which routes `fs::` to Boost.Filesystem for macOS 10.13 / 10.14, whose
  libc++ has no `std::filesystem`.
- `docs/<lang>/10_macos.md` (step-by-step for both the old and the modern macOS) and
  `docs/<lang>/10_platforms.md` (what builds and how far each OS is verified). macOS is not part of
  CI; the 10.13 / 10.14 path is documented from the code, not exercised on a machine here.

## Build

- **C++17 by default** (`-DPROJV_CXX_STANDARD=20` still builds the same sources).
- **toml11 replaces toml++** for `config.toml` — same file, same keys, same tolerant reads of a
  missing or mistyped key.
- `projv_harness/platform/fs_compat.h` is the single `fs::` alias every source includes.
- `scripts/clean_and_build.{sh,bat}` gain the optional Android step; `scripts/build_android.*` build
  the Android library.

## Fixes worth naming

- **`events::toolArgsHead` cuts on a UTF-8 boundary** — a CJK tool argument was split mid-character;
  the host's JSON dump then aborted on the invalid UTF-8.
- **`Session::applyCompaction` returns its cursor** — the function fell off its end (undefined
  behaviour): SIGSEGV on arm64 when compaction ran.
- **`~Harness` joins its worker before the callbacks are destroyed.**
- **a reply that stopped at `max_tokens` continues by itself** (up to two `finish_reason=length`
  rounds in the same turn; the old path left a half sentence and no way forward).
- **daily `state.json` is written atomically** and an empty read is ignored — two drivers on the
  phone could fire every 60 s while the other one was rewriting the file.
- **the Windows process runner bounds its wait for the pipe reader** after the child exits (a
  daemon that inherited stdout could keep a turn waiting forever).
- **`newChat` inside the same second gets its own session database** (`_2`, `_3`, …).
- **Linux tests build on gcc** (`<cstddef>` in a test, a `file_time` assertion that assumed an epoch).
- a long todo brief is cut on a UTF-8 boundary, so the archived overview stays valid UTF-8.

## The Android app

The phone host lives in its own repository: <https://github.com/MilesKHuang/android-projv>
(Kotlin + Compose; four profiles — Daily Briefing, Idea Hollow, Places to Go, General Assistant — a
two-level to-do list, memory, bilingual UI). It links the released `proJV_lib` for both ABIs.

## Compatibility

- C++17 is the floor; C++20 still builds with `-DPROJV_CXX_STANDARD=20`.
- Windows x64 and Linux x64 archives, and `proJV-<version>-android.tar.gz`, are built by CI from the tag.
- `config.toml` and the session databases from 0.8.x / 0.9.0 load unchanged.
- No ABI promise: rebuild the library with the same toolchain as your program.

## What is next (the 1.0 gate)

1. a consumer project outside this repository that links the **released** SDK, built in CI;
2. clang or MinGW in that job, so the header proves it is self-contained;
3. vcpkg/conan + a `pkg-config` file;
4. `docs/<lang>/07_decisions.md` grown into a stability policy: what is public, and how a deprecation
   works.
