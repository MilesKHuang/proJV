# 深入：一个回合从头到尾怎么走

想知道某件事**什么时候**发生（而不只是"在哪"）的时候看这页。代码是事实来源；这页讲顺序，以及这个顺序
为什么是这样。

## 1. 两个循环，不是一个

```
Engine::runTurnLoop          外层：关于一个"会话" —— 这段对话还要不要继续？
  └─ Agent::run             内层：关于一次"请求" —— 还有工具调用要服务吗？
       runTurnLoop(params, policy)     九个步骤，一次交换
```

它们回答的是不同问题，不能合并：

| 循环 | 问题 | 什么时候结束 |
|---|---|---|
| 内层（`Agent::runTurnLoop`） | 模型还要调工具吗？ | 模型不再调工具、到了迭代上限、或者撞墙 |
| 外层（`Engine::runTurnLoop`） | 还有别的理由再来一轮吗？ | 驱动链说停 |

## 2. 外层循环的顺序

`Engine::doWork()` 干一件事；`runTurnLoop()` 在驱动说"继续"的时候重复它。每一轮都从**回合边界**开始
—— 这是唯一允许改工具表、能力清单、记忆块的地方（回合线程正拿它们拼请求）：

1. 应用被推迟的工具重载（比如回合进行中保存了配置）
2. 同步 MCP 工具，然后 `refreshCapabilitiesBlock()`
3. `refreshMemoryBlock()`
4. `Agent::newTurn()` —— 清取消标记、标题标记、每回合的计数
5. 发 `TurnStart`、`Agent::run()`、发 `TurnEnd`（原因：idle / error / cancelled）
6. **驱动链**，顺序固定（`engine_turn_chain.cpp`，顺序来自枚举，不来自谁先注册）：

| 驱动 | 什么时候触发 | 决定 |
|---|---|---|
| Image | `pendingImages_` —— 模型调了 `view_image` | 塞一条合成用户消息，Continue |
| Squad | `pendingSquad_` —— `run_squad` 或手打的 `/<squad>` | 阻塞跑完、加个 nudge、Continue |
| Task | 后台任务结束了（`taskReport_`） | 汇报，Continue |
| Queue | 队列里有用户的话 | BreakToQueue —— 交给调用方消化 |
| Wish | wish 还活着 | nudge 或收尾，Continue / Stop |

`TurnDriver` 的顺序是类型的属性，不是注册顺序：加第六种理由 = 表里加一行 + 一个 `drive*` 方法，循环本身
不用动。

## 3. 内层循环的九步

`agent_loop.cpp` 的 `runTurnLoop(params, policy)`。`policy` 是数据（`TurnPolicy`）：角色回合和主回合跑
的是同一个函数。

| 步 | 发生什么 | 为什么在这儿 |
|---|---|---|
| 1 | 回合快照、一次性 nudge、`/compress` 请求 | 插件；角色回合把 `plugins` 关掉 |
| 2 | `buildTurnRequest` → `ChatRequest` | 前缀（P0/P1/P2/P3）、工具、采样参数 |
| 3 | **发送闸门**（`ensureRequestFits`） | 90% 注入一次检查点协议；95% 压缩，而且 95% 就是上限 —— 超了**不发** |
| 4 | `exchangeOnce` → 流（或脚本化的假回复） | 请求离开进程的唯一地方 |
| 5 | 恢复：400（修补配对）/ 413（丢图、压缩）/ 其他 = 失败 | 畸形请求是我们自己的 bug；体积被拒还有救 |
| 6 | 记录：正文、工具调用、用量 | 在任何人读它们之前 |
| 7 | 执行工具（审批 → 注册表 → 结果），一轮 | `assistant(tool_calls)` → `tool` 的配对不对断 |
| 8 | 决定：再来一轮，还是结束 | `turnEndRequested`、连续失败判定 |
| 9 | 回合收尾：状态回 Idle、快照结束 | 回合都结束了，读者不该还看到"正在工作" |

发送闸门是写死在循环里的，不是可空的钩子：跑 90 轮的角色也有上下文。

## 4. 两个循环在哪里接上

外层 `runTurnLoop` 调 `Agent::run()`；`Agent::run()` 就是 `runTurnLoop(params, policy)`，只是
`reportProtocol=false`。角色的报告回合是同一个调用换一个 policy —— 所以不存在"第二个循环需要同步"这回事。

## 5. 要改这里，按这个顺序读

1. `projv_harness/core/runtime/engine_turn_chain.cpp` —— 那条链和五个 `drive*`
2. `projv_harness/core/agent/agent_loop.cpp` —— 那九步
3. `projv_harness/core/agent/agent_types.h` —— `TurnPolicy`、`TurnParams`、`TurnEnd`
4. `tests/unit/test_turn_driver.cpp`、`test_turn_params.cpp`、`test_turn_end.cpp` —— 被钉住的部分

行为门禁是 `tests/baseline/run.py`：这个循环决定请求里发出去的字节，所以动它会推动
`request_shape.jsonl` 或 `event_stream.jsonl` —— 要么故意推动，要么一个字节都别动。
