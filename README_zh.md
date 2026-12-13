<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="720" alt="proJV"/>
</p>

<p align="center">
  <b>让你的 C++ 应用长出 AI 能力。</b><br/>
  C++ 一直缺的那个 agent 运行时：一个头文件、一个静态库，不用装任何运行时。<br/>
  你可以直接当应用来用，也可以把跑它的那个引擎嵌进自己的程序。
</p>

<p align="center">
  <a href="README.md">English</a> | <b>简体中文</b> &nbsp;·&nbsp;
  <a href="#你能做到什么">你能做到什么</a> ·
  <a href="#怎么开始">怎么开始</a> ·
  <a href="#为什么只有-4-mb">为什么 4 MB</a> ·
  <a href="#文档">文档</a>
</p>

<p align="center">
  <img src="https://img.shields.io/github/actions/workflow/status/MilesKHuang/proJV/ci.yml?branch=main&amp;label=CI" alt="CI"/>
  <img src="https://img.shields.io/github/v/release/MilesKHuang/proJV" alt="Release"/>
  <img src="https://img.shields.io/github/license/MilesKHuang/proJV" alt="License"/>
  <img src="https://img.shields.io/badge/C%2B%2B-20-blue" alt="C++20"/>
  <img src="https://img.shields.io/badge/deps-curl%20%2B%20sqlite-lightgrey" alt="Deps"/>
  <img src="https://img.shields.io/badge/binary-~4%20MB-green" alt="Binary"/>
  <img src="https://img.shields.io/badge/runtime-none-brightgreen" alt="No runtime"/>
</p>

<p align="center">
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV 窗口：提问、看它流式回答、展开工具行"/></a>
  <br/>
  <sub><b>窗口</b> &nbsp;·&nbsp; 提问、看回答一个字一个字出来、展开一行工具调用</sub>
</p>

> **这一页没有一张是效果图。** 每一屏都是这个仓库里那个应用；每一行代码都来自 `example/` 里能编译、
> 能跑、不需要 API key 的程序。两者背后是同一个引擎。

---

## 你能做到什么

### 一把完成你的愿望

`/wish` 给 agent 一个目标，让它自己列清单、做实现决策，直到Todo完成，或是已经无法推进，两次没有tool_call的信息会自动停下。
<img src="assets/wish.gif" width="820" alt="wish：自己列 TODO，一条条做完"/>

### 一个指令，呼叫标准化多Agent队伍

/squad 功能满足以下多Agent需求：圆桌讨论、调研蜂群、专家投票、开发/测试对、整理归档。一个 squad 就是一个
`config.json` 加上每个角色一份 markdown 提示词，**只靠文件就能编排多Agent工作流**。

<img src="assets/squad.gif" width="820" alt="squad：Supervisor 带五个 worker 并行干活"/>

### 一个常驻的助手

把 `routine.json` 指到某个时间点、配一句提示词，daily 面板到点自己就跑，报告写进
`reports/daily/<日期>.md`，用的是它自己的按日数据库。

### 主题式颜色切换

可以简单设置主题颜色，并丝滑切换，自定义自己的工作环境

<img src="assets/theme.gif" width="820" alt="主题面板：选一套，颜色立刻换掉"/>

### 众多标准与特色功能，都是内置的

| 能力 | 说明 |
|---|---|
| **一行装进 PATH** | `proJV_tui --install` 只写一个四行转发器，不要管理员权限；之后任意 shell、任意目录敲 `projv` 就能起来 |
| **OSC 7501 状态上报** | working / blocked / done 报给宿主终端，Windows Terminal、Ghostty、cmux 能直接画在标签上；`PROJV_NO_OSC=1` 可关 |
| **前缀缓存** | 系统前缀逐字节稳定，重复的回合命中服务商缓存，长期跑通常 95% 以上 |
| **五个 squad 开箱可用** | 圆桌、调研蜂群、专家投票、开发/测试对、整理归档 —— 全靠 `config.json` 加每个角色一份 md 编排 |
| **wish 模式** | 给目标不给问题：自己列 TODO、自己拿主意，一直做到清单为空 |
| **十套主题** | 含品牌配色 proJV，`F6` 里选一套立刻生效，每个颜色都能在面板里改 |
| **会话与撤销** | 一会话一个库，`F4` 重开带完整历史，`/undo` 把工作区文件退回去 |
| **图片输入** | `@路径` 或直接拖进来，视觉模型当场读 |
| **python 工具与 MCP** | `pytool/<名字>/` 就是一个工具；`mcp.json` 里的一条就是一个服务器 |
| **SDK** | release 包里带 `sdk/`：一个头、一个静态库、CMake 配置，`find_package(projv)` 直接能用 |

