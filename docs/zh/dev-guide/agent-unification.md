# Agent 统一（12 号文档）——还剩什么，怎么落

12 号文档的终点是"只有一种能调模型的类：`Agent`"。`SubAgent` 是同一个回合循环的第二份实现，
且缺七样东西（无项目前缀、无落库、无发送闸门、无 413 恢复、无压缩、无审批、无 diff 记录）。
这一页是把 `SubAgent` 删掉的计划——写完代码量过之后写的，不是照抄设计。

## 回合循环现在的样子（01 号文档，L1）

下面的分段是历史；这一段是代码今天的样子，也是改动一个回合时必须守住的边界。

- **一条循环、两个入口**：`agent_loop.cpp` 里是九步（开始回合、拼请求、发送前闸门、
  一次交换、恢复、落库、工具、停止、收尾）。`Agent::run()` 与 `Agent::runRoleTurn()`
  都只是包装层：它们声明"这是主回合"或"这是产出报告的回合"，把 `TurnPolicy` 交给同一个
  循环。没有第二条循环，也没有只给角色用的某一步副本。
- **策略位**（`agent_types.h` 的 `TurnPolicy`）：审批通路（`Dialog`/`Deny`/`Auto`）、
  是否发布流式文本、插件步、报告协议。`policyFor(reportTurn)` 负责取值：被声明过的
  agent 按自己那一行，没有声明的按入口自己的那一行。
- **地板是内联的，不是钩子**：发送前闸门（`ensureRequestFits`，90% 检查点、95% 上限）
  与 400/413 恢复。跑九十轮的角色也有上下文。
- **声明表**（`agent_archetypes.h`）：每类 agent 一行，装配时 `apply(agent, kind)`。
  安全边界就在这张表里——main/daily 扇出去的孩子**只读**，只有 squad 的 supervisor
  能派可写 worker。
- **状态路径零锁**（`agent.h`，4.2.2 节）：工作线程持有草稿，用
  `atomic<shared_ptr<const AgentStatus>>` 每帧最多发布一次不可变副本，读者一次原子
  load 不可能读到撕裂的值。`newTurn()` / `clearSession()` 是第二写者：它们只发布
  一份新的 Idle 快照、不碰草稿——安全的前提是它们只在回合边界被调用。
- **无论循环以后长成什么样都不能丢的东西**：审批 rendezvous（`awaitApproval` 等
  `approvalMutex_`/`approvalCv_`、由 UI 唤醒）必须留在 `Dialog` 分支；发布可以关，
  但 `currentContent_` 必须继续累加（角色的文本就是它的报告）；宿主自答的工具
  （`request_agent`）不是 registry 工具，任何白名单都不该拒绝它。

## 现在的位置

| 段 | 状态 |
|---|---|
| 1 — `Agent` 上的工具拦截钩子 | 已完成（`Agent::setToolInterceptor`，在 `executeToolInner` 里白名单检查之后被调用） |
| 2a — `resident` 的三处影响有名字 | 已完成（`SessionRuntime::Capabilities`：`dailyRoot`、`snapshots`、`absorbReport`） |
| 1 — 回合参数/结果、用空对象取代布尔开关、角色状态由 `Agent` 自持 | 未开始 |
| 2b — `SubAgent` 并入 `Agent` | **完成**：`Agent::runRoleTurn` 承载循环，`SquadRunner` 持有 `Agent`，`sub_agent.cpp` 已删除 |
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
| `agentStatuses()` | 返回 `a squad-only snapshot type`（id、显示名、旁白、activity） | 从 `AgentStatus` 投影，补 `id` / `displayName`；studio 与 TUI 的消费点跟着改 |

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

### 移植笔记：`SubAgent::turn()` 到底做什么

动笔写 `Agent::runTurn` 之前先读这个。七步，其中五步在 `Agent` 上已经有对应实现：

| # | `turn()` 里的步骤 | `Agent` 现在的状况 |
|---|---|---|
| 1 | 拼请求（模型、预算、`toolChoice`、`thinking`） | `buildChatRequest()` + `client/request.h`；角色通过 `TurnParams` 提供自己的值 |
| 2 | 用测试 responder 代替真实 API（三种形态） | 缺——目前只有 `setToolInterceptor` |
| 3 | 流式累加文本、推理与工具调用 | `makeCallbacks()` |
| 4 | 落 assistant 消息，**带 `reasoningContent`** | 已有；规则见 `decisions.md` 第 7 条 |
| 5 | verb 工具：解析 `file_requests`，轮次还有就跑，否则回 `OK` 并收尾 | `executeFileRequests()` 在 `SubAgent` 里，也是那个文件 include `tools/file` 的原因——将来变成组装点安装的回调 |
| 6 | 响应里每个调用都要有工具结果（不留孤儿 `tool_calls`） | `Agent` 也必须守的不变量 |
| 7 | `request_agent`：按目标分组、同目标串行、异目标在 `Semaphore(maxParallel)` 下并发、结果按调用顺序写回、等待可取消 | 刻意缺失——12 号文档 4.2 节要求由宿主**注入**派发器，而不是内建 |

