# 06 - Squad 编排

> [English](../../en/user-guide/06-squads.md) | **中文**

> 读完这页你能：跑一个多 Agent 编排、看懂侧边栏、自己写一个编排目录。

## 编排是什么

编排是**数据**，不是代码。放进 `projv_files/squads/` 就能跑，不用重新编译。

```
projv_files/squads/monica/
├── config.json        角色、轮次、收敛规则
├── supervisor.md      每个角色一份系统提示词
├── worker.md
└── tools/emit.json    角色可调用的动作工具
```

## 怎么跑

```
/skill list                # 看装了哪些
/monica D:\ws\myproject    # 用 monica 处理一个项目
/bigbang 加一层 tile 缓存   # 三方圆桌辩论 -> 一份执行文档
```

编排名就是命令名。`Esc` 停止。

## 示例编排

### bigbang

三个角色就一个议题辩论，全部同意后产出一份方案文档。思考模式保持开启 —— 辩论
本身就是产品。

题材不必是软件：规则里的「文件路径 / 类 / 接口」按「部件 / 步骤 / 材料 / 人」来读，
所以开店方案、课程大纲也能吃到同样的三个审阅者。编排自带联网，文档开头先给五行
白话，再进细节。产出 `docs/reports/bigbang-<slug>.md`。

### monica

面向 50~200 文件仓库的项目整理：

1. **supervisor** 先看目录树，按耦合关系切成 6~10 个文件一批，在**同一条回复里**
   把多批同时派出去；
2. **worker_1 ~ worker_10** 并行处理各自的文件：格式化、全角转 ASCII、中文注释
   译成英文，以及只读的死代码审查；
3. supervisor 核对每份汇报，失败的补派，最后写一份汇总报告。

死代码只报告、不删除。worker 没有 shell，格式化走 `format_file`（装了
clang-format 就用真格式化，没装就退化成空白清理）。

### SOP pipeline：avenger -> steve -> musk

三个编排串成一条商业化落地流水线，也正好演示编排编排的两种方式：

1. **avenger** —— 任意题材的调研。Stark 是唯一 driver。第 1 轮只派 `research_aud`
   做摸底：把领域本身学一遍，产出一张知识地图（术语表、关键问题、每条线该找的**信源
   类型**、以及 web 搜不到的本地未知项）。第 2 轮再派 市场 / 用户 / 开源生态 三条线，
   加上地图论证过的可选线（技术 / 合规 / 商业模式 / 生态），之后对抗性审阅每份报告，
   最后在携带最终文档的那次调用上设 `finish` 收口。产出 `docs/reports/avenger-<slug>.md`，开头 3-5 行白话。每条线报告给
   每个事实挂编号（`[MKT-01]`、`[USR-01]`……）并在末尾附 `## Sources` 段；合并后的地图
   保留这些编号，末尾给出 `## 参考文献`，每个数字都能追到一个 URL 和取用日期。
2. **steve** —— 产品设计。**没有 driver**：七个角色全写进剧本（4 设计师 -> PM ->
   QA -> 全体投票），由**引擎**编排。`converge=all_agree` 让"全员同意"由引擎数票
   决定而不是嘴上说；一条异议就把方案退回 PM 修订。产出 `docs/reports/steve_<slug>.md`。
3. **musk** —— 执行。Musk 带着每任务一句 DoD 驱动 dev x test 结对，凭引用出的证据
   裁决，同一任务退回超过三次就升级。产出 `docs/reports/musk_<slug>.md`。

    /avenger 小商家电子发票归档工具
    /steve   小商家电子发票归档工具
    /musk    按 docs\reports\steve_e-invoice-archiving.md 在 D:\ws\sop-test 里做

选型口诀：阵容固定、要机械全票 -> 引擎编排（steve、bigbang）；阵容要临场定 ->
一个 driver（monica、avenger、musk）。

## 活动区

编排运行时，标题栏下面有一条活动区，列出每个角色：实时图标 + 它最后说的一行。
活动区会自动换行，120 列终端一行三个角色，窄终端一行两个；空闲时保留一行
「(no active agents)」，聊天区顶部不会跳动。后台任务不在这里 —— 它们留在右侧
Dock，和 TODO 列表放一起。worker 会同时亮起来，这就是「并发派活真的生效了」的
可视证据。

## 自己写一个

用一句话让 agent 写，或者自己看随包文档：

```
> 给我写一个审查 PR diff 的编排
```

写作指南随二进制一起发在 `projv_files/squads/_authoring/skill-authoring.md`。
那个目录里没有 `config.json`，所以它只是 agent 能读的文档，不会被当成可运行的编排。
也可以直接复制 `projv_files/squads/monica/` 改。

编排就是文件，而 `projv_files/squads/` 对 agent 是**可写**的（与 workspace 同级权限）。
由此有两点需要知道：

- 编排只能用自己 `config.json` 里 `tools` 列出的工具。要改文件就得把
  `write_file` / `edit_file` 写进那份清单，引擎不会替你放宽。
- 清单里带 `exec_shell` 的编排等于拥有你 shell 的全部能力。装第三方编排前先读它的
  `config.json`，中途不会有任何确认框。
- 编排写文件不进 diff 气泡（那个视图只属于主 agent），改完用 `git status` /
  `git diff` 复核。

内置的编排生成器已经删掉了（v0.8.0 移除 `skill_maker`）。如果
`projv_files/squads/skill_maker/` 还在，可以直接删掉。

几个要点：

- `tools` 是**编排级**的，所有角色看到同一套能力工具；
- 只有出现在 `round_steps` / `on_converge` 里的角色可以派活（`request_agent`），
  普通 worker 拿不到这个工具；
- 配置里写了非法值会明确报错，写了未知键会在聊天里以警告提示。

---

下一篇 -> [07 pytool](07-pytool.md) | 想自己设计流程 -> [09 编写 squad](09-squads-authoring.md) | 想看引擎 -> [模块地图](../dev-guide/module-map.md)