---

## 怎么开始

### 当应用来用

1. 去 [Releases](https://github.com/MilesKHuang/proJV/releases) 下对应平台的压缩包，解压 —— 可执行
   文件和 `projv_files/` 要放在一起，这一对就是"安装"。
2. 终端里跑 `proJV_tui`，或者双击 `proJV_studio`。
3. 把 DeepSeek 的 API key 贴进弹出来的那个对话框。**这是唯一一步设置**：squad、主题、python 工具、
   定时任务都已经在包里。

`/` 是命令菜单，`F2` 是设置，`F4` 打开以前的会话。第一次运行会生成哪些文件、最常见的三种失败：
[docs/zh/02_first_run.md](docs/zh/02_first_run.md)。

### 当 SDK 来用

release 包里已经带着库那一半 —— `sdk/include/projv/sdk.h`、静态库、CMake 的 package config；
或者你也可以把这个仓库 vendor 进来，`add_subdirectory(projv)`。然后七行：

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("列出这里的文件，并总结这个项目。").c_str());
}
```

这已经是一整个回合：发请求、流式收、工具调用、重试、落库。它**不**替你决定的是"应用该决定的事"——
审批弹不弹、界面长啥样、显示哪些会话、多给哪些工具。

```cmake
find_package(projv REQUIRED)             # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

往下看就按这个顺序：`example/01_ask.cpp`（就是上面这段）→ `example/03_tool.cpp`（自己的工具）→
`example/04_approve.cpp`（三种审批答案）→ `example/10_squad.cpp`（多 agent）→
`example/11_daily.cpp`（定时器）。一共十一个程序，六到二十二行，每个只回答一个问题，都不需要 key。
再往后看 [docs/zh/05_engine.md](docs/zh/05_engine.md) 拿全局地图，
[docs/zh/advanced/](docs/zh/advanced/architecture.md) 看内部机制怎么转。

链接时要的依赖：curl（Windows 上用仓库里自带的，Linux 用系统的），SQLite 已经编进库里了。窗口那一半
（Dear ImGui、SDL2）**不在**库里 —— 宿主自己画界面。

## 为什么只有 4 MB

| 怎么做的 | 换来了什么 |
|---|---|
| **一个引擎，四种形态** | 终端、窗口、`run`、你的程序，都是同一个 `Engine` 的宿主。宿主只管画，不重新实现一个回合 |
| **前缀缓存是设计出来的** | 系统前缀逐字节稳定，连消息条数都不变，所以重复的回合能命中服务商的缓存，不会为同一批 token 再付一次钱 |
| **扩展就是文件** | 提示词、skill、squad、主题、python 工具、MCP 服务器 —— 没有注册表、没有包管理器、不从磁盘加载代码 |

没有 Electron、没有 Node、没有 Python 运行时、不用先起服务：一个 C++20 二进制，链 curl 和 SQLite。
架构长啥样、每个拆分换来了什么：[docs/zh/advanced/architecture.md](docs/zh/advanced/architecture.md)。

*`assets/p-size.gif` 待录（可选）：release 页面旁边 `ls -lh` 一下两个二进制。*

## 文档

| | |
|---|---|
| [01 编译](docs/zh/01_build.md) | clone → 二进制 → 打包；当应用用还是当 SDK 用 |
| [02 首次运行](docs/zh/02_first_run.md) | 解压 → 贴 key → 开始用，以及第一次运行会生成什么 |
| [03 定制](docs/zh/03_customize.md) | 提示词、skill、squad、主题、MCP、python 工具 |
| [04 前端](docs/zh/04_front_end.md) | 想改 TUI 或窗口，该动哪里 |
| [05 引擎](docs/zh/05_engine.md) | 回合、会话、工具、SDK 的那些接口 |
| [advanced/](docs/zh/advanced/architecture.md) | 上下文预算、自定义工具、回合循环、审批、squad、架构 |
| [06 参考](docs/zh/06_reference.md) | 命令、快捷键、配置项、工具清单 |

proJV 的每一行代码 —— 引擎、终端界面、窗口、这个 SDK —— 都是 proJV 自己写的：四百多次提交，
一个 agent，没人替它敲键盘。

## 参与

[CONTRIBUTING_zh.md](CONTRIBUTING_zh.md) · 测试：`ctest --test-dir build -C Release` ·
评审意见背后的规矩：[docs/zh/07_decisions.md](docs/zh/07_decisions.md)。


## 捐赠
对你有帮助的话可以打赏我
<img src="assets/wechat_donate.jpg" width="260" alt="微信打赏"/>

## 许可

[MIT](LICENSE)

