<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="780" alt="proJV: a native C++ AI agent core"/>
</p>

<p align="center">
  <a href="README.md">English</a> | <b>简体中文</b>
</p>

<p align="center">
  原生 C++ 的 AI agent 内核 —— 一个引擎、三个前端，基于 DeepSeek。<br/>
  <code>proJV = Project Just Vibing</code>
</p>

<p align="center">
  <img src="https://img.shields.io/github/actions/workflow/status/MilesKHuang/proJV/ci.yml?branch=main&amp;label=CI" alt="CI"/>
  <img src="https://img.shields.io/github/v/release/MilesKHuang/proJV" alt="Release"/>
  <img src="https://img.shields.io/github/license/MilesKHuang/proJV" alt="License"/>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-lightgrey" alt="Platform"/>
  <img src="https://img.shields.io/badge/C%2B%2B-20-blue" alt="C++20"/>
  <img src="https://img.shields.io/badge/binary-~4%20MB-green" alt="Binary"/>
</p>

<p align="center">
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV 窗口：一个提问、流式回答、右侧 dock"/></a>
  <br/>
  <sub>窗口前端 &nbsp;·&nbsp; 一个引擎、三个前端 &nbsp;·&nbsp; 点击看原图</sub>
</p>

<p align="center">
  <b>proJV 的每一行代码都是 proJV 写的。</b>
</p>

---

## 1. 安装

**下载即用** —— [Releases](https://github.com/MilesKHuang/proJV/releases) 下载、解压，
`proJV_tui` / `proJV_studio` 与 `projv_files/` 放在一起。这一对就是安装；

**或者自己编译**（CMake 3.16+，MSVC 2019+ 或 gcc 11+，依赖全部随仓库）：

```bat
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
cmake --build build --config Release --parallel
```

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel
```

`clean_and_build.bat` / `clean_and_build.sh` 一次做完配置 → 编译 → 测试 → `cpack`。
两个平台的细节与包内容见 [docs/zh/01_build.md](docs/zh/01_build.md)。

## 2. 快速开始

1. 启动：终端里 `proJV_tui`，或双击 `proJV_studio`。
2. 把 DeepSeek API key 贴进迎接你的那个对话框 —— 这是唯一的设置步骤，存进 `projv_files/config.toml`。
3. 问点什么。

之后：`/` 是命令菜单，`F2` 是设置，`/wish <目标>` 自己拿主意一直干到清单为空，
`/<squad> <主题>` 跑一个多角色流程。包里有什么、首次运行生成什么见
[docs/zh/02_first_run.md](docs/zh/02_first_run.md)。

## 3. 特性

- **一个引擎、三个前端。** 终端（`proJV_tui`）、窗口（`proJV_studio`）和 headless `run` 共用一份
  引擎，引擎的测试不需要任何一个前端就能编译。
- **引擎同时是库。** `projv::sdk` 可以嵌进别的程序：`ask`、`submitAsync`、事件、审批、会话、工具、
  定时器 —— `example/` 里有十一个能跑的范例。
- **文件驱动的多 agent 流程。** 五个现成 squad（圆桌、调研蜂群、专家投票、开发/测试对、整理），
  加上你自己写的 schema。
- **所有可扩展的都是文件。** 提示词、skill、squad、主题、python 工具、MCP 服务器 —— 改
  `projv_files/` 下的文件，没有插件、不用重编、不从磁盘加载代码。
- **完整前缀缓存，命中率通常 95% 以上。** 固定的系统提示词加克制的上下文管理，让被缓存的前缀
  一轮轮保持稳定。
- **一个二进制，没有运行时。** 约 4 MB，不用装包、不起服务；key 是唯一的配置。

## 4. 三种用法

**终端** —— 鼠标键盘都好用的 TUI：流式输出、带 diff 的工具行、squad dock、TODO、主题。

```bash
proJV_tui
```

**窗口** —— 同一份会话放在 Dear ImGui 里：可折叠行、可拖动分栏、右侧 dock。

```bash
proJV_studio
proJV_studio --demo-chat --screenshot shot.png     # 不用模型、不用 key：固定对话
```

**Headless** —— 一句提问进去，JSONL 事件流出来；给脚本和 CI 用。

```bash
proJV_tui run -p "review the diff in src/" --jsonl --max-turns 4
```

**当库用** —— 四行，然后在上面搭：

```cpp
#include <projv/sdk.h>
projv::Harness h({.apiKey = key, .workspace = "."});
h.onApproval = [](const projv::ApprovalRequest& r) { return true; };
std::puts(h.ask("Hello proJV").c_str());
```

## 文档

六页编号文档，一事一页：

| | |
|---|---|
| [01 编译](docs/zh/01_build.md) | clone → 二进制 → 打包；应用或 SDK |
| [02 首次运行](docs/zh/02_first_run.md) | 解压 → key → 开始用 |
| [03 定制](docs/zh/03_customize.md) | 提示词、skill、squad、主题、MCP、python 工具 |
| [04 前端](docs/zh/04_front_end.md) | 改 TUI 或窗口该动哪里 |
| [05 引擎](docs/zh/05_engine.md) | 回合、会话、工具、SDK 界面 |
| [06 参考](docs/zh/06_reference.md) | 命令、快捷键、配置项、工具 |

参与开发：[CONTRIBUTING_zh.md](CONTRIBUTING_zh.md) · 改动必须守的规矩：
[docs/zh/07_decisions.md](docs/zh/07_decisions.md) · 安全边界：没有 OS 沙箱 —— `exec_shell`、
squad 和 MCP 服务器以你的身份运行，你有的沙箱是工作区边界（[参考](docs/zh/06_reference.md)）。

## 许可

[MIT](LICENSE)
