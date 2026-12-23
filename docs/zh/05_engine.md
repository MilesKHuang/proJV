# 05 · 引擎：说明书

引擎就一份库，一道门，一个壳。这页是说明书：每块是什么、每个例子示范什么、要改机制而不是调接口时该
往哪走。

## 1. 分层

```
projv_harness/include/projv/sdk.h   公开头（不 include 树里任何东西）
projv_harness/sdk/                  Harness = 那道门；SessionRuntime = 壳（第一个宿主）
projv_harness/core/runtime/         Engine：回合循环、会话、工具组装、提示词、daily
projv_harness/core/agent/           Agent、唯一的回合循环、角色、squad、wish
projv_harness/core/tool + tools/    工具表和工具本身
projv_harness/core/context|store/   提示词、记忆、skill、压缩、数据库、快照
projv_harness/view/                 前端共同绘制的推导
projv_harness/{client,platform,common}/  DeepSeek HTTP、系统服务、小工具
application/{tui,studio}/           两个宿主
```

| 这块 | 一句话 |
|---|---|
| `Engine` | 跑一个回合：拼请求、流式收、执行工具、决定要不要继续、落库 |
| `Harness` | 通向 Engine 的唯一一道门：一条队列、一个工作线程、审批、数据库、工具表、回调 |
| `SessionRuntime`（壳） | **应用**决定的事：config、角色提示词、驻留的 daily 面板、sessions 目录、UI 要画的那几个值 |
| `Agent` | 一个循环，策略是数据（`TurnPolicy`、`TurnParams`）；角色和 squad worker 是同一个类换值 |
| `view` | 从"会话"到"用户读到什么"的唯一推导 |

`Engine` 里不会出现任何前端的东西（构建和评审一起守这条）。仓库**外**的宿主用 `Harness`；仓库**里**的
宿主（TUI、窗口、`run`）用 `SessionRuntime`。

## 2. 每个例子一句话

`cmake --build build --config Release --target projv_demos` 编出来；随便哪个都能不带 key 跑
（`demoConfig()` 自己会答），给一个 key 就走真实 HTTP。

| # | 文件 | 示范什么 | 什么时候照抄它 |
|---|---|---|---|
| 01 | `example/01_ask.cpp` | 六行看完整个接口：配置、`ask`、打印 | 你只想要一个答案 |
| 02 | `example/02_stream.cpp` | `onEvent`：文字增量、工具调用、通知 | 回合进行中要给人看进度 |
| 03 | `example/03_tool.cpp` | 模型可以调的宿主函数（`local_time`） | 你的程序知道模型不知道的事 |
| 04 | `example/04_approve.cpp` | 审批：`Deny`/`Once`/`Always`，`Strict` 拒收 `Always` | 命令可能有破坏性 |
| 05 | `example/05_state.cpp` | 状态栏要画的那份快照：阶段、tokens、TODO、wish | 你在画界面 |
| 06 | `example/06_context.cpp` | 宿主给的角色和上下文块，顺序由引擎定 | 你要嵌进一个有自己规矩的产品里 |
| 07 | `example/07_sessions.cpp` | 一会话一个库、`openSession`、`canUndo` | 你需要历史 |
| 08 | `example/08_tasks.cpp` | 后台任务结束后自己把结果送回来 | 你会跑长命令 |
| 09 | `example/09_cancel.cpp` | 回合中途 `cancel()`，以及能拿回什么 | 你有停止按钮 |
| 10 | `example/10_squad.cpp` | 用**你的**工具表跑 squad（B 路径） | 你要编排多个 agent |
| 11 | `example/11_daily.cpp` | 驱动 harness 的定时器（`dbDays == 0` = 单库） | 你要一个常驻助手 |

`example/README.md` 是同一张表，边跑边看的那个版本。

## 3. 接口手册

```cpp
projv::HarnessConfig cfg;
cfg.apiKey = key;  cfg.workspace = "D:/proj/a";      // 实例身份，固定不变
cfg.dirs = projv::projvFilesExample();                // 应用那套 projv_files 布局
cfg.persistToDisk = false;                            // false：不建库、不建 sessions 目录
cfg.builtin = projv::BuiltinTools::All;               // All | ReadOnly | None（customTools 照样注册）

projv::Harness h(cfg);
if (!h.ok()) return 1;                                // h.error() 会说为什么
```

