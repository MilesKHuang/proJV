<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="900" alt="proJV"/>
</p>

<p align="center">
  <b>十行代码让你的C++变为Agent原生应用。</b><br/>
  一个头文件、一个静态库，不用装任何运行时。<br/>
  一个引擎驱动两个前端范例，TUI/GUI Windows/Linux开箱即用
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
  <b>核心现已支持 Android</b> —— 用这个引擎做的手机 App 在
  <a href="https://github.com/MilesKHuang/android-projv">android-projv</a>。
</p>

<p align="center">
  <img src="assets/hero.gif" width="900" alt="proJV 窗口：一个提问，工具行依次执行，回答逐字出现"/>
  <br/>
  <sub><b>窗口</b> &nbsp;·&nbsp; 提问 → 它自己读文件、跑命令 → 回答一个字一个字出来</sub>
</p>

> **这一页没有一张是效果图。** 每一屏都是这个仓库里那个应用；每一行代码都来自 `example/` 里能编译、
> 能跑、不需要 API key 的程序。两者背后是同一个引擎。

### 为什么是 C++，为什么只有 DeepSeek，为什么全是文件

- **C++** —— 没有运行时；相信未来 Agent 会进入各种设备，而 C++ 是很多设备的通用底层语言
- **只有 DeepSeek** —— 目前仅支持DeepSeek，因为在众多模型中DS性价比最高，**可能**未来会扩展多家provider
- **用文件代替重编** —— C++ 重编译部署是最大的成本，所以提示词、skill、squad、主题、工具、定时任务都是运行时
  读的文件。复杂功能，改一个文件就打开。

---

## 你能做到什么

### 一把完成你的愿望

`/wish` 给 agent 一个目标，让它自己列清单、做实现决策，直到Todo完成，或是已经无法推进，两次没有tool_call的信息会自动停下。
<p align="center">
  <img src="assets/wish.gif" width="900" alt="在输入框里写下愿望"/>
  <br/>
  <sub>写下愿望 —— 不用拆步骤，它自己拆</sub>
</p>

<p align="center">
  <img src="assets/pet.gif" width="232" alt="做完的东西真的跑起来了：桌面上一只猫，右键能摸它、喂它"/>
  <br/>
  <sub>……然后它真的在桌面上跑起来了：摸一下会打呼，右键还能喂它、让它睡觉</sub>
</p>

### 一个指令，呼叫标准化多Agent队伍

/squad 功能满足以下多Agent需求：圆桌讨论、调研蜂群、专家投票、开发/测试对、整理归档。一个 squad 就是一个
`config.json` 加上每个角色一份 markdown 提示词，**只靠文件就能编排多Agent工作流**。

<p align="center">
  <img src="assets/squad.gif" width="900" alt="输入 /squad 命令后，Supervisor 和五个 worker 一起出现"/>
  <br/>
  <sub>一条命令 → Supervisor 带五个 worker 自己分工</sub>
</p>

### 一个常驻的助手

把 `routine.json` 指到某个时间点、配一句提示词，daily 面板到点自己就跑，报告写进
`reports/daily/<日期>.md`，用的是它自己的按日数据库。

```json
{
  "pane": {
    "title": "Daily"
  },
  "retention": {
    "dbDays": 7
  },
  "tasks": [
    {
      "id": "morning-brief",
      "period": "daily",
      "at": "09:00",
      "prompt": "读一遍昨晚的编译和测试记录，写今天要做的事。",
      "instructions": "300 字以内，先说坏消息。",
      "output": "reports/daily/{date}.md",
      "cleanup": "llm",
      "covers": "current"
    }
  ]
}
```

`period` 可以是 `daily`、`weekly`、`monthly`、`yearly`（后三种还要给 `weekday`、`day`、`month`）。
`output` 里的 `{date}`、`{month}`、`{year}`、`{week}` 会被展开；`cleanup: llm` 表示把旧报告交给模型
决定删哪些，`keep` 表示一份都不删；`covers: current` 在 09:00 跑的是当天的账，`previous` 是上一次的。

### 主题式颜色切换

可以简单设置主题颜色，并丝滑切换，自定义自己的工作环境

<p align="center">
  <img src="assets/theme.gif" width="900" alt="主题面板：选一套，颜色立刻换掉"/>
  <br/>
  <sub>十套主题，选一套立刻生效，每个颜色还能自己改</sub>
</p>

### 众多标准与特色功能，都是内置的

| 一个 agent 该有的 | 这里怎么做的 |
|---|---|
| 对话 + 流式输出 | 逐字流入，工具行同时展开，不是等一坨再刷 |
| 读写文件、搜索、改代码 | `read_file` `write_file` `edit_file` `md_file` `format_file` `file_search` `grep_files` |
| 跑命令 | `exec_shell`（前台/后台都行），长输出保留尾部，超时可查 |
| 一轮里多次调工具 | 一直往返到模型不再调工具，有迭代上限 |
| 随时能停 | Esc 停当前回合，会话本身不坏；Ctrl+D 有回合在跑会先问 |
| 会话保存与恢复 | 一个会话一个数据库，`F4` 重开连历史一起回来 |
| 撤销文件改动 | `/undo` 按快照把工作区还原到上一回合之前 |
| 危险操作先问 | 弹窗显示**命令原文**；"总是允许"只记这一条 |
| 上下文过长 | 90% 提示它做小结，95% 自动压缩，长跑不断线 |
| 图片输入 | `@路径` 或拖进来，视觉模型当场读 |
| 接你自己的工具 | MCP（`mcp.json` 一条一个服务器）+ `pytool/<名字>/`（python 文件夹就是一个工具） |
| 三种用法 | 终端 / 窗口 / `run -p ... --jsonl`（给脚本和 CI） |
| 装起来就能跑 | 一个二进制，curl 和 SQLite 都在里面，Windows 和 Linux 都是解压即用 |

---

## 基准测试

Terminal-Bench 2.1，89 题，`deepseek-flash`。

| 臂 | 通过 | 已判分 | pass@1 |
|---|---:|---:|---:|
| plain | 59 | 86 | 68.6% |
| wish | 58 | 81 | 71.6% |

没有跑完：测试条件苛刻（中国境内，WSL + VPN + Docker，断连、系统镜像错误、超时、
VPN 掉线较多）。89 题里 8 题没有分数，plain 有 1 例判定无效。希望有人帮忙补上全量
测试。详情见 [简体中文](docs/zh/09_benchmark.md) · [English](docs/en/09_benchmark.md)。

## 平台支持

| 平台 | 现状 |
|---|---|
| **Windows x64** | 主力平台 —— TUI、窗口、SDK 和发布包；日常使用、在使用中调试 |
| **Android**（arm64-v8a、x86_64） | 只有库（没有 TUI、没有 shell）；真机验证 |
| **Linux x64** | 能编，基础测试通过（`ctest` 22/22）；没有日常使用 |
| **macOS** | 在 Apple Silicon 的 Mac 上编过、测过（`ctest` 22/22，studio 窗口能开）；没有日常使用 |

各平台验证到哪一步、macOS / Android 怎么编：
[docs/zh/10_platforms.md](docs/zh/10_platforms.md)。

特别感谢于鹏飞（PengFei Yu）：macOS 能顺利编译、跑通 22 项测试并打开 studio 窗口，靠的是他在
Apple Silicon Mac 上的帮助。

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
| [09 基准测试](docs/zh/09_benchmark.md) | Terminal-Bench 2.1 结果、没判分的题、怎么算的 |
| [10 平台](docs/zh/10_platforms.md) | Windows / Android / Linux / macOS 能编什么、各自验证到哪一步 |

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

