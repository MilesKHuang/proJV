# 10 · 在 macOS 上构建（step by step）

两条路，看你的系统：

- **现代 macOS（10.15 及以后）**：`std::filesystem` 原生，直接编。
- **macOS 10.13 / 10.14**：没有 `std::filesystem` —— 打开 `PROJV_LEGACY_FS`，`platform/fs_compat.h`
  会改用 `boost::filesystem`，同一份源码、换一个实现。

> 状态：这两条路在本仓库里**只编过 Windows（MSVC 2019, C++17）和 Linux（WSL g++ 11.4）**，
> macOS 分支的代码（`platform.cmake` 的 `APPLE` 段、`__APPLE__` 的 `_NSGetExecutablePath` /
> libproc）写了但还没在 Mac 上编过。下面的步骤来自代码本身，第一次跑如果卡住，看文末「排错」。

---

## A. 现代 macOS（10.15 及以后）

**1. 工具链**（装过就跳过这一行）

```bash
xcode-select --install            # Command Line Tools：clang++ / make
brew install cmake pkg-config     # 只有窗口（studio）需要：brew install sdl2
```

**2. 源码**

```bash
git clone <仓库地址> proJV && cd proJV
git checkout feat/platform-android
```

**3. 配置**

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
```

- 默认就是 C++17（`-DPROJV_CXX_STANDARD=17`，可改 20）。
- curl 用 `find_package(CURL)`：会找到 macOS SDK 里的系统 libcurl（走 SecureTransport，
  **不需要 openssl**）；brew 的 curl 也可以。
- 没装 SDL2 时 studio 会自动跳过；想明确跳过：加 `-DPROJV_BUILD_STUDIO=OFF`。

**4. 编译**

```bash
cmake --build build --parallel      # 或 --parallel $(sysctl -n hw.ncpu)
```

**5. 测试**（应 22/22）

```bash
ctest --test-dir build --output-on-failure
```

**6. 冒烟**

```bash
./build/example/01_ask              # 无 key：You asked: Hello proJV
```

**7. 基线**（可选；需要 studio 编出来了，也就是装了 SDL2）

```bash
python3 tests/baseline/run.py --check        # 应 all baselines identical
```

---

## B. macOS 10.13 / 10.14（没有 std::filesystem）

**1. 工具链**：Xcode 10.1 的 Command Line Tools（Apple clang 10 —— 足够 C++17 的库部件，
但没有 `std::filesystem`，所以才要 Boost）。

**2. Boost.Filesystem**（1.69 起 filesystem 不再依赖 system 库；建议 1.74+）

```bash
# 有可用的 Homebrew：
brew install boost
# 老系统 brew 已不支持时，从源码装到 $HOME/boost：
#   下载并解压 boost_1_74_0.tar.bz2，然后
cd boost_1_74_0
./bootstrap.sh --prefix=$HOME/boost
./b2 --with-filesystem --with-system link=static --prefix=$HOME/boost install -j4
```

**3. 配置**

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release \
  -DPROJV_LEGACY_FS=ON \
  -DBoost_ROOT=$HOME/boost \
  -DCMAKE_OSX_DEPLOYMENT_TARGET=10.13 \
  -DPROJV_BUILD_STUDIO=OFF
```

- `-DPROJV_LEGACY_FS=ON` 做的事：定义 `PROJV_LEGACY_FS`，`find_package(Boost COMPONENTS filesystem)`，
  链接 `Boost::filesystem`；于是每个 `fs::` 都落到 `boost::filesystem`。
- 装了 brew 的 boost 时 `-DBoost_ROOT=` 可以省（`brew --prefix boost` 也行）。
- `CMAKE_OSX_DEPLOYMENT_TARGET=10.13` 把最低系统钉到 10.13。

**4. 编译 / 5. 测试 / 6. 冒烟**：同上面 A 的 4–6 步。

---

## 排错

| 现象 | 原因 / 处理 |
|---|---|
| `find_package(Boost)` 找不到 | 传 `-DBoost_ROOT=$(brew --prefix boost)`，或源码装的 `$HOME/boost` |
| 链接报 `boost::system` 未定义 | Boost 太老（< 1.69）：把 `CMakeLists.txt` 里的 `COMPONENTS filesystem` 改成 `COMPONENTS filesystem system`，或换 1.74+ |
| `find_package(CURL)` 找不到 | `brew install curl` 后加 `-DCURL_ROOT=$(brew --prefix curl)`；不要自己关校验 |
| `std::filesystem` 相关报错（10.13/14） | 忘了 `-DPROJV_LEGACY_FS=ON` |
| studio 不编 | 没 SDL2 → `brew install sdl2`，或直接接受（`-DPROJV_BUILD_STUDIO=OFF`） |

## 一分钟检查清单

1. `xcode-select --install` 完，`clang++ --version` 有输出
2. `cmake -S . -B build ...` 结尾 `-- Configuring done`
3. `cmake --build build --parallel` 到 `[100%]`
4. `ctest --test-dir build --output-on-failure` → `100% tests passed, 0 tests failed out of 22`
5. `./build/example/01_ask` → `You asked: Hello proJV`
6. （装了 SDL2）`python3 tests/baseline/run.py --check` → `all baselines identical`
