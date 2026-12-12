# 01 · 编译

**短版本：跑 `scripts/clean_and_build.bat`（Windows）或 `./scripts/clean_and_build.sh`（Linux）。** 它会检查环境、
配置、编译、跑 21 个测试目标并打包一个 release。本页其余部分是其中某一步说"不行"时该做什么。

## 1. 环境：需要什么，怎么确认

两个脚本在遇到第一个缺失件时停下并说出它。手工核对用下面这些命令，右列是修法。

| 检查 | Windows | Linux | 失败怎么办 |
|---|---|---|---|
| CMake 3.16+ | `cmake --version` | `cmake --version` | 装 CMake，或 `winget install Kitware.CMake` |
| C++20 编译器 | `cl`（要在 VS 提示符里） | `g++ --version`（11+） | 装 VS 2019+ Build Tools / `apt install build-essential` |
| VS 环境 | 已执行 `vcvarsall.bat x64` | — | `scripts/clean_and_build.bat` 会替你调用；普通命令提示符里直接 `cmake` 是没有编译器的 |
| python 3（仅测试） | `py -3 --version` | `python3 --version` | 可选：没有它只会跳过端到端测试台和文档地图，测试集照跑 |
| SDL2（仅窗口） | ImGui + Win32，无需安装 | `pkg-config --exists sdl2` | `apt install libsdl2-dev`；不装就跳过窗口（`-DPROJV_BUILD_STUDIO=OFF`） |
| libcurl（仅 Linux） | 从 `projv_harness/external/` 编译 | `curl-config --version` | `apt install libcurl4-openssl-dev` |

其余什么都不下载：FTXUI、Dear ImGui、SQLiteCpp、json、doctest 以及 Windows 版 libcurl 全在
`projv_harness/external/`。没有 submodule、没有包管理器步骤，**clone + 上表 = 完整的编译环境**。

**自己修正的三条（真会遇到的）**：

- *"cmake: command not found"* → CMake 不在 `PATH`。重装并勾"为所有用户"，或用全路径；不要往仓库里
  拷一个 `cmake.exe`。
- *"No CMAKE_CXX_COMPILER could be found"* → 没加载 VS 环境。跑 `scripts/clean_and_build.bat`，或先在本
  shell 里 `call vcvarsall.bat x64`。
- *"Could not find SDL2"* → 这台机器编不了窗口。装上它，或加 `-DPROJV_BUILD_STUDIO=OFF`，其余照常。

## 2. 编译

Windows，普通命令提示符即可（脚本自己加载 VS 环境）：

```bat
git clone https://github.com/MilesKHuang/proJV && cd proJV
scripts/clean_and_build.bat
```

Linux：

```bash
git clone https://github.com/MilesKHuang/proJV && cd proJV
./scripts/clean_and_build.sh
```

两者最后都会跑 `ctest` 和 `cpack`。Windows 首次编译会从源码编 libcurl 和 FTXUI（15–25 分钟），之后
是秒级。想自己一步步来：

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release     # Windows: -G "Visual Studio 16 2019" -A x64
cmake --build build --parallel                     # Windows: --config Release
ctest --test-dir build -C Release --output-on-failure
cpack --config build/CPackConfig.cmake -B dist
```

## 3. release 里有什么 —— 以及没有什么

`cpack` 产出 `proJV-<版本>-<平台>.zip|tar.gz`，内容**恰好**是：

```
proJV_tui            proJV_studio            projv_files/{squads,theme,pytool}
README.md  README_zh.md  LICENSE
```

首次运行时生成、故意不打进包：`config.toml`（你的 key）、`prompts/`（你可能改过）、`mcp.json`、
`memory.md`、`sessions/`、`logs/`。

**release 里也带库那一半**，放在 `sdk/`：

```
sdk/include/projv/sdk.h                    整个公开界面，一个头文件
sdk/lib/libprojv_lib.a | proJV_lib.lib     引擎，静态库
sdk/lib/cmake/projv/projv-config.cmake     package config
sdk/README.md                              各平台的链接行
```

所以下载压缩包的人不用 clone 就能嵌入引擎：

```cmake
find_package(projv REQUIRED)      # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>
projv::Harness h({.apiKey = key, .workspace = "."});
```

链接期需要和应用一样的东西 —— curl（Windows 用 vendored 的静态库，Linux 用系统的）以及
`sdk/README.md` 里列的系统库；SQLite 已经编进库里。窗口那一半（Dear ImGui、SDL2、OpenGL）**不在**
库里：宿主自己画界面。

不承诺的：ABI 稳定。头文件源码兼容，库是 C++20、用 MSVC 2019+ 或 gcc 11 编的 —— 用和你的程序相同的
工具链重新编译它。里面是什么见 [05_engine](05_engine.md)。

## 4. 值得知道的编译开关

| 开关 | 作用 |
|---|---|
| `-DPROJV_BUILD_TESTS=OFF` | 不编测试目标（配置更快，二进制不变） |
| `-DPROJV_BUILD_EXAMPLES=OFF` | 不编 `projv_demos` |
| `-DPROJV_BUILD_STUDIO=OFF` | 不编窗口；库、TUI 和测试不受影响 |
| `-DPROJV_BUILD_E2E=ON` | 端到端测试台（`tests/e2e/run_e2e.ps1`，用假 API 驱动真 TUI） |

## 5. 你会得到什么

| 目标 | 是什么 |
|---|---|
| `proJV_lib` | 引擎，一个静态库 |
| `projv::sdk` | `proJV_lib` 的别名 —— SDK 的库那一半，不是第二次构建 |
| `proJV_tui` | 终端界面，含 headless `run` 子命令 |
| `proJV_studio` | 窗口（没有 SDL2 时跳过） |
| `projv_demos` | `example/` 里十一个程序，每个都能不带 key 跑 |
