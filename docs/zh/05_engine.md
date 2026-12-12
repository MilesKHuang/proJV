# 05 · 引擎：说明书

引擎是一份库，一道门，一个壳。这页是说明书：每个部分是什么、每个范例示范什么、以及要改机制而不是
调接口时该往哪走。

## 1. 分层

```
projv_harness/include/projv/sdk.h   公开头（不 include 树里任何东西）
projv_harness/sdk/                  Harness = 那道门；SessionRuntime = 壳（第一个宿主）
projv_harness/core/runtime/         Engine：回合循环、会话、工具组装、提示词、daily
projv_harness/core/agent/           Agent、唯一的回合循环、角色、squad、wish
projv_harness/core/tool + tools/    工具表与工具本身
projv_harness/core/context|store/   提示词、记忆、skill、压缩、数据库、快照
projv_harness/view/                 前端共同绘制的推导
projv_harness/{client,platform,common}/  DeepSeek HTTP、系统服务、小工具
application/{tui,studio}/           两个宿主
```

| 部分 | 一句话 |
|---|---|
| `Engine` | 跑一个回合：拼请求、流式接收、执行工具、决定是否继续、落库 |
| `Harness` | 通向 Engine 的唯一门：一条队列、一个工作线程、审批、数据库、工具表、回调 |
| `SessionRuntime`（壳） | **应用**决定的事：config、角色提示词、resident/daily 面板、sessions 目录、UI 要画的那些值 |
| `Agent` | 一个循环，策略是数据（`TurnPolicy`、`TurnParams`）；角色和 squad worker 是同一个类换值 |
| `view` | 从会话到"用户读到什么"的唯一推导 |

`Engine` 从不提及前端（`check_deps` 强制）。仓库**外**的宿主用 `Harness`；仓库**内**的宿主（TUI、
窗口、`run`）用 `SessionRuntime`。

## 2. 每个范例一句话

`cmake --build build --config Release --target projv_demos` 编译；任何一个都能不带 key 跑
（`demoConfig()` 自己回答），给一个 key 就走真实 HTTP。

| # | 文件 | 示范什么 | 什么时候照抄它 |
|---|---|---|---|
| 01 | `example/01_ask.cpp` | 六行看完整个 API：配置、`ask`、打印 | 你只想要一个答案 |
| 02 | `example/02_stream.cpp` | `onEvent`：文字增量、工具调用、通知 | 回合进行中要显示进度 |
| 03 | `example/03_tool.cpp` | 模型可以调用的宿主函数（`local_time`） | 你的程序已经知道模型不知道的事 |
| 04 | `example/04_approve.cpp` | 审批：`Deny`/`Once`/`Always`，`Strict` 拒收 `Always` | 命令可能有破坏性 |
| 05 | `example/05_state.cpp` | 状态栏要画的那份快照：阶段、tokens、TODO、wish | 你在画界面 |
| 06 | `example/06_context.cpp` | 宿主供给的角色与上下文块，顺序由引擎决定 | 你要嵌进一个有自己规矩的产品 |
| 07 | `example/07_sessions.cpp` | 一会话一库、`openSession`、`canUndo` | 你需要历史 |
| 08 | `example/08_tasks.cpp` | 后台任务的报告自己送到 | 你跑长命令 |
| 09 | `example/09_cancel.cpp` | 回合中途 `cancel()`，以及你能拿回什么 | 你有停止按钮 |
| 10 | `example/10_squad.cpp` | 用**你的**工具表跑 squad（B 路径） | 你要编排多个 agent |
| 11 | `example/11_daily.cpp` | 驱动 harness 的定时器（`dbDays == 0` = 单库） | 你要一个常驻助手 |

`example/README.md` 是同一张表，边跑边看的版本。

## 3. API 手册

```cpp
projv::HarnessConfig cfg;
cfg.apiKey = key;  cfg.workspace = "D:/proj/a";      // 实例身份，固定
cfg.dirs = projv::projvFilesExample();                // 应用那套 projv_files 布局
cfg.persistToDisk = false;                            // false：不建库、不建 sessions 目录
cfg.builtin = projv::BuiltinTools::All;               // All | ReadOnly | None（customTools 照注册）

projv::Harness h(cfg);
if (!h.ok()) return 1;                                // h.error() 说明原因
```

