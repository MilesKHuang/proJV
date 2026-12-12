# 编译它：clone → 二进制 → 包

只需要 CMake 3.16+ 和一个编译器。所有依赖都在 `projv_harness/external/`（FTXUI、Dear ImGui、
Windows 下的 libcurl、SQLiteCpp、json、doctest）：没有包管理器、没有 submodule、clone 之后不需要网络。

## Windows（MSVC 2019+）

```bat
git clone https://github.com/MilesKHuang/proJV && cd proJV
call "C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat" x64
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
cmake --build build --config Release --parallel
ctest --test-dir build -C Release --output-on-failure
```

首次编译会从源码编 libcurl 和 FTXUI：15–25 分钟；之后是秒级。`clean_and_build.bat` 就是这四步加上
`cpack`，从空的 `build/` 开始。

## Linux（gcc 11 / Ubuntu 22.04 实测）

```bash
sudo apt-get install -y libcurl4-openssl-dev libsdl2-dev
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

`libsdl2-dev` 可选：没有它窗口被跳过（`PROJV_BUILD_STUDIO=OFF`），库、TUI 和全部测试照样编。
`clean_and_build.sh` 同上，再加 `cpack`。

## 你会得到什么

| 目标 | 是什么 |
|---|---|
| `proJV_lib` | 引擎，一个静态库 |
| `projv::sdk` | `proJV_lib` 的 ALIAS —— SDK 的库那一半，不是第二次构建 |
| `proJV_tui` | 终端界面，含 headless `run` 子命令 |
| `proJV_studio` | 窗口（无 SDL2 时跳过） |
| `projv_demos` | `example/` 里十一个范例，每个都能不带 key 跑 |

常用开关：`-DPROJV_BUILD_TESTS=OFF`、`-DPROJV_BUILD_EXAMPLES=OFF`、`-DPROJV_BUILD_STUDIO=OFF`、
`-DPROJV_BUILD_E2E=ON`（端到端测试台）。

## 打包 release

```bash
cpack --config build/CPackConfig.cmake -B dist      # proJV-<版本>-<平台>.zip / .tar.gz
```

包里是 `proJV_tui`、`proJV_studio`、`projv_files/{squads,theme,pytool}`、`README*.md`、`LICENSE`。
`prompts/`、`mcp.json`、`memory.md`、`sessions/`、`logs/` 在首次运行时生成 —— 打进去等于把别人的历史
一起发出去。解压的人看到什么见 [first-run](02_first_run.md)。

## 把引擎嵌进自己的程序

CMake 四行：

```cmake
add_subdirectory(projv)
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>
projv::Harness h({.apiKey = key, .workspace = "."});
std::puts(h.ask("Hello proJV").c_str());
```

include 路径已经在目标上（`include/` 是 `PUBLIC`），`example/` 里十一个能跑的程序从六行到二十行。
哪一份先看，`example/README.md` 有索引；各部分是什么见 [engine](05_engine.md)。

**还没做的，写明白**：`cmake --install` 装的是二进制，**不装头文件、也没有 `projv::sdk` 的 package
config**。现在的用法是 vendor 这个仓库 + `add_subdirectory`。要 `find_package(projv)` 的话，那件事没做。