第 5 步就是消掉第二条 `core -> tools` 例外的动作，第 7 步属于 3a。两者都不必放进第一个提交：
`runTurn` 可以先移植第 1–4 步和第 6 步，文件请求路径暂时返回今天轮次耗尽时那句 `"OK"`。

### 换类型：一个方法对一个方法

`SquadRunner` 通过少数几个方法调用 `SubAgent`。`Agent` 现在为每一个都准备了 `role*`
对应物，所以这次换类型是**替换**，不是重新设计：

| `SubAgent`（今天） | `Agent`（`885e6a4` 之后） |
|---|---|
| `turn(msg, verb, force) -> std::string` | `runRoleTurn(msg, TurnParams)` → `TurnResult.text` |
| `setResponder` / `Multi` / `Text` | `setRoleResponder` / `Multi` / `Text`（`std::function` 形状相同） |
| `configure(cfg, tools, whitelist, iters, thinking)` | 构造函数 + `setRoleTools(defs, whitelist, iters)` + `setRoleThinking` |
| `registerToolDef(def)` | 放进传给 `setRoleTools` 的那个 vector |
| `seedSharedContext(text)` | `addRoleUserNudge(text)`（它本来就作为一条 user 消息） |
| `setFinishFlagName` / `setSubmitReserve` / `setMaxParallel` | `setRoleFinishFlag` / `setRoleSubmitReserve` / `setRoleMaxParallel` |
| `busy()` / `cancel()` / `messageCount()` / `firstToolName()` | `roleBusy()` / `cancel()` / `roleMessageCount()` / `roleFirstToolName()` |
| `lastNarration()` / `lastIterations()` / `lastWasReport()` / `lastFinishFlag()` | `roleNarration()` / `roleLastIterations()` / `roleLastWasReport()` / `roleLastFinishFlag()` |

有两件不是替换、而是必须新增：

- **每个角色一个 client。** `Agent` 持有 `DeepSeekClient&`，所以由 `SquadRunner`
  为每个角色持有一个 `DeepSeekClient`，把引用交给对应的 `Agent`。
- **角色的 system prompt** 走 `setRoleSystemPrompt`，它往那个 agent 自己的会话里追加一条
  System 消息——正是 `SubAgent` 构造时做的事。

`SquadRunner::setResponder*` 保持签名并在内部转调，这就是那 83 处测试调用点**必须一行不改
就能编译**的原因。如果它们改不动，问题在转调，不在测试。

### 换类型的十二个接触点

已经定位好，下一轮不用再摸一遍：

| 文件 | 位置 | 改法 |
|---|---|---|
| `squad_runner.h` | `class SubAgent;` | `class Agent;` |
| `squad_runner.h` | `std::map<std::string, std::unique_ptr<SubAgent>> agents_` | 换成 `Agent`；另加一个平行的 `map<string, unique_ptr<DeepSeekClient>> clients_`（宿主持有，`Agent` 收引用） |
| `squad_runner.h` | `SubAgent* agentById(...)` | `Agent*` |
| `squad_runner.cpp` | `make_unique<SubAgent>(displayName, prompt)` | 先造 client，再 `make_unique<Agent>(*client, tools)` + `setRoleSystemPrompt` + `setModel` / `setRequestParams` + `setRoleThinking` |
| `squad_runner.cpp` | `sa->configure(cfg, tools, whitelist, iters, thinking)` | `setRoleTools(defs, whitelist, iters)`；配置字段走 `setModel` / `setRequestParams` |
| `squad_runner.cpp` | `->setResponder*`、`->setMaxParallel`、`->setSubmitReserve`、`->setFinishFlagName`、`->registerToolDef`、`->seedSharedContext` | 按替换表换成 `role*` 名字 |
| `squad_runner.cpp` | `for (auto& kv : agents_) kv.second->cancel();` | 映射换成 `Agent` 后不用改 |
| `squad_runner_run.cpp:119` | `if (SubAgent* ag = agentById(act.agent))` | `Agent*` |
| `squad_runner_run.cpp:180`、`:199` | 同上 | `Agent*` |
| `squad_runner_run.cpp:431` | `SubAgent* SquadRunner::agentById(...)` | `Agent*` |
| `squad_runner_run.cpp:437` | `agentStatuses()` 从 `->busy()` / `->lastNarration()` / `->messageCount()` / `->lastIters()` 拼 `squad-only snapshot type` | `roleBusy()` / `roleNarration()` / `roleMessageCount()` / `roleLastIterations()` |
| `squad_runner_run.cpp:465` | `SubAgent* ag = agentById(id); ... ag->turn(msg, verb, force)` | `ag->runRoleTurn(msg, params).text` |

