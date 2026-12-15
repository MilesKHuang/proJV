# 01 · 编译

**最省事的办法：直接跑 `scripts/clean_and_build.bat`（Windows）或 `./scripts/clean_and_build.sh`（Linux）。**
它会先看环境、再配置、编译、跑那 21 个测试目标，最后打一个 release 包。这一页剩下的内容，都是
"某一步告诉你不行"的时候该干什么。

## 1. 环境：需要什么，怎么确认

两个脚本遇到第一个缺失的东西就会停下，并且说清缺的是哪个。想自己核一遍，用下面这些命令，右边是修法。

| 检查 | Windows | Linux | 不行怎么办 |
|---|---|---|---|
| CMake 3.16+ | `cmake --version` | `cmake --version` | 装一个，或 `winget install Kitware.CMake` |
| C++20 编译器 | `cl`（得在 VS 的提示符里） | `g++ --version`（11 以上） | 装 VS 2019+ 的 Build Tools / `apt install build-essential` |
| VS 环境 | 已经执行过 `vcvarsall.bat x64` | — | `clean_and_build.bat` 会自己调；普通命令提示符里直接敲 `cmake` 是没编译器的 |
| python 3（只测试要） | `py -3 --version` | `python3 --version` | 可选：没有它只会跳过端到端测试台和文档地图，测试集照跑 |
| SDL2（只窗口要） | ImGui + Win32，不用装 | `pkg-config --exists sdl2` | `apt install libsdl2-dev`；不装就是不出窗口（`-DPROJV_BUILD_STUDIO=OFF`） |
| libcurl（只 Linux 要） | 从 `projv_harness/external/` 现编 | `curl-config --version` | `apt install libcurl4-openssl-dev` |

除此之外什么都不用下：FTXUI、Dear ImGui、SQLiteCpp、json、doctest，还有 Windows 版 libcurl，全在
`projv_harness/external/` 里。没有 submodule，也没有包管理器那一步 —— **clone 下来 + 上面这张表 = 完整
的编译环境**。

**真正会碰到的三种情况，自己这样修：**

- *"cmake: command not found"* —— CMake 不在 `PATH` 里。重装并勾"给所有用户"，或者用全路径；别往仓库里
  拷一个 `cmake.exe`。
- *"No CMAKE_CXX_COMPILER could be found"* —— VS 环境没加载。跑 `clean_and_build.bat`，或者先在这个
  shell 里 `call vcvarsall.bat x64`。
- *"Could not find SDL2"* —— 这台机器编不了窗口。装上它，或者加 `-DPROJV_BUILD_STUDIO=OFF`，别的都照常。

## 2. 编译

Windows，普通命令提示符就行（脚本自己会加载 VS 环境）：

```bat
git clone https://github.com/MilesKHuang/proJV && cd proJV
scripts\clean_and_build.bat
```

Linux：

```bash
git clone https://github.com/MilesKHuang/proJV && cd proJV
./scripts/clean_and_build.sh
```

两个脚本最后都会跑 `ctest` 和 `cpack`。Windows 第一次编译要把 libcurl 和 FTXUI 从源码编出来
（15–25 分钟），之后都是秒级。想自己一步步来：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release     # Windows: -G "Visual Studio 16 2019" -A x64
cmake --build build --parallel                     # Windows: --config Release
ctest --test-dir build -C Release --output-on-failure
cpack --config build/CPackConfig.cmake -B dist
```

## 3. release 包里有什么 —— 以及没有什么

`cpack` 出来的 `proJV-<版本>-<平台>.zip|tar.gz`，里面**正好**是这些：

```
proJV_tui            proJV_studio            projv_files/{squads,theme,pytool}
README.md  README_zh.md  LICENSE
```

首次运行时才生成、故意不放进包的：`config.toml`（里面是你的 key）、`prompts/`（你可能手改过）、
`mcp.json`、`memory.md`、`sessions/`、`logs/`。

**头文件和静态库也在包里**，放在 `sdk/`：

```
sdk/include/projv/sdk.h                   整个公开接口，一个头文件
sdk/lib/libprojv_lib.a | proJV_lib.lib    引擎，静态库
sdk/lib/cmake/projv/projv-config.cmake    包配置
sdk/README.md                             各平台要额外链什么
```

所以下载包的人不用 clone 就能把引擎嵌进自己的程序：

```cmake
find_package(projv REQUIRED)      # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>
projv::Harness h({.apiKey = key, .workspace = "."});
```

链接时要的东西跟应用一样 —— curl（Windows 用包里自带的静态库，Linux 用系统的）和 `sdk/README.md` 里
列的那几个系统库；SQLite 已经编进库里了。窗口那一半（Dear ImGui、SDL2）**不在**库里：宿主自己画界面。

不承诺的是 ABI 稳定。头文件是源码兼容的；库默认按 C++17 编（C++20 也能编），用 MSVC 2019+ 或
gcc 11 —— 拿跟你的程序一样的工具链重编一遍它。里面是什么，见 [05 引擎](05_engine.md)。

## 4. 值得知道的几个开关

| 开关 | 作用 |
|---|---|
| `-DPROJV_BUILD_TESTS=OFF` | 不编测试目标（配置快一点，二进制不变） |
| `-DPROJV_BUILD_EXAMPLES=OFF` | 不编 `projv_demos` |
| `-DPROJV_BUILD_STUDIO=OFF` | 不编窗口；库、TUI、测试都不受影响 |
| `-DPROJV_BUILD_E2E=ON` | 端到端测试台（`tests/e2e/run_e2e.ps1`，用假 API 驱动真 TUI） |
| `-DPROJV_CXX_STANDARD=17` | 用哪版 C++ 编：默认 17，20 也接受 |
| `-DPROJV_LEGACY_FS=ON` | 用 `boost::filesystem` 顶替 `std::filesystem`（macOS 10.13/10.14；需要 Boost.Filesystem） |

## 5. 编出来都是什么

| 目标 | 是什么 |
|---|---|
| `proJV_lib` | 引擎，一个静态库 |
| `projv::sdk` | `proJV_lib` 的别名 —— SDK 的库那一半，不是第二次构建 |
| `proJV_tui` | 终端界面，含 headless 的 `run` 子命令 |
| `proJV_studio` | 窗口（没有 SDL2 时跳过） |
| `projv_demos` | `example/` 里那十一个程序，每个都能不带 key 跑 |

## 6. 其它架构

代码里没有 x86 假设（没有汇编、intrinsics、字节序把戏）：ARM64 能编。但不出 ARM64 的包，也不加 CI
矩阵 —— 谁要谁自己编：

```bash
# Apple Silicon
cmake -S . -B build -DCMAKE_OSX_ARCHITECTURES=arm64
# Windows ARM64
cmake -S . -B build -A ARM64
# Linux ARM64
cmake -S . -B build -DCMAKE_CXX_COMPILER=aarch64-linux-gnu-g++
```

CPack 的包名仍以 `-x64` 结尾（`CMakeLists.txt`），这是故意的：你自己编的 ARM64 不是一次发布。

**Android** 是一个单独的嵌入目标：NDK 工具链文件 + `-DANDROID_ABI=arm64-v8a`（或 `x86_64`），并由宿主
提供带 TLS 的 libcurl（参考 Android demo 的 `native/CMakeLists.txt`：mbedTLS + curl + `projv::sdk` +
JNI 桥）。
