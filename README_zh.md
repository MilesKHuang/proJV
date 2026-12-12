<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="720" alt="proJV"/>
</p>

<p align="center">
  <b>让你的 C++ 应用变成 agent-native。</b><br/>
  C++ 一直没有的那个 agent 运行时：一个头文件、一个静态库，不需要安装任何运行时。<br/>
  十行接进来 —— 再在它上面发布一个真正的产品。
</p>

<p align="center">
  <a href="README.md">English</a> | <b>简体中文</b> &nbsp;·&nbsp;
  <a href="#十行">十行</a> ·
  <a href="#ask-之外">ask 之外</a> ·
  <a href="#嵌进去">嵌进去</a> ·
  <a href="#它真的能发布">它真的能发布</a> ·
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
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV：提问、看它流式回答、展开工具行"/></a>
  <br/>
  <sub><b>跑在它上面的应用</b> &nbsp;·&nbsp; 与这一页讲的是同一个库</sub>
</p>

> proJV 的每一行代码 —— 引擎、终端界面、窗口、这个 SDK —— 都是 proJV 写的。四百次提交，一个 agent，
> 没有人类敲键。

---

## 为什么 C++ 需要它

所有 LLM agent 框架都在 Python 或 Node 里。把其中一个塞进 C++ 应用，你要么继承一套你没得选的运行时、
ABI、安装器和进程模型，要么自己手写 HTTP、SSE、工具分发、重试、上下文压缩和取消 —— 然后第二个功能再把
这些写一遍。

proJV 就是缺的那一层：**一个 C++20 的 harness，拥有整个回合** —— 请求、流式、工具、审批、持久化、取消
—— 都在一个头文件和一个静态库后面。你的应用拥有它的 UI 和业务逻辑；不必拥有一个回合循环。

| | |
|---|---|
| **不用装运行时** | 一个 `.lib`/`.a` 加一个头；没有 Python、没有 Node、没有服务 |
| **没有 ABI 桥** | agent 就在你的进程里、是 C++；你的类型本来就在那儿 |
| **没有插件注册表** | 扩展就是文件：提示词、skill、squad、主题、MCP 服务器 |
| **不用重写一遍** | 同一个库驱动一个已发布的终端应用和一个已发布的桌面应用 |

*`assets/tour-sdk.gif` —— 待录：`example/01_ask` 不带 key（内置假回复）跑一次，再带 key 跑一次。*

## 十行

从零到拿到答案，整个接入：

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("列出这里的文件，并总结这个项目。").c_str());
}
```

下面每一个都是同一个 harness，每段都是完整的程序主体。

**一个你程序里本来就会跑的函数据** —— 什么时候调它由模型决定：

```cpp
std::string room_temperature() { return "21 C"; }

projv::CustomTool tool;
tool.name        = "room_temperature";
tool.description = "报告这个房间的温度。用户问冷暖时调用它。";
tool.run         = [](const std::string&) { return room_temperature(); };
h.use(tool);           // 或者在构造前 cfg.customTools.push_back(tool)
```

**审批，你来回答，三种答案：**

```cpp
h.onApprovalAnswer = [](const projv::ApprovalRequest& r) {
    std::printf("%s ? ", r.command.c_str());
    return projv::ApprovalAnswer::Once;     // 或 Deny，或 Always（Strict 模式下拒收）
};
```

**一个 squad** —— 多 agent 工作流，角色和轮次写在 `config.json` 里：

```cpp
h.onEvent = [](const projv::Event& e) {     // 边跑边看这场辩论
    if (!e.role.empty()) std::printf("[%s] %s\n", e.role.c_str(), e.text.c_str());
};
h.activate(projv::Func::Squad, h.listSquads()[0], "调研一下竞品");
h.waitIdle();
```

**一个 wish** —— 回合循环一直继续，直到 agent 自己的清单为空：

```cpp
h.activate(projv::Func::Wish, "让测试全部通过，但不许改断言");
h.waitIdle();          // ask() 一个回合就停；wish 不会
```

**一个驱动它的定时器** —— 一个常驻助手：

```cpp
projv::DailyScheduler daily(h, projv::parseRoutine(projv::readFileText("routine.json")), "daily");
daily.onDue = [](const projv::DueTask& t) { std::printf("到期：%s\n", t.id.c_str()); };
daily.start();         // 不设 onDue 的话，它会自己提交 t.submission
```

## `ask` 之外

| 你得到 | 因为宿主需要 |
|---|---|
| 一条队列（`submitAsync`、`pendingCount`、`waitIdle`） | 一次一个回合是引擎的规矩，等待不该是你的问题 |
| 事件（`onEvent`、`onPhase`、`onTask`、`onState`） | UI 要的是进度，不是承诺 |
| 三态审批 | 危险命令是宿主**必须自己回答**的那件事，不能外包 |
| 带 `/undo` 的会话（`sessions`、`openSession`、`canUndo`） | 历史是产品功能，不是日志文件 |
| 你自己填的工具表（`builtin` 挡位 + `customTools` + `use`） | 你的程序知道模型不知道的事 |
| squad 的 A/B 工具继承 | 一条车道的工具留在那条车道，或者你有意共享 |
| 便宜的上下文 | 逐字节稳定的系统前缀让服务商的缓存一直热着（[为什么](docs/zh/07_decisions.md)） |
| `BuiltinTools::None` | 如果你的产品自带工具，可以带着零个内置工具嵌入 |

## 嵌进去

release 包里带着库那一半 —— 头文件、静态库和 CMake package config，所以不需要 clone：

```
sdk/include/projv/sdk.h                  整个公开界面，一个头文件
sdk/lib/libprojv_lib.a | proJV_lib.lib   引擎，静态库
sdk/lib/cmake/projv/projv-config.cmake   find_package(projv) 可用
sdk/README.md                            各平台的链接行
```

```cmake
find_package(projv REQUIRED)             # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