`Agent::runRoleTurn` 已经有三个单测（`tests/unit/test_agent_role.cpp`），所以这次换类型如果
变红，嫌疑不在移植，只在接线。

## 3b：写作用域落在哪

12 号文档 4.3 节：一个角色只能写它这一批分到的文件，而且由**机制**强制，不靠 prompt。

判定点已经存在：`src/core/tool/tool_paths.cpp` 里的 `ToolPaths::resolve(path, wantWrite, out)`
就是产出 `__WORKSPACE_VIOLATION__:` 前缀的地方（`kWorkspaceViolationPrefix`，第 8 行）。所以
作用域只是**在"允许写"之后、返回成功之前**多加一道检查：

- 一个 `thread_local` 槽，形状与 `diff_capture` 的槽完全相同（`decisions.md` 第 9 条）：
  每个工作线程一份，批次开始设置、结束清除；
- `setWriteScope(paths)` / `clearWriteScope()`，配作用域守卫，避免提前 return 把它漏掉；
- 作用域生效时，写范围外的路径返回既有的 `__WORKSPACE_VIOLATION__:` 前缀并列出允许范围
  ——模型读它，与读其他拒绝的方式一致；
- 读永不限制（角色必须先能读才能改）；没有设作用域时行为与今天完全相同，四个基准就是证据。

四条测试直接来自文档：范围内通过、范围外被拒且带标记与范围、读不受影响、两个线程互不可见。

### 3b 已经能强制，但还没被安装——以及为什么

`setWriteScope` / `clearWriteScope` 已经存在并有测试（`test_tool_paths.cpp`），
`ToolPaths::resolve` 在写出范围时会用既有的 `__WORKSPACE_VIOLATION__:` 标记拒绝。缺的是
**谁来调用它**。

`SquadRunner` 负责创建批次，但它不知道**这一批允许写哪些文件**：文件清单存在于派发消息的散文里
（"Files: a.cpp, b.h"），把散文解析成权限，等于让 prompt 自己执法、再加一层壳。而按 action
配一个静态字段又没用——monica 的批次随话题变化。

所以文件清单必须由**派发器**给出，也就是 3a 新增的那块代码。顺序是：

1. **3a**：派发调用携带 `{target, message, files}`，`handleRequestAgent` 收到它们。
2. **3b 接线**：每个派发组外面套一个作用域守卫，在工作线程上 `setWriteScope(files)`，
   组结束时清除。
3. 一条 squad 级测试：worker 写了自己 `files` 之外的文件，拿回那个标记，且标记里列着允许范围。

这就是 3a 要排在 3b 完成之前的原因：没有文件清单，机制无从强制。

## 3c：只读子 Agent —— 它需要的输入

12 号文档 3c：主 Agent 可以派发一个**只读**子 Agent，默认关闭。所需的零件都已经存在，
下面这一样是读者否则得自己推出来的东西。

按每个工具的 `def.name` 实测，注册表里的工具可以干净地分成两类：

| 只读 | 为什么安全 |
|---|---|
| `read_file` | 读本会话可读的路径 |
| `list_dir` | 列出条目名 |
| `file_search` | 按名字找文件 |
| `grep_files` | 搜内容 |
| `web_search` | 走网络，不写本地 |
| `fetch_url` | 走网络，不写本地 |

其余全部排除，其中两个的理由值得写下来：

- `exec_shell` 即使某条命令看起来无害也要排除：它能写用户能写的任何东西，一个握着它的
  "只读"Agent 是句谎话。
- `task_output` 排除，因为子 Agent 没有自己的后台任务；它要读的那张表属于会话。

剩下的（`write_file`、`edit_file`、`md_file`、`format_file`、`update_memory`、
`absorb_report`）是写或删，直接不在白名单里——这正是重点：不在表里的工具根本调不到，而
`runRoleTurn` 已经会拒绝 `roleWhitelist_` 之外的任何名字。

所以 3c 是**装配**，不是新机制：用这份白名单构造一个角色 `Agent`，`depth = 1`、
`mayWrite = false`、不接存储、不接快照，在配置开关后面给主 Agent 注册一个
`dispatch_agents` 一批任务里的一条，返回角色的 `TurnResult.text`。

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