| 调用 | 含义 |
|---|---|
| `h.ask(text)` | 一个纯对话回合，阻塞，**不做命令解析**；失败返回空，`askError()` 解释 |
| `h.submitAsync(text)` + `h.waitIdle()` | 排队一句话；harness 一次一个回合地排干 |
| `h.activate(Func::Squad, info, "topic")` | 用引擎列出的对象拼出规范命令行，交给唯一解析点 |
| `h.appendImage(path, prompt)` | 给下一回合带一张图 |
| `h.onEvent` / `onNotice` / `onPhase` / `onState` / `onTask` | 正在发生什么（回合线程；只投递，别画） |
| `h.onApproval`（bool）或 `h.onApprovalAnswer`（`Deny`/`Once`/`Always`） | 谁来答危险命令 |
| `h.sessions()` / `openSession()` / `canUndo()` / `newChat()` | 历史 |
| `h.state()` / `todo()` / `tasks()` / `transcriptSince(id)` | UI 要画的值 |
| `h.cancel()` / `turns()` / `pendingCount()` / `turnFailed()` | 控制与轮询 |
| `h.listSquads()` / `listSkills()` / `use(tool)` | 安装了什么，以及中途加一个宿主工具 |

两个刻度必须分开：`approvalMode`（判多严）与 `onApproval*`（谁来答）。`ask()` 永不走斜杠层；只有
`activate()` 拼命令串；`submit()` 是唯一解析点。

## 4. 说明书不够用时：改机制

| 想改 | 从哪开始 | 哪条测试会告诉你 |
|---|---|---|
| 请求怎么拼（前缀、块、工具） | `core/agent/agent_request.cpp` | `test_agent_request` |
| 一轮之后继续还是停 | `core/runtime/engine_turn_chain.cpp`（`drive*`）、`turn_driver.h` | `test_turn_driver` |
| 什么算危险命令 | `core/tool/delete_guard.cpp` + `agent_side.cpp`（`awaitApproval`） | `test_delete_guard`、`test_approval_policy` |
| 加一个内建工具 | `tools/<类>/…` + `core/runtime/engine_tools.cpp` 一行 | `test_capabilities` |
| 会话/提示词组装 | `core/context/`、`core/runtime/engine*.cpp` | `test_session_init`、`test_prompt_*` |
| 壳的策略（config、角色、resident 面板） | `core/runtime/session_runtime.cpp` | `test_shell` |
| squad 引擎 | `core/agent/squad_runner*.cpp` | `test_squad_*` |
| SDK 界面本身 | `include/projv/sdk.h` + `sdk/` | `tests/sdk/*_goal.cpp` |

每个机制的完整说明在**头文件里**——头文件就是设计记录：`agent.h`（一个循环、策略是数据）、
`engine.h`（回合的轨道）、`session_runtime.h`（壳的表面）、`harness_impl.h`（队列与映射）、
`turn_driver.h`（定序链）。先读头的注释再读代码；每一份都写了它为什么存在，不只是做了什么。

一次改动必须守的规矩（模块边界、一个 runner 一个主人、基线门禁、只从视图模型渲染）在
[07_decisions](07_decisions.md)，一条一句。

### 三条机制，端到端讲清楚

回答的是**什么时候**和**为什么**（不是在哪里）—— 动它们之前先读对应的那篇：

| 页面 | 讲什么 |
|---|---|
| [advanced/context](advanced/context.md) | **上下文为什么便宜**：固定前缀与"长度也固定"的原因、90/95% 两道闸门、压缩保留什么、什么该放哪里 |
| [advanced/tools](advanced/tools.md) | **宿主自己加的工具**：从你的函数到模型手里的路线，以及工具消失的五个地方 |
| [advanced/turn_loop](advanced/turn_loop.md) | 一个回合怎么走：外层循环与五个驱动、内层循环的九步、两个循环在哪里相接 |
| [advanced/approval](advanced/approval.md) | 审批链：什么算危险、会话问不问、谁来答、"总是允许"记在哪 |
| [advanced/squad_engine](advanced/squad_engine.md) | squad 解释器：角色怎么建、A/B 两条工具路径、轮次与投票、何时结束 |

其余行为的事实都在代码自己的注释里 —— 从你准备改的那个文件的头部读起，每一份都写了它为什么存在。

## 5. 说"做完了"之前

```bash
ctest --test-dir build -C Release                     # 21 个目标：5 模块 + copy probe + 15 sdk goal
python scripts/dev/check_deps.py                      # 模块边界（两个根）
python scripts/dev/check_includes.py                  # 每个引号 include 都能解析
python scripts/dev/check_tests.py                     # 每个头文件都能被测试摸到
scripts/dev/baselines.py --check                      # 事件流、视图模型、请求形状、用例数
```

行为改动**故意**推动一份基线；声称中性的改动让四份逐字节相同。哪条测试覆盖哪块：
[08_test_map](08_test_map.md)。