链接期依赖：curl（Windows 上 vendored，Linux 用系统的），SQLite 已编进库里。窗口那一半
（Dear ImGui、SDL2）**不在**库里：宿主自己画界面。

## 它真的能发布

一个没有产品压在上面的库只是承诺。这一个驱动三个宿主，都在这个仓库里。

**一个终端 agent。** 流式回答、可展开的工具行、diff、TODO 清单、squad 停靠面板、九个主题、`/wish`。

*`assets/tour-tui.gif` —— 待录：一个任务、流式输出、在工具行上按 F5、然后 `/wish`。*

**一个桌面窗口。** 同一份会话放在 Dear ImGui 里：折叠行、拖动分栏、右侧停靠面板。同一个引擎、同一份
对话、同一套快捷键。

*`assets/tour-studio.gif` —— 待录：提问、打开面板、切换主题。*

**Headless**，给脚本和 CI —— 一句提问进去，JSONL 事件流出来：

```bash
proJV_tui run -p "review the diff in example/" --jsonl --max-turns 4
```

*`assets/tour-squad.gif` —— 待录：`/monica` 作用于真实目录，五个角色辩论，报告落盘。*

## 为什么只有 4 MB

让它可嵌入的三个决定，同时让它小：

| 决定 | 效果 |
|---|---|
| **一个引擎，四种形态** | 终端、窗口、`run` 和你的程序都是同一个 `Engine` 的宿主；宿主只画，不重新实现回合 |
| **前缀缓存是设计出来的** | 系统前缀逐字节稳定，连消息条数也稳定，重复的回合复用缓存，而不是把同样的 token 再买一遍 |
| **扩展即文件** | 提示词、skill、squad、主题、python 工具、MCP 服务器 —— 没有注册表、没有包管理器、不加载代码 |

没有 Electron、没有 Node、没有 Python 运行时、没有服务：一个 C++20 二进制，链接 curl 和 SQLite。
架构，以及每个决定换来了什么：[docs/zh/advanced/architecture.md](docs/zh/advanced/architecture.md)。

## 文档

| | |
|---|---|
| [01 编译](docs/zh/01_build.md) | clone → 二进制 → 打包；应用或 SDK |
| [03 定制](docs/zh/03_customize.md) | 提示词、skill、squad、主题、MCP、python 工具 |
| [05 引擎](docs/zh/05_engine.md) | 回合、会话、工具、SDK 界面、十一个范例 |
| [advanced/](docs/zh/advanced/architecture.md) | 上下文预算、自定义工具、回合循环、审批、squad、架构 |
| [06 参考](docs/zh/06_reference.md) | 命令、快捷键、配置项、工具 |

`example/` 里十一个能跑的程序，六到二十二行，每个只回答一个问题，都不需要 API key。

## 参与

[CONTRIBUTING_zh.md](CONTRIBUTING_zh.md) · 测试：`ctest --test-dir build -C Release` ·
评审意见背后的规矩：[docs/zh/07_decisions.md](docs/zh/07_decisions.md)。

## 许可

[MIT](LICENSE)

---

<!--
  录制说明（给录 GIF 的人）
  ---------------------------------
  每个 12–20 秒、宽 820 px、循环、无音轨、暗色主题、做真事。每个文件 < ~4 MB，GitHub 才会内联播放。
  录好后把那一行斜体占位换成：
      <img src="assets/tour-XXX.gif" width="820" alt="..."/>

  tour-sdk.gif     两栏：example/01_ask 不带 key（内置假回复），再带真 key。
  tour-tui.gif     终端：输入一个任务、让它流式输出、在 read_file 行按 F5、然后 /wish。
  tour-studio.gif  窗口：在输入区问同一个问题、打开右侧面板、点一张主题卡。
  tour-squad.gif   「/monica 整理一下 docs 目录」：五张角色卡出现、跑完一轮、报告文件打开。
-->
