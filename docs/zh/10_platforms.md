# 10 · 平台 — 哪些平台能编，各自验证到哪一步

proJV 在四个平台上能编。两个平台长期用、长期调过；另外两个是「能编、基础测试能过」。
这张表是写下它那一刻的实情 —— 是记录，不是支持承诺。

| 平台 | 编出什么 | 现状 |
|---|---|---|
| **Windows** x64 | `proJV_tui`、`proJV_studio`、SDK、发布包 | **主力平台**：日常在用、在用中调试；CI 每次改动都跑构建和测试 |
| **Android** arm64-v8a、x86_64 | 只有 `proJV_lib` 静态库 —— 没有 TUI、没有窗口、没有 shell（`NoShell`） | **真机验证**过（Android demo 应用）；CI 编两个 ABI |
| **Linux** x64 | `proJV_tui`、`proJV_studio`（要 SDL2）、SDK；CI 和发布 job 用 ubuntu | **平台编译与基础测试通过**（WSL Ubuntu 22.04，g++ 11.4：`ctest` 22/22）—— 没有日常使用 |
| **macOS** 10.15+（10.13/10.14 走 Boost） | `proJV_tui`、`proJV_studio`（要 SDL2）、SDK | **在 Apple Silicon 的 Mac 上编过：`ctest` 22/22，studio 窗口能开** —— 没有日常使用；macOS 的开机自启暂不支持（见下） |

「基础测试」= `ctest --test-dir build -C Release`，22 项（5 个单测程序、16 个 SDK goal 程序、1 个 studio 测试）。

---

## Windows —— 主力平台

构建、测试、打包步骤见 [01_build.md](01_build.md)。CI 每次 push 都在 `windows-latest` 上构建并跑测试。

## Linux —— 能编，基础测试通过

```bash
sudo apt-get install -y libcurl4-openssl-dev libsdl2-dev   # curl + studio 要的 SDL2
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure                  # 22/22
```

验证过一次：WSL Ubuntu 22.04，g++ 11.4，cmake 3.22 —— 库、TUI 和 demos 都能编，
`ctest` 22/22，`build/example/01_ask` 打出 `You asked: Hello proJV`。CI 跑 `ubuntu-latest`。
没有日常使用，测试之外的地方遇到问题要有心理准备。

## Android —— 只有库，嵌进宿主 App

用 NDK 只编 `proJV_lib`：没有 TUI，没有窗口，没有测试 —— 界面和 JNI 胶水由宿主 App 自己带。
Android 上没有 shell 也没有进程后端（`CreateProcessRunner()` 返回 `nullptr`，
`BuiltinTools::NoShell` 把需要 shell 的工具挡在工具表外）。

```bash
./scripts/build_android.sh                  # arm64-v8a + x86_64 -> build-android/<abi>/projv/libproJV_lib.a
ABIS=arm64-v8a ./scripts/build_android.sh   # 只编一个 ABI
# Windows: scripts\build_android.bat
```

HTTPS 要有 TLS 后端：用 `PROJV_ANDROID_TLS=1 MBEDTLS_ROOT=...` 编，宿主自己把 CA 包通过
`CURLOPT_CAINFO` 传进去。细节和两个 mbedTLS 的坑见 [android/README.md](../../android/README.md)。
CI 编两个 ABI；发布 job 打包成 `proJV-<版本>-android.tar.gz`。

## macOS —— 构建步骤

两条路，看你的系统：

- **现代 macOS（10.15 及以后）**：`std::filesystem` 原生，直接编。
- **macOS 10.13 / 10.14**：没有 `std::filesystem` —— 打开 `PROJV_LEGACY_FS`，`platform/fs_compat.h`
  会改用 `boost::filesystem`，同一份源码、换一个实现。

> 状态：在 Apple Silicon 的 Mac 上编过、测过（10.15+ 这条路，含 SDL2 的 studio）：`ctest` 22/22，
> studio 窗口能开。下面的步骤就是当时跑的；换一台新机器如果卡住，看文末「排错」。已知缺口：
> macOS 上打开「开机自启」会被拒绝（`autostart is not supported on macOS yet`）—— Mac 的登录项
> 是 launchd 的 LaunchAgent，不是 Linux 的 `.desktop` 文件。

### A. 现代 macOS（10.15 及以后）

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

### B. macOS 10.13 / 10.14（没有 std::filesystem）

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

### 排错

| 现象 | 原因 / 处理 |
|---|---|
| `find_package(Boost)` 找不到 | 传 `-DBoost_ROOT=$(brew --prefix boost)`，或源码装的 `$HOME/boost` |
| 链接报 `boost::system` 未定义 | Boost 太老（< 1.69）：把 `CMakeLists.txt` 里的 `COMPONENTS filesystem` 改成 `COMPONENTS filesystem system`，或换 1.74+ |
| `find_package(CURL)` 找不到 | `brew install curl` 后加 `-DCURL_ROOT=$(brew --prefix curl)`；不要自己关校验 |
| `std::filesystem` 相关报错（10.13/14） | 忘了 `-DPROJV_LEGACY_FS=ON` |
| studio 不编 | 没 SDL2 → `brew install sdl2`，或直接接受（`-DPROJV_BUILD_STUDIO=OFF`） |

### 一分钟检查清单

1. `xcode-select --install` 完，`clang++ --version` 有输出
2. `cmake -S . -B build ...` 结尾 `-- Configuring done`
3. `cmake --build build --parallel` 到 `[100%]`
4. `ctest --test-dir build --output-on-failure` → `100% tests passed, 0 tests failed out of 22`
5. `./build/example/01_ask` → `You asked: Hello proJV`
6. （装了 SDL2）`python3 tests/baseline/run.py --check` → `all baselines identical`
