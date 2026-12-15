# 10 · Building on macOS (step by step)

Two paths, depending on the system:

- **Modern macOS (10.15 and later)**: `std::filesystem` is native, build as is.
- **macOS 10.13 / 10.14**: no `std::filesystem` -- pass `-DPROJV_LEGACY_FS=ON` and
  `platform/fs_compat.h` switches every `fs::` to `boost::filesystem`: same sources, another
  implementation underneath.

> Status: this tree has been **compiled on Windows (MSVC 2019, C++17) and Linux (WSL g++ 11.4)**
> only. The macOS branch of the code (`APPLE` in `platform.cmake`, the `__APPLE__`
> `_NSGetExecutablePath` / libproc paths) is written but has not been compiled on a Mac yet.
> The steps below come from the code itself; if the first run gets stuck, see Troubleshooting.

---

## A. Modern macOS (10.15+)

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

---

## B. macOS 10.13 / 10.14 (no std::filesystem)

**1. Toolchain**: Xcode 10.1 Command Line Tools (Apple clang 10 -- enough for C++17 library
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

**4. Build / 5. Test / 6. Smoke**: same as steps 4-6 of A.

---

## Troubleshooting

| Symptom | Cause / fix |
|---|---|
| `find_package(Boost)` fails | pass `-DBoost_ROOT=$(brew --prefix boost)` or `$HOME/boost` |
| link error: `boost::system` undefined | Boost older than 1.69: change `COMPONENTS filesystem` to `COMPONENTS filesystem system` in `CMakeLists.txt`, or use 1.74+ |
| `find_package(CURL)` fails | `brew install curl`, then `-DCURL_ROOT=$(brew --prefix curl)`; never turn verification off |
| `std::filesystem` errors on 10.13/14 | `-DPROJV_LEGACY_FS=ON` was not passed |
| studio not built | no SDL2 -> `brew install sdl2`, or accept `-DPROJV_BUILD_STUDIO=OFF` |

## One-minute checklist

1. `xcode-select --install` done, `clang++ --version` answers
2. `cmake -S . -B build ...` ends with `-- Configuring done`
3. `cmake --build build --parallel` reaches `[100%]`
4. `ctest --test-dir build --output-on-failure` -> `100% tests passed, 0 tests failed out of 22`
5. `./build/example/01_ask` -> `You asked: Hello proJV`
6. (SDL2 present) `python3 tests/baseline/run.py --check` -> `all baselines identical`
