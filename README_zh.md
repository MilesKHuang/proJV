<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="720" alt="proJV"/>
</p>

<p align="center">
  <b>让你的 C++ 应用变成 agent-native。</b><br/>
  C++ 一直没有的那个 agent 运行时：一个头文件、一个静态库，不需要安装任何运行时。<br/>
  把它当应用来用，或者把运行它的引擎嵌进你的程序。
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
  <sub><b>窗口</b> &nbsp;·&nbsp; 提问、看回答流式出现、展开一行工具调用</sub>
</p>

> **这一页没有一张是效果图。** 每一屏都是这个仓库的应用；每一行代码都来自 `example/` 里能编译、能运行、
> 不需要 API key 的程序。两者是同一个引擎。

---

## 你能做到什么

### 做到完成，而不是做到给出答案

`/wish` 给 agent 的是一个目标，不是一个问题。它自己列清单、自己拿主意，一直跑回合直到清单为空 ——
这就是"建议一个修法"和"修好了、测试过了"的区别。

> *`assets/p-wish.gif` 待录：`/wish 让测试通过，不许改断言`，TODO 面板逐条填上、逐条勾掉，最后停在
> "Wish stopped (todo:done)"。*

### 一个团队，而不是一段提示词

随包五个 squad：圆桌、调研蜂群、专家投票、开发/测试对、整理归档。一个 squad 就是一个 `config.json`
加每个角色一份 markdown 提示词 —— 你在对话里看他们辩论，在磁盘上读他们留下的报告。

> *`assets/p-squad.gif` 待录：`/monica 整理一下 docs 目录`，五张角色卡出现，跑完一轮，报告被打开。*

### 它可以用你的代码

你程序里本来就有的一个函数，加上一个名字和一句话，模型在需要时调用它 —— 结果作为一行可展开的工具调用
回到对话里。

> *`assets/p-tool.gif` 待录：问温度，出现 `room_temperature` 工具行，按 F5 展开返回的文字。*

### 破坏性的事不会背着你发生

删除、覆盖、推送都会停在对话框前，框里显示的是**那条命令原文**；"总是允许"只记住这一条，别的都不记
—— strict 模式连这个都拒收。

> *`assets/p-approval.gif` 待录：删一个文件，对话框显示命令，选"总是允许"，再执行同一条 —— 不再问。*

### 历史留得住，也退得回

每个会话就是一个数据库：带标题列出、连历史一起重开，`/undo` 把工作区文件恢复成上一回合之前的样子。

> *`assets/p-sessions.gif` 待录：F4 打开会话列表，重开一个旧会话，改动一次后 `/undo`。*

### 一个常驻助手

把 `routine.json` 指到某个时刻和一段提示词，daily 面板到点就开跑，把报告写进 `reports/daily/<日期>.md`，
用它自己的按日数据库。

> *`assets/p-daily.gif` 待录：daily 面板到点触发并写出报告。*

---

## 怎么开始

### 用这个应用

1. 到 [Releases](https://github.com/MilesKHuang/proJV/releases) 下载对应平台的压缩包并解压 —— 可执行
   文件和 `projv_files/` 放在一起，这一对就是安装。
2. 终端里运行 `proJV_tui`，或双击 `proJV_studio`。
3. 把 DeepSeek 的 API key 贴进迎接你的那个对话框。这是唯一的设置步骤：squad、主题、python 工具、
   定时任务都已在包里。

`/` 是命令菜单，`F2` 是设置，`F4` 打开历史会话。首次运行会生成什么、最常见的三种失败：
[docs/zh/02_first_run.md](docs/zh/02_first_run.md)。

### 用 SDK

release 包里带着库那一半 —— `sdk/include/projv/sdk.h`、静态库和 CMake package config；也可以
vendor 本仓库然后 `add_subdirectory(projv)`。然后七行：

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("列出这里的文件，并总结这个项目。").c_str());
}
```

这已经是一个完整回合：请求、流式、工具调用、重试、持久化。它**不**替你决定的是应用该决定的事 ——
审批、界面、显示哪些会话、加哪些工具。

```cmake
find_package(projv REQUIRED)             # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