| 调用 | 意思 |
|---|---|
| `h.ask(text)` | 一个纯对话回合，阻塞，**不做命令解析**；失败返回空，`askError()` 说明原因 |
| `h.submitAsync(text)` + `h.waitIdle()` | 排队一句话；harness 一次一个回合地排队消化 |
| `h.activate(Func::Squad, info, "topic")` | 用引擎列出来的对象拼成规范命令行，交给唯一那个解析点 |
| `h.appendImage(path, prompt)` | 给下一回合带一张图 |
| `h.onEvent` / `onNotice` / `onPhase` / `onState` / `onTask` | 正在发生什么（在回合线程里回调；只投递，别直接画） |
| `h.onApproval`（bool）或 `h.onApprovalAnswer`（`Deny`/`Once`/`Always`） | 谁来决定危险命令 |
| `h.sessions()` / `openSession()` / `canUndo()` / `newChat()` | 历史 |
| `h.state()` / `todo()` / `tasks()` / `transcriptSince(id)` | UI 要画的那几个值 |
| `h.cancel()` / `turns()` / `pendingCount()` / `turnFailed()` | 控制和轮询 |
| `h.listSquads()` / `listSkills()` / `use(tool)` | 装了哪些东西，以及中途加一个宿主工具 |
| `h.squadRun()` | 正在跑的那次 squad：`running`、squad 名、topic，以及盖在该 run 每条消息上的 `runId`（"squad-<epoch-ms>"，`ChatItem::squadRunId`） |

`h.squadRun()` 是只读快照（`projv::SquadRunView`）。一个会话同一时刻至多一个 squad，所以它描述
的是当前这次 run 而不是历史：从 run 开始到结束（完成、取消、失败或零事件）字段都有值，不跑时为空。

两个刻度必须分开：`approvalMode`（判多严）和 `onApproval*`（谁回答）。`ask()` 永远不走斜杠那一层；
只有 `activate()` 会拼命令串；`submit()` 是唯一的解析点。

## 4. 说明书不够用时：改机制

| 你想改 | 从哪开始 | 哪条测试会告诉你结果 |
|---|---|---|
| 请求怎么拼（前缀、块、工具） | `core/agent/agent_request.cpp` | `test_agent_request` |
| 一轮之后继续还是停 | `core/runtime/engine_turn_chain.cpp`（`drive*`）、`turn_driver.h` | `test_turn_driver` |
| 什么算危险命令 | `core/tool/delete_guard.cpp` + `agent_side.cpp`（`awaitApproval`） | `test_delete_guard`、`test_approval_policy` |
| 加一个内建工具 | `tools/<类>/…` + `core/runtime/engine_tools.cpp` 加一行 | `test_capabilities` |
| 会话/提示词怎么组装 | `core/context/`、`core/runtime/engine*.cpp` | `test_session_init`、`test_prompt_*` |
| 壳的策略（config、角色、驻留面板） | `core/runtime/session_runtime.cpp` | `test_shell` |
| squad 引擎 | `core/agent/squad_runner*.cpp` | `test_squad_*` |
| SDK 接口本身 | `include/projv/sdk.h` + `sdk/` | `tests/sdk/*_goal.cpp` |

每个机制的完整说明都在**头文件的注释里** —— 头文件就是设计记录：`agent.h`（一个循环、策略是数据）、
`engine.h`（回合的轨道）、`session_runtime.h`（壳被允许决定什么）、`harness_impl.h`（队列和映射）、
`turn_driver.h`（那条定序链）。先读头的注释再读代码；每一份都写了它为什么存在，不只是做了什么。

一次改动必须守的规矩（模块边界、一个 runner 一个主人、基线门禁、只从视图模型渲染）在
[07 规矩](07_decisions.md)，一条一句。

### 三条机制，从头讲到尾

这几页回答的是**什么时候**和**为什么**（不是"在哪"）—— 动它们之前先读对应的那篇：

| 页面 | 讲什么 |
|---|---|
| [advanced/context](advanced/context.md) | **上下文为什么便宜**：固定前缀、为什么连"条数"也不能变、90/95% 两道闸门、压缩留下什么 |
| [advanced/tools](advanced/tools.md) | **宿主自己加的工具**：从你的函数到模型手里这一路，以及工具会消失的五个地方 |
| [advanced/turn_loop](advanced/turn_loop.md) | 一个回合怎么走：外层循环和五个驱动、内层循环的九步、两个循环在哪里接上 |
| [advanced/approval](advanced/approval.md) | 审批这条链：什么算危险、这个会话问不问、谁来答、"总是允许"记在哪 |
| [advanced/squad_engine](advanced/squad_engine.md) | squad 解释器：角色怎么建、A/B 两条工具路径、轮次和投票、什么时候结束 |
| [advanced/architecture](advanced/architecture.md) | 软件的形状：一个引擎 / 一道门 / 一个壳，这条分界换来了什么，以及代价最大的四条不变量 |

其余行为上的事实都在代码自己的注释里 —— 从你准备改的那个文件的头部读起，每份都写了它为什么存在。

## 5. 说"做完了"之前

```bash
ctest --test-dir build -C Release                 # 21 个目标：5 个模块 + copy probe + 15 个 sdk goal
python tests/baseline/run.py --check              # 事件流、视图模型、请求形状、用例数
```

行为变了，就**故意**推动其中一份基线；号称中性的改动，让四份逐字节相同。哪条测试覆盖哪一块：
[08 测试地图](08_test_map.md)。
