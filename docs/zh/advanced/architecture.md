# 深入：软件架构，以及它换来的四件事

这是软件的形状、为什么是这个形状，以及每个决定换来了什么。写给准备改结构的人，不是写给用它的
人。

## 1. 一个引擎、一道门、一个壳

```
        你的程序                       proJV_tui          proJV_studio          `run`
             │                              │                   │                 │
             └──────────────┬───────────────┴─────────┬─────────┴─────────────────┘
                            ▼                         ▼
                     projv::Harness            SessionRuntime（壳）
                            │                         │
                            └────────────┬────────────┘
                                         ▼
                              Engine（core/runtime）
                  回合 · 会话 · 工具组装 · 提示词 · 持久化
                                         │
                    ┌────────────────────┼────────────────────┐
                    ▼                    ▼                    ▼
             core/agent            core/context|store        tools/
              唯一的回合循环        提示词、记忆、SQLite     工具本身
```

| 层 | 拥有 | 永不 |
|---|---|---|
| `Engine` | 一个回合：拼请求、流式接收、执行工具、决定是否继续、落库 | 提及前端、开窗口、决定颜色 |
| `Harness` | 唯一的门：一条队列、一个工作线程、审批、数据库、工具表、回调 | 决定"一个 pane 决定的事"（配置文件、角色、驻留面板） |
| `SessionRuntime`（壳） | 正是那些：`config.toml`、角色文本、会话目录、UI 要画的值 | 自己跑一个回合 |
| `view/` | 从会话到"用户读到什么"的唯一推导 | 负责绘制 |
| `application/*` | 绘制、输入、布局 | 发明内容 |

一句话判据：**`Engine` 是唯一跑回合的东西，它有三个装配** —— SDK 那道门、proJV 自己前端用的壳、
和你的程序。

## 2. 这条分界换来了什么

**SDK 不是移植，就是同一个二进制。** `projv::sdk` 是 `proJV_lib` 的别名；release 里发的是这个归档
加头文件。没有任何东西编译两遍，所以嵌入方的 bug 和 TUI 的 bug 是同一个 bug，修一次。

**引擎不依赖 UI 就能测。** `proJV_lib` 里没有 FTXUI、也没有 ImGui 类型；终端和窗口是它之上的可执行
文件。这就是为什么 21 个测试目标在一台没有窗口的机器上也全跑，以及为什么 Linux job 没有 SDL2 也能跑
测试集。

**改布局不会弄坏一个回合。** `application/` 可以 include 任何东西；`projv_harness/` 不能 include
`application/`。这条由构建本身兜住（前端头文件放进 `view/` 就编不过），再加评审。

## 3. 代价最大的四条不变量

这四条都不显眼，每条背后都有一个 bug：

| 不变量 | 没有它会怎样 |
|---|---|
| **一个 runner 一个主人，永不做池**（`IProcessRunner`） | 一个 pane 的 Esc 取消掉另一个 pane 的编译；TUI 和 studio 都在这条上出过事，之后才写下来 |
| **只有一份推导**（`view_model`） | 同一段对话在终端和窗口里渲染不同，而且差异是用户先发现的 |
| **系统前缀逐字节稳定，连消息条数也稳定** | 条数一变，后面全部移位，服务商的前缀缓存不命中 —— 账单涨上去，而表面上什么都没坏 |
| **团队状态带是浮层，绝不占位** | 状态带高度随角色数变化，squad 一启动就把每个气泡顶走（修过两次，第二次是删掉占位） |

前三条在 [07_decisions](../07_decisions.md) 里连同原因写着；第四条就写在它所在的位置
（`application/studio/studio_ui.cpp`）的注释里。

## 4. 为什么树是两个根

```
projv_harness/     库：宿主链接的一切（引擎、视图推导、SDK 那道门）
application/       宿主：tui/、studio/，以及它们运行时读的 application/projv_files/
example/           十一个程序，每个回答一个问题
tests/             ctest 目标；baseline/ 自带 runner 和期望文件
```

两个 include 根，而且**没有任何源文件在 include 前加树名**：`"core/agent/agent.h"`、
`"tui/app_tui.h"` 都按字面解析。搬一个模块是改 CMake，不是改三百个 include。`cmake/` 留在根目录，
因为它构建的是整棵树，不是单独的库。

## 5. 改结构时的阅读顺序

1. `docs/zh/07_decisions.md` —— 规矩，一条一因，附上它背后的失败。
2. `projv_harness/core/runtime/engine.h` —— 回合的轨道；链在 `engine_turn_chain.cpp`。
3. `projv_harness/sdk/harness_impl.h` —— 队列与映射，唯一同时认识引擎类型和 SDK 类型的地方。
4. `projv_harness/core/runtime/session_runtime.h` —— 一个壳被允许决定什么。
5. `tests/unit/test_shell.cpp`、`test_turn_driver.cpp`、`tests/sdk/*_goal.cpp` —— 被钉住的部分。

改变行为的结构改动必须**故意**推动基线（`python tests/baseline/run.py --check`）；声称中性的改动让
四份逐字节相同。
