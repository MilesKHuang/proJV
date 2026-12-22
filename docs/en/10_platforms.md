# 10 · Platforms — what builds, and how far each one is verified

proJV builds on four platforms. Two of them have been used and debugged for a long
time; two build and pass the basic tests. The table is the record at this commit —
a statement of fact, not a support promise.

| Platform | What builds | Status |
|---|---|---|
| **Windows** x64 | `proJV_tui`, `proJV_studio`, the SDK, the release zip | **Main platform**: used and debugged daily; CI builds and tests it on every change |
| **Android** arm64-v8a, x86_64 | `proJV_lib` static library only — no TUI, no studio, no shell (`NoShell`) | **Verified on a real device** through the Android demo app; CI builds both ABIs |
| **Linux** x64 | `proJV_tui`, `proJV_studio` (needs SDL2), the SDK; CI and release job on ubuntu | **Builds; basic tests pass** (WSL Ubuntu 22.04, g++ 11.4: `ctest` 22/22) — not used day to day |
| **macOS** 10.15+ (10.13/10.14 with Boost) | `proJV_tui`, `proJV_studio` (needs SDL2), the SDK | **Compiled on an Apple Silicon Mac: `ctest` 22/22, the studio window opens** — not used day to day; macOS autostart is not supported yet (see below) |

"Basic tests" means `ctest --test-dir build -C Release` — the 22 entries (5 unit binaries,
16 SDK goal programs and 1 studio test).

---

## Windows — the main platform

The build, test and package steps are in [01_build.md](01_build.md). CI builds and runs
the tests on `windows-latest` for every push.

## Linux — builds, basic tests pass

```bash
sudo apt-get install -y libcurl4-openssl-dev libsdl2-dev   # curl + SDL2 for the studio
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure                  # 22/22
```

Verified once: WSL Ubuntu 22.04, g++ 11.4, cmake 3.22 — the library, the TUI and the demos
compile; `ctest` 22/22; `build/example/01_ask` prints `You asked: Hello proJV`. CI runs
`ubuntu-latest`. It has not been used day to day, so expect rough edges outside the tests.

## Android — the library, embedded in a host app

Only `proJV_lib` is built (with the NDK): no TUI, no studio, no tests — the host app brings
its own UI and JNI glue. There is no shell and no process backend on Android
(`CreateProcessRunner()` returns `nullptr`; `BuiltinTools::NoShell` keeps the shell tools out
of the table).

```bash
./scripts/build_android.sh                  # arm64-v8a + x86_64 -> build-android/<abi>/projv/libproJV_lib.a
ABIS=arm64-v8a ./scripts/build_android.sh   # one ABI
# Windows: scripts\build_android.bat
```

HTTPS needs a TLS backend: build with `PROJV_ANDROID_TLS=1 MBEDTLS_ROOT=...` and have the host
pass the CA bundle through `CURLOPT_CAINFO`. Details and the two mbedTLS traps:
[android/README.md](../../android/README.md). CI builds both ABIs; the release job ships
`proJV-<version>-android.tar.gz`.

## macOS — build steps

Two paths, depending on the system:

- **Modern macOS (10.15 and later)**: `std::filesystem` is native, build as is.
- **macOS 10.13 / 10.14**: no `std::filesystem` — pass `-DPROJV_LEGACY_FS=ON` and
  `platform/fs_compat.h` switches every `fs::` to `boost::filesystem`: same sources, another
  implementation underneath.

> Status: compiled and tested on an Apple Silicon Mac (the 10.15+ path, SDL2 studio
> included): `ctest` 22/22 and the studio window opens. The steps below are what was run;
> if a new machine gets stuck, see Troubleshooting. Known gap: turning on "start at login"
> is refused on macOS (`autostart is not supported on macOS yet`) — a login item there is a
> launchd LaunchAgent, not the Linux `.desktop` entry.

### A. Modern macOS (10.15+)

**1. Toolchain** (skip if present)

```bash
xcode-select --install            # Command Line Tools: clang++ / make
brew install cmake pkg-config     # only for the window (studio): brew install sdl2
```

**2. Sources**

```bash
git clone <repo> proJV && cd proJV
git checkout feat/platform-android
```

**3. Configure**

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

- C++17 is the default (`-DPROJV_CXX_STANDARD=17`; 20 is accepted too).
- curl comes from `find_package(CURL)`: it finds the system libcurl in the SDK (SecureTransport,
  **no openssl needed**); a Homebrew curl works too.
- Without SDL2 the studio is skipped automatically; to skip it explicitly add
  `-DPROJV_BUILD_STUDIO=OFF`.

**4. Build**

```bash
cmake --build build --parallel      # or --parallel $(sysctl -n hw.ncpu)
```

**5. Test** (expect 22/22)

```bash
ctest --test-dir build --output-on-failure
```

**6. Smoke**

```bash
./build/example/01_ask              # no key: You asked: Hello proJV
```

**7. Baseline** (optional; needs the studio, i.e. SDL2)

```bash
python3 tests/baseline/run.py --check        # expect: all baselines identical
```

### B. macOS 10.13 / 10.14 (no std::filesystem)

**1. Toolchain**: Xcode 10.1 Command Line Tools (Apple clang 10 — enough for C++17 library
features, no `std::filesystem`, which is why Boost is needed).

**2. Boost.Filesystem** (since 1.69 filesystem no longer needs the system library; 1.74+ advised)

```bash
# With a working Homebrew:
brew install boost
# On old systems where brew no longer works, build it into $HOME/boost:
#   download and unpack boost_1_74_0.tar.bz2, then
cd boost_1_74_0
./bootstrap.sh --prefix=$HOME/boost
./b2 --with-filesystem --with-system link=static --prefix=$HOME/boost install -j4
```

**3. Configure**

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DPROJV_LEGACY_FS=ON \
  -DBoost_ROOT=$HOME/boost \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=10.13 \
  -DPROJV_BUILD_STUDIO=OFF
```

- `-DPROJV_LEGACY_FS=ON` defines `PROJV_LEGACY_FS`, runs
  `find_package(Boost COMPONENTS filesystem)` and links `Boost::filesystem`.
- With a brew boost the `-DBoost_ROOT=` may be omitted (`$(brew --prefix boost)` works too).
- `CMAKE_OSX_DEPLOYMENT_TARGET=10.13` pins the minimum system.

**4. Build / 5. Test / 6. Smoke**: same as steps 4–6 of A.

### Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `find_package(Boost)` fails | pass `-DBoost_ROOT=$(brew --prefix boost)` or `$HOME/boost` |
| link error: `boost::system` undefined | Boost older than 1.69: change `COMPONENTS filesystem` to `COMPONENTS filesystem system` in `CMakeLists.txt`, or use 1.74+ |
| `find_package(CURL)` fails | `brew install curl`, then `-DCURL_ROOT=$(brew --prefix curl)`; never turn verification off |
| `std::filesystem` errors on 10.13/14 | `-DPROJV_LEGACY_FS=ON` was not passed |
| studio not built | no SDL2 -> `brew install sdl2`, or accept `-DPROJV_BUILD_STUDIO=OFF` |

### One-minute checklist

1. `xcode-select --install` done, `clang++ --version` answers
2. `cmake -S . -B build ...` ends with `-- Configuring done`
3. `cmake --build build --parallel` reaches `[100%]`
4. `ctest --test-dir build --output-on-failure` -> `100% tests passed, 0 tests failed out of 22`
5. `./build/example/01_ask` -> `You asked: Hello proJV`
6. (SDL2 present) `python3 tests/baseline/run.py --check` -> `all baselines identical`
