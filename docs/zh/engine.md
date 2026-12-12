# 改引擎

一个引擎、一道门、一个壳：

```
projv_harness/          库 —— 宿主链接的一切
  include/projv/sdk.h   公开头（不 include 树里任何东西）
  sdk/                  Harness（那道门）+ 面向壳的 state / 映射 / 控制器
  core/runtime/         Engine：回合循环、会话、工具组装、提示词、daily
  core/agent/           Agent、唯一的回合循环、角色、squad、wish
  core/tool + tools/    工具表与工具本身
  view/                 前端共同绘制的推导
application/            宿主：tui/、studio/（以及它们的数据 projv_files/）
example/                十一个可跑范例，01_ask … 11_daily
```

`Engine` 跑一个回合。`Harness` 是通向它的唯一一道门：队列、审批、数据库、工具表都在它手上。
`SessionRuntime` 是应用在其上构建的**壳** —— 持有一个 `Harness`，决定"一个 pane 决定的事"
（config、角色、resident/daily）。TUI、窗口和 `run` 是这个壳的三个宿主。

## 先跑起来，再读

```bash
cmake --build build --config Release --target projv_demos
build/example/Release/01_ask               # 不用 key：demoConfig() 自己回答
build/example/Release/07_sessions sk-...   # 同一个程序，走真实 HTTP
```

| 想看 | 文件 |
|---|---|
| 六行看完整个 API | `example/01_ask.cpp` |
| 回合进行中的事件 | `example/02_stream.cpp` |
| 模型调用宿主提供的工具 | `example/03_tool.cpp` |
| 审批的三种回答 | `example/04_approve.cpp` |
| 状态栏画的那份快照 | `example/05_state.cpp` |
| 宿主供给的上下文 | `example/06_context.cpp` |
| 会话、数据库、撤销 | `example/07_sessions.cpp` |
| 后台任务自己汇报 | `example/08_tasks.cpp` |
| 回合中途取消 | `example/09_cancel.cpp` |
| 用宿主自己的工具表跑 squad | `example/10_squad.cpp` |
| 一个驱动 harness 的定时器 | `example/11_daily.cpp` |

`example/README.md` 是同一张表，每条附一句解释。

## 改哪里

| 想改 | 文件 | 会告诉你结果的那条测试 |
|---|---|---|
| 请求怎么拼（前缀、块、工具） | `core/agent/agent_request.cpp` | `test_agent_request` |
| 一轮之后继续还是停 | `core/runtime/engine_turn_chain.cpp`（`drive*`）、`turn_driver.h` | `test_turn_driver` |
| 审批策略（什么算危险） | `core/tool/delete_guard.cpp`、`agent_side.cpp` | `test_delete_guard`、`test_approval_policy` |
| 加一个内建工具 | `tools/<类>/…` + `core/runtime/engine_tools.cpp` 一行 | `test_capabilities` |
| 会话/提示词组装 | `core/context/`、`core/runtime/engine*.cpp` | `test_session_init`、`test_prompt_*` |
| SDK 界面 | `include/projv/sdk.h` + `sdk/` | `tests/sdk/*_goal.cpp` |
| squad | `core/agent/squad_runner*.cpp` | `test_squad_*` |

## 一屏看完 SDK

```cpp
projv::Harness h(projv::demoConfig());          // 或用完整的 HarnessConfig
h.onEvent   = [](const projv::Event& e) { /* 文字、工具、通知 */ };
h.onApproval= [](const projv::ApprovalRequest& r) { return true; };   // 或枚举：Deny/Once/Always
std::string a = h.ask("…");                     // 阻塞，一个回合，不做命令解析
h.submitAsync("…"); h.waitIdle();               // 排队
h.activate(projv::Func::Squad, h.listSquads()[0], "topic");          // 规范化命令行
```

`ask()` 是一个纯对话回合；**只有** `activate()` 拼命令串，而 `submit()` 始终是唯一解析点。审批是两个
刻度：`approvalMode`（判多严）与 `onApproval*`（谁来答）。

## 说"做完了"之前

```bash
ctest --test-dir build -C Release                     # 21 个目标：5 模块 + copy probe + 15 个 sdk goal
python scripts/dev/check_deps.py                      # 模块边界（拆分后两个根）
python scripts/dev/check_includes.py                  # 每个引号 include 都能解析
python scripts/dev/check_tests.py                     # 每个头文件都能被测试摸到
scripts/dev/baselines.py --check                      # 事件流、视图模型、请求形状、用例数
```

行为改动必须**故意**推动其中一份基线；声称"行为不变"的改动必须让四份逐字节相同 —— 这是最便宜的评审。

## 这段代码守的两条不变量

- **`IProcessRunner`：每个 runner 一次一个子进程，一个 runner 只有一个主人。** TUI 与壳各一个；窗口
  每个 pane 一个；squad worker 自己一个。把它做成池，就是一个 pane 的 Esc 取消另一个 pane 的编译。
- **引擎从不提及前端。** `check_deps` 强制：`Engine` 只能 include `core`、`client`、`platform`、
  `common`，不能碰 `application/`。
