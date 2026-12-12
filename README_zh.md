<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="720" alt="proJV"/>
</p>

<p align="center">
  <b>让你的 C++ 应用变成 agent-native。</b><br/>
  C++ 一直没有的那个 agent 运行时：一个头文件、一个静态库，不需要安装任何运行时。<br/>
  六个调用，每个不超过十行 —— 而仓库里的这个应用，每一段代码都在它上面跑。
</p>

<p align="center">
  <a href="README.md">English</a> | <b>简体中文</b> &nbsp;·&nbsp;
  <a href="#六个调用">六个调用</a> ·
  <a href="#嵌进去">嵌进去</a> ·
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
  <sub><b>仓库里的这个应用</b> &nbsp;·&nbsp; 跑的就是这一页讲的库</sub>
</p>

> **这一页没有一张是效果图。** 每段代码都是 `example/` 里能编译、能运行、不需要 API key 的程序；
> 每一屏截图都来自这个仓库的应用，而它构建于同一个库。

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
| **不用重写一遍** | 同一个库驱动已发布的终端应用和已发布的窗口应用 |

## 六个调用

每一节先是一段完整的程序主体，然后是同一个能力在应用里的样子 —— 让代码和证据挨在一起。

### 1 · Ask

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("列出这里的文件，并总结这个项目。").c_str());
}
```

> **在应用里** —— *`assets/p-ask.gif` 待录：输入区、回答流式出现、结束。*

### 2 · 把你程序里已有的函数变成工具

```cpp
std::string room_temperature() { return "21 C"; }

projv::CustomTool tool;
tool.name        = "room_temperature";
tool.description = "报告这个房间的温度。用户问冷暖时调用它。";
tool.run         = [](const std::string&) { return room_temperature(); };
h.use(tool);           // 或者在构造前 cfg.customTools.push_back(tool)
```

> **在应用里** —— *`assets/p-tool.gif` 待录：工具行出现 `room_temperature`，展开它，看到返回的文字。*

### 3 · 审批：你来回答，三种答案

```cpp
h.onApprovalAnswer = [](const projv::ApprovalRequest& r) {
    std::printf("%s ? ", r.command.c_str());
    return projv::ApprovalAnswer::Once;     // 或 Deny，或 Always（Strict 模式下拒收）
};
```

> **在应用里** —— *`assets/p-approval.gif` 待录：删除一个文件，对话框显示那条命令原文，选"总是允许"，再执行同一条 —— 不再问。*

### 4 · 一个 squad：多 agent 工作流写在 `config.json` 里

```cpp
h.onEvent = [](const projv::Event& e) {     // 边跑边看这场辩论
    if (!e.role.empty()) std::printf("[%s] %s\n", e.role.c_str(), e.text.c_str());
};
h.activate(projv::Func::Squad, h.listSquads()[0], "调研一下竞品");
h.waitIdle();
```

> **在应用里** —— *`assets/p-squad.gif` 待录：`/monica` 作用于真实目录，五张角色卡出现，跑完一轮，报告被打开。*

### 5 · 一个 wish：循环一直继续，直到清单为空

```cpp
h.activate(projv::Func::Wish, "让测试全部通过，但不许改断言");
h.waitIdle();          // ask() 一个回合就停；wish 不会
```

> **在应用里** —— *`assets/p-wish.gif` 待录：`/wish …`，TODO 清单逐条填上、逐条勾掉，最后停在 "Wish stopped (todo:done)"。*

### 6 · 一个定时器驱动它：常驻助手

```cpp
projv::DailyScheduler daily(h, projv::parseRoutine(projv::readFileText("routine.json")), "daily");
daily.onDue = [](const projv::DueTask& t) { std::printf("到期：%s\n", t.id.c_str()); };
daily.start();         // 不设 onDue 的话，它会自己提交 t.submission
```

> **在应用里** —— *`assets/p-daily.gif` 待录：09:00 到点，daily 面板跑它的简报，并写出 `reports/daily/<日期>.md`。*

**三个宿主，一条调用路径：** 终端（`proJV_tui`）、窗口（`proJV_studio`）和 headless 的 `run`
子命令（`run -p "…" --jsonl --max-turns 4`）都是同一个引擎的装配 —— 所以上面的截图和旁边的代码不可能
对不上。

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
| [03 定制](docs/zh/03_customize.md) | 提示词、skill、squad、主题、MCP、python 工具 |
| [05 引擎](docs/zh/05_engine.md) | 回合、会话、工具、SDK 界面、十一个范例 |
| [advanced/](docs/zh/advanced/architecture.md) | 上下文预算、自定义工具、回合循环、审批、squad、架构 |
| [06 参考](docs/zh/06_reference.md) | 命令、快捷键、配置项、工具 |

`example/` 里十一个能跑的程序，六到二十二行，每个只回答一个问题，都不需要 API key。proJV 的每一行
—— 引擎、终端界面、窗口、这个 SDK —— 都是 proJV 自己写的：四百次提交，一个 agent。

## 参与

[CONTRIBUTING_zh.md](CONTRIBUTING_zh.md) · 测试：`ctest --test-dir build -C Release` ·
评审意见背后的规矩：[docs/zh/07_decisions.md](docs/zh/07_decisions.md)。

## 许可

[MIT](LICENSE)

---

<!--
  录制说明 —— 一个能力一支 GIF，各自贴在自己那段代码下面
  ---------------------------------
  每个 12–20 秒、宽 820 px、循环、无音轨、暗色主题、做真事、每个文件 < ~4 MB。
  录好后把 `> **在应用里**` 那一行下面的斜体占位换成：
      <img src="assets/p-XXX.gif" width="820" alt="..."/>

  p-ask.gif      窗口：输入第 1 节那句话，看它流式输出。
  p-tool.gif     终端：问温度，出现 `room_temperature` 工具行，按 F5 展开返回的文字。
  p-approval.gif 终端：删一个临时文件，对话框显示命令原文，选"总是允许"，再删同一条 —— 不再问。
  p-squad.gif    终端或窗口：`/monica 整理一下 docs 目录`，角色卡出现，跑完一轮，打开产出的报告。
  p-wish.gif     终端：`/wish 让测试全部通过`，TODO 面板逐条勾掉，最后 "Wish stopped (todo:done)"。
  p-daily.gif    窗口：daily 面板到点跑简报，写出 reports/daily/<日期>.md。
  p-size.gif     可选：release 页面旁边 ls -lh 两个二进制。
-->
