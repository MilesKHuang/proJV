# 03 · 改它的行为：`projv_files/` 手册

所有能被改变的行为都在这儿。没有插件、不用重编：改文件，下一回合就生效（例外看"何时生效"那一列）。

| 路径 | 是什么 | 何时生效 |
|---|---|---|
| `prompts/assistant.md` | 角色提示词 —— 模型的常驻指令 | F3 / 新会话 |
| `prompts/*.md` | 更多角色；F3 会列出来，`compactor.md` 是 `/compress` 的提示词 | F3 |
| `skills/<名字>/SKILL.md` | 一件事怎么做，只在你要的时候注入：`/skill <名字>` | 下一个 `/skill` |
| `squads/<名字>/config.json` | 多角色流程；`/<名字> <主题>` 运行它 | 下一次运行 |
| `theme/*.json` | 颜色；主题菜单会读每一个文件 | 重启 |
| `pytool/<名字>/` | python 工具（`tool.json` + `main.py`），模型可以调 | F2 保存或重启 |
| `mcp.json` | 外部 MCP 服务器（`{"servers": [...]}`），每个都要有描述 | 下一回合前 |
| `memory.md` | 跨会话记忆，模型通过 `update_memory` 自己维护 | 每回合 |
| `sessions/*.db`、`logs/` | 历史和日志 —— agent 只能读，从不随包发布 | — |

另外两个位置不在 `projv_files/` 下：

- **工作区的 `AGENTS.md`** —— 项目说明，作为 `[PROJECT]` 注入每个请求。"这个仓库怎么运作"就该写这儿。
- **skill 和 squad 的区别** —— 有 `SKILL.md` 的文件夹是 skill，有 `config.json` 的是 squad，两者永远不会撞。

## 做法一：教它一条团队规矩（便宜，而且一直在）

在启动目录建个 `AGENTS.md`：

```markdown
# 本项目
- 编译：`cmake --build build --config Release`
- 提交前测试必须过；不要提交 `build/`。
- 回答用中文，代码用英文。
```

它每个请求都跟着走，所以别写长（一页以内）。更长的东西做成 skill。

## 做法二：做一份模型能自己查的说明书

skill 是**按需加载**的，正适合一份长文档：没人问的时候一分钱不花。

```
projv_files/skills/release-notes/SKILL.md
```

```markdown
---
name: release-notes
description: 本团队怎么写发布说明。当被要求写发布说明、changelog 或版本总结时使用。
---

1. 用户看得到的改动一条一个小标题；内部重构不写。
2. 每条写：改了什么、为什么重要、用户需要做什么。
3. 破坏性变更放最前面，单独一节。
```

之后 `/skill release-notes` 就把它注入下一回合；请求对得上时，模型也会按 description 自己挑。**这是
降低理解成本最便宜的一招**：把你在意的段落从文档里抄进一个 `SKILL.md`，模型读的和人读的是同一段字。

## 做法三：写一个自己的 squad

```
projv_files/squads/review/config.json      # 角色、轮次、verb
projv_files/squads/review/<角色>.md        # 每个角色一份提示词
projv_files/squads/review/tools/*.json     # 角色汇报用的 verb
```

`/<squad> <主题>`（或者 `run_squad` 工具）就能跑。完整的 schema、四个能跑的例子、起飞前清单，都在
`projv_files/squads/_authoring/squad-authoring.md` —— 那份随程序发布，所以你看到的就是你的 squad
实际运行的那一版。

## 做法四：加一个 python 工具

```
projv_files/pytool/my_tool/tool.json   {"name","description","parameters":[...]}
projv_files/pytool/my_tool/main.py     stdin 读 JSON 参数，打印结果
```

启动时注册，和内建工具一样能调；用的是工作区的 python，模型给的参数以 JSON 从 stdin 进来。

## 做法五：接一个 MCP 服务器

`projv_files/mcp.json`：

```json
{"servers": [{"name": "fs", "description": "读某个文件夹里的文件",
              "command": "npx", "args": ["-y", "@modelcontextprotocol/server-filesystem", "."],
              "trusted": true, "enabled": true}]}
```

`trusted` 和 `enabled` 是两道开关，任一是 `false` 就永远不起进程。description 是模型看到的"这服务器
能干嘛" —— 写成新人能看懂的一句话。

## 别手改的

`sessions/` 和 `logs/` 是程序自己的历史：agent 能读，但从不写。`config.toml` 只由设置表单（F2）写。
