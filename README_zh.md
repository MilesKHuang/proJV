<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="760" alt="proJV"/>
</p>

<p align="center">
  <b>一个能嵌进你程序里的 AI 编码 agent —— 4 MB，无运行时，一个静态库。</b><br/>
  终端、桌面窗口、headless、或你自己的程序里。同一个引擎，四种形态。
</p>

<p align="center">
  <a href="README.md">English</a> | <b>简体中文</b> &nbsp;·&nbsp;
  <a href="#快速开始">快速开始</a> ·
  <a href="#你能得到什么">你能得到什么</a> ·
  <a href="#嵌进你的程序">嵌进你的程序</a> ·
  <a href="#文档">文档</a>
</p>

<p align="center">
  <img src="https://img.shields.io/github/actions/workflow/status/MilesKHuang/proJV/ci.yml?branch=main&amp;label=CI" alt="CI"/>
  <img src="https://img.shields.io/github/v/release/MilesKHuang/proJV" alt="Release"/>
  <img src="https://img.shields.io/github/license/MilesKHuang/proJV" alt="License"/>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-lightgrey" alt="Platform"/>
  <img src="https://img.shields.io/badge/C%2B%2B-20-blue" alt="C++20"/>
  <img src="https://img.shields.io/badge/binary-~4%20MB-green" alt="Binary"/>
  <img src="https://img.shields.io/badge/runtime-none-brightgreen" alt="No runtime"/>
</p>

<!--
  待录 GIF 清单见文末「录制说明」。录好后把那一行斜体占位换成：
      <img src="assets/tour-studio.gif" width="820" alt="..."/>
-->

<p align="center">
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV：提问、看它流式回答、展开工具行"/></a>
  <br/>
  <sub><b>窗口</b> &nbsp;·&nbsp; 提问、看回答流式出现、展开一行工具调用 &nbsp;·&nbsp; 点击看原图</sub>
</p>

> **proJV 的每一行代码都是 proJV 写的。** agent、它的终端界面、它的窗口、它的 SDK —— 你正在读的
> 这个工具，在这个仓库里，用四百多次提交把自己写了出来。

---

## 快速开始