深入就按这个顺序：`example/01_ask.cpp`（就是上面这段）→ `example/03_tool.cpp`（宿主工具）→
`example/04_approve.cpp`（三种答案）→ `example/10_squad.cpp`（多 agent）→
`example/11_daily.cpp`（定时器）。十一个程序，六到二十二行，每个只回答一个问题，都不需要 key。
之后看 [docs/zh/05_engine.md](docs/zh/05_engine.md) 拿全局地图，
[docs/zh/advanced/](docs/zh/advanced/architecture.md) 看机制。

链接期依赖：curl（Windows 上 vendored，Linux 用系统的），SQLite 已编进库里。窗口那一半
（Dear ImGui、SDL2）**不在**库里：宿主自己画界面。

## 为什么只有 4 MB

| 决定 | 效果 |
|---|---|
| **一个引擎，四种形态** | 终端、窗口、`run` 和你的程序都是同一个 `Engine` 的宿主；宿主只画，不重新实现回合 |
| **前缀缓存是设计出来的** | 系统前缀逐字节稳定，连消息条数也稳定，重复的回合复用缓存，而不是把同样的 token 再买一遍 |
| **扩展即文件** | 提示词、skill、squad、主题、python 工具、MCP 服务器 —— 没有注册表、没有包管理器、不加载代码 |

没有 Electron、没有 Node、没有 Python 运行时、没有服务：一个 C++20 二进制，链接 curl 和 SQLite。
架构，以及每个决定换来了什么：[docs/zh/advanced/architecture.md](docs/zh/advanced/architecture.md)。

*`assets/p-size.gif` 待录（可选）：release 页面旁边 `ls -lh` 两个二进制。*

## 文档

| | |
|---|---|
| [01 编译](docs/zh/01_build.md) | clone → 二进制 → 打包；应用或 SDK |
| [02 首次运行](docs/zh/02_first_run.md) | 解压 → key → 开始用，以及首次运行生成什么 |
| [03 定制](docs/zh/03_customize.md) | 提示词、skill、squad、主题、MCP、python 工具 |
| [04 前端](docs/zh/04_front_end.md) | 改 TUI 或窗口该动哪里 |
| [05 引擎](docs/zh/05_engine.md) | 回合、会话、工具、SDK 界面 |
| [advanced/](docs/zh/advanced/architecture.md) | 上下文预算、自定义工具、回合循环、审批、squad、架构 |
| [06 参考](docs/zh/06_reference.md) | 命令、快捷键、配置项、工具 |

proJV 的每一行 —— 引擎、终端界面、窗口、这个 SDK —— 都是 proJV 自己写的：四百次提交，一个 agent。

## 参与

[CONTRIBUTING_zh.md](CONTRIBUTING_zh.md) · 测试：`ctest --test-dir build -C Release` ·
评审意见背后的规矩：[docs/zh/07_decisions.md](docs/zh/07_decisions.md)。

## 许可

[MIT](LICENSE)

---

<!--
  录制说明 —— 一个能力一支 GIF，顺序与上面一致
  ---------------------------------
  每个 12–20 秒、宽 820 px、循环、无音轨、暗色主题、做真事、每个 < ~4 MB。
  录好后把每个小标题下面的斜体占位换成：
      <img src="assets/p-XXX.gif" width="820" alt="..."/>

  p-wish.gif      终端：`/wish 让测试通过，不许改断言`，TODO 面板逐条勾掉，最后 "Wish stopped (todo:done)"。
  p-squad.gif     `/monica 整理一下 docs 目录`：五张角色卡出现，跑完一轮，打开产出的报告。
  p-tool.gif      问温度，出现 `room_temperature` 工具行，按 F5 展开返回的文字。
  p-approval.gif  删一个文件，对话框显示命令原文，选"总是允许"，再执行同一条 —— 不再问。
  p-sessions.gif  F4 打开会话列表，重开一个旧会话，改动一次后 `/undo`。
  p-daily.gif     daily 面板到点触发，写出 reports/daily/<日期>.md。
  p-size.gif      可选：release 页面旁边 ls -lh 两个二进制。
-->
