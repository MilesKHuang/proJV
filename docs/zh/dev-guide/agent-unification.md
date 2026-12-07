# Agent 统一（12 号文档）——还剩什么，怎么落

12 号文档的终点是"只有一种能调模型的类：`Agent`"。`SubAgent` 是同一个回合循环的第二份实现，
且缺七样东西（无项目前缀、无落库、无发送闸门、无 413 恢复、无压缩、无审批、无 diff 记录）。
这一页是把 `SubAgent` 删掉的计划——写完代码量过之后写的，不是照抄设计。

## 现在的位置

| 段 | 状态 |
|---|---|
| 1 — `Agent` 上的工具拦截钩子 | 已完成（`Agent::setToolInterceptor`，在 `executeToolInner` 里白名单检查之后被调用） |
| 2a — `resident` 的三处影响有名字 | 已完成（`SessionRuntime::Capabilities`：`dailyRoot`、`snapshots`、`absorbReport`） |
| 1 — 回合参数/结果、用空对象取代布尔开关、角色状态由 `Agent` 自持 | 未开始 |
| 2b — `SubAgent` 并入 `Agent` | 未开始；计划见下 |
| 3a/3b/3c — 派发注入、写作用域、只读子 Agent | 未开始 |

## 2b：实测结果

**测试注入点 83 处，分布在十个文件，三种形态。**

| 形态 | 数量 | 含义 |
|---|---:|---|
| `setResponder` | 64 | 一次脚本化的工具调用 |
| `setResponderMulti` | 15 | 一条回复里多个调用（并行派发） |
| `setResponderText` | 4 | 只有散文、没有工具调用 |

文档预估这 83 处要改造，并为此留了三分之一工期。实测不需要：只要
`SquadRunner::setResponder*` 保持现有签名、内部转调背后的 `Agent`，**一个调用点都不用改**。

**必须改的生产代码只有四处。**

| 位置 | 现在 | 之后 |
|---|---|---|
| `squad_runner.cpp`（`loadAgents`） | `make_unique<SubAgent>(displayName, prompt)` | `make_unique<Agent>(角色模式)`：不接存储、不接快照库、不注册工具 |
| `squad_runner.h` | 前向声明、`map<string, unique_ptr<SubAgent>>`、`agentById() -> SubAgent*` | 同样结构，类型换成 `Agent` |
| `agent_run.cpp`（或新增 `agent_role.cpp`） | `Agent` 只有主循环 | `runTurn(text, verb, force) -> std::string`，把 `SubAgent::turn()` 搬过来，含 `[no report]` / `[error]` 的返回契约 |
| `agentStatuses()` | 返回 `SquadRunner::AgentSnapshot`（id、显示名、旁白、activity） | 从 `AgentStatus` 投影，补 `id` / `displayName`；studio 与 TUI 的消费点跟着改 |

### 有一件事不是纯加法

`Agent(DeepSeekClient&, ToolRegistry&)` 持有的是**引用**，自己只拥有一个 `Session`；
而 `SubAgent` 自己拥有 `DeepSeekClient` **和** `Session`。所以"给 Agent 加一个角色模式"
并不是多一个字段：

- 角色需要自己的 client——模型、thinking 标志、tool_choice 都是按请求、按角色不同的；
- 最省事又正确的切法是让**宿主**拥有这些 client：`SquadRunner` 每个角色留一个
  `DeepSeekClient`，把引用交给 `Agent`。client 是资源，回合属于 Agent
  （12 号文档 6.1 节）。

这是 2b 的第一个提交，且**只动 `SquadRunner`**：`Agent` 的构造不变，主路径逐字不动，
四个基准就是证据。

## 不能丢的三条语义

一个 squad 能跑十个角色九十轮，靠的就是这三条，它们也是"这不是一次机械换类型"的原因：

1. **每个角色独立取消。** 一个角色按 ESC 不能停掉其他角色。
2. **一个角色同时只有一个回合。** 两次派发给同一角色会写坏它的会话。
3. **同目标串行、异目标并发。** monica 的并行靠它，确定性也靠它。

外加两条既有的字符串契约：角色返回的文本带 `[no report]` / `[error]` 前缀；`Agent`
自己的结果保持 `Error:` / `__WORKSPACE_VIOLATION__` 的形状（见 `decisions.md` 第 5 条）。

## 施工顺序

1. 在现有循环旁边加 `Agent::runTurn`（两者并存一个提交；主路径不动，四个基准必须纹丝不动）。
2. `SquadRunner` 改持 `Agent`；`setResponder*` 内部转调。那 83 处保持原样——**如果它们不能原样编译，说明转调写错了**。
3. `agentStatuses()` 改成投影 `AgentStatus`；dock 的消费点跟上。
4. 删掉 `sub_agent.cpp`，连同它名下那条 `core -> tools` 边（见 `decisions.md` 第 14 条：它是两条声明例外中的第二条）。

每一步一个提交，每一步的闸门都是：构建 + 六个测试可执行 + 四个基准 + `check_deps.py` +
`check_tests.py` + `check_includes.py`。