1. 到 [Releases](https://github.com/MilesKHuang/proJV/releases) 下载对应平台的压缩包并解压。
   可执行文件和 `projv_files/` 放在一起 —— 这一对就是安装。
2. 终端里运行 `proJV_tui`，或双击 `proJV_studio`。
3. 把 DeepSeek 的 API key 贴进迎接你的那个对话框。这是唯一的设置步骤。

这就是完整安装：五个 squad、九个主题、python 工具、每日定时器都已经在包里。想自己编？一条命令：

```bat
scripts\clean_and_build.bat      :: Windows，普通命令提示符即可
```

```bash
./scripts/clean_and_build.sh    # Linux
```

## 你能得到什么

**一个把活干完的终端 agent。** 流式回答、可展开的工具行、diff、TODO 清单、squad 停靠面板、九个
主题，以及 `/wish` —— 自己拿主意、一直干到清单为空的模式。

*`assets/tour-tui.gif` —— 待录：输入一个任务、看它流式输出、按 F5 展开工具行。*

**覆盖在同一会话上的桌面窗口。** 可折叠行、可拖动分栏、右侧停靠面板，键盘优先。同一个引擎、同一份
对话、同一套快捷键。

*`assets/tour-studio.gif` —— 待录：提问、打开右侧面板、切换主题。*

**读得懂的多 agent 工作流。** 随包五个 squad：圆桌、调研蜂群、专家投票、开发/测试对、整理归档。
一个 squad 就是一个 `config.json` 加每个角色一份 markdown 提示词 —— 没有 SDK、没有图形编辑器、
没有 YAML。

*`assets/tour-squad.gif` —— 待录：`/monica` 作用于一个真实目录，五个角色辩论，最后产出报告。*

**给脚本和 CI 用的 headless 模式。** 一句提问进去，JSONL 事件流出来。

```bash
proJV_tui run -p "review the diff in example/" --jsonl --max-turns 4
```

## 嵌进你的程序

同一个引擎就是那个库。release 包里带着 `sdk/`：头文件、静态库、CMake package config ——
`find_package(projv)` 直接可用，不需要 clone。

```cmake
find_package(projv REQUIRED)          # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>

projv::Harness h({.apiKey = key, .workspace = "."});
h.onApproval = [](const projv::ApprovalRequest& r) { return true; };
std::puts(h.ask("Hello proJV").c_str());
```

`ask`、一条队列、事件、三态审批、带 `/undo` 的会话、你自己填的工具表、能驱动它的定时器 ——
`example/` 里十一个能跑的程序，六到二十二行，每个只回答一个问题。

*`assets/tour-sdk.gif` —— 待录：`example/01_ask` 不带 key 跑一次（内置假回复），再带 key 跑一次。*

## 为什么它能这么小

小在这里不是口号，是架构的结果。三件事让它停在约 4 MB、且不需要安装任何运行时：

| 做法 | 怎么做到的 |
|---|---|
| **一个引擎，四种形态** | 终端、窗口、headless `run` 和你的程序都是同一个 `Engine` 的宿主。宿主只负责画，不重新实现一个回合。 |
| **前缀缓存是设计出来的** | 系统前缀逐字节稳定（固定条数的固定消息），所以重复的回合复用服务商的缓存，而不是为同样的 token 再付一次钱。[为什么](docs/zh/07_decisions.md) |
| **所有扩展都是文件** | 提示词、skill、squad、主题、python 工具、MCP 服务器。没有插件注册表、没有包管理器、不从磁盘加载代码。 |

没有 Electron、没有 Node、没有 Python 运行时、没有要先起的服务：一个 C++20 二进制，只链接 curl 和
SQLite。

*`assets/tour-size.gif` —— 待录：下载页旁边跑一次 `ls -lh`，两个二进制的大小。*

## 四种形态，一个引擎

| 你想 | 用 |
|---|---|
| 在终端里干活 | `proJV_tui` —— 鼠标、主题、停靠面板 |
| 要一个窗口 | `proJV_studio` —— ImGui、分栏、折叠 |
| 写脚本或 CI 任务 | `proJV_tui run -p … --jsonl` |
| 在它上面做自己的产品 | `projv::sdk` —— release 里的头和静态库 |

## 剩下的在哪

- **`docs/zh/`**（英文镜像 `docs/en/`）—— 六页编号文档，加上深度页：编译、首次运行、定制、前端、
  引擎、参考、规矩、测试地图，以及 `advanced/` 里的上下文预算、自定义工具、回合循环、审批、squad
  和软件架构。
- **`example/`** —— 十一个范例，不带断言，不需要 key。
- **`application/projv_files/`** —— 所有不用重编就能改的东西。

## 参与

[CONTRIBUTING_zh.md](CONTRIBUTING_zh.md) · 测试：`ctest --test-dir build -C Release` ·
评审意见背后的规矩：[docs/zh/07_decisions.md](docs/zh/07_decisions.md)。

## 许可

[MIT](LICENSE)

---

<!--
  录制说明（给录 GIF 的人）
  ---------------------------------
  目标：每个 12–20 秒、宽 820 px、循环、无音轨、暗色主题、做真事（不要空窗口）。
  每个文件控制在 ~4 MB 以内，GitHub 才会内联播放。

  tour-tui.gif      终端 100x30：输入「列出这里的文件并总结这个项目」，让它流式输出，
                    在 read_file 那一行按 F5 展开，然后 /wish 一个小任务。
  tour-studio.gif   窗口：在输入区问同一个问题，打开右侧面板，点一张主题卡。
  tour-squad.gif    终端或窗口：`/monica 整理一下 docs 目录`，五张角色卡出现，
                    跑完一轮，打开产出的报告。
  tour-sdk.gif      终端两栏：example/01_ask 不带 key（内置假回复），再带 key。
  tour-size.gif     浏览器停在 release 页面，旁边终端 `ls -lh` 两个二进制。
  star-cta.gif      可选：3 秒点击 Star 按钮，放在「快速开始」之后。
-->
