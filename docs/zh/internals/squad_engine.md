# 内部机制：squad 引擎

squad 是跑在一队 agent 上的 JSON 程序。引擎（`core/agent/squad_runner*.cpp`）逐轮解释它；引擎不碰
界面，界面也不直接碰角色。

## 1. 三类文件，各自负责什么

```
projv_files/squads/<名>/config.json     程序本体：agents、tools、轮次、停止规则、收敛步骤
projv_files/squads/<名>/<角色>.md       每个角色一份提示词 —— 角色的全部指令
projv_files/squads/<名>/tools/*.json    角色汇报用的 VERB
```

有 `config.json` 的文件夹是 squad，有 `SKILL.md` 的是 skill，两者不会撞。

## 2. 一次运行怎么装载

`SquadRunner::run(name, topic)`：

1. 解析 `config.json`（`SquadConfig::loadFromJson`）—— 未知键是**警告**，不是失败；
2. 把 `max_parallel`、`max_fanout` 夹到全局上限（`subagent_max_parallel`），只降不拒；
3. `loadAgents()` —— 每个角色一个 agent，由工厂建，带自己的表和边界：

   | 部分 | 来源 |
   |---|---|
   | kind | 调度者是 `Supervisor`，其余 `Worker`（决定权限行） |
   | 可调用的工具 | 名册里的 verb + squad 的 `tools` 白名单 |
   | 文件边界 | 会话的 `ToolPaths`；A 路径重建时用 worker 自己的 |
   | 进程 runner | 调用方提供工具构造函数时，worker 自己一个（`ownsProcess`） |

4. 轮次：`round_steps`（带 `when` 条件）执行，每个 action 是一个角色说话。

## 3. 两条工具来源（A/B）—— 调用方真正要做的那个选择

| | A 路径（默认） | B 路径 |
|---|---|---|
| 调用方 | 调 `setChildTools(builder, paths)` | 只给一个 `ToolRegistry*` |
| worker 的表 | 在**它自己的边界**上重建，用它自己的 runner | 转发调用方的表 |
| 结果 | worker **不继承**宿主的自定义工具 | 继承 |
| 谁用 | 应用（`SessionRuntime`） | 只提供一张表的宿主，`example/10_squad.cpp` |

两条都被支持，都不是意外：A 让一条车道的工具留在那条车道里；B 是只有一张表的库用户期待的。

## 4. 轮次、投票、以及何时结束

| 规则 | 含义 |
|---|---|
| `max_rounds` | 硬上限 |
| `when`（`round==1`、`round>1`） | 该轮跑哪些步骤 |
| `converge: all_agree` | 投票一致就停 |
| `stop_when.slot == value` | 文本槽等于某值就停 |
| `stop_when.flag`（`{"flag": "finish"}`） | 某次 verb 调用把这个布尔置真就停 —— 报告可以搭同一次调用回来 |
| `on_converge` | 必须产出交付物的步骤；只回 "DONE" 会重试一次 |
| **撞墙的一轮** | 至少一个动作跑过，且**全部**报错（`roundIsWalled`）—— 停，因为再试十次只会让日志更长 |

即使模型什么都没说，引擎每轮也会留一行：沉默的一轮是用户必须看见的事实，否则十轮看起来像一轮。

## 5. 输出去了哪里

每一段叙述、投票、文档都以 `SquadEvent`（role + kind + text）到达，**同时**作为带 `squad_run_id`
的 assistant 消息落库，所以重开会话时这场辩论会折回一个块里。最终文档是最后一个 `document` 事件；
需要文本的调用方用 `lastDoc()` —— 聊天记录不是数据通道。

## 6. 改它

| 你想 | 从哪开始 | 钉住它的测试 |
|---|---|---|
| 加一条停止规则 | `SquadRunner::stopRule`、`stopWhenMatches` | `test_squad_rounds` |
| 派发（角色叫另一个角色） | `handleRequestAgent`、深度规则 | `test_squad_parallel` |
| 交付物判定 | `isTrivialDeliverable`、`on_converge` | `test_squad_deliverable` |
| 工具继承 | `setChildTools` / 转发分支 | `test_sdk_tool_paths`、`test_squad_boundary` |
| 写 squad（不是改代码） | `projv_files/squads/_authoring/squad-authoring.md`（随程序发布） | — |

**改引擎之前先写一个 squad**：随包发布的五个覆盖了圆桌、调研蜂群、专家投票、开发/测试对和整理，
而那份编写指南就是你的 squad 实际运行的那一版。
