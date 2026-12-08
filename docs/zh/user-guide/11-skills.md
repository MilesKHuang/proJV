# 11 - Skill（提示词注入）

> [English](../../en/user-guide/11-skills.md) | **中文**

> 读完这页你知道 skill 是什么、怎么加载一个，以及压缩之后模型去哪儿找它。

**squad 会驱动别的 agent。skill 自己什么都不做**：它是一页说明，你点名时才进入对话。
仓库里这两个词是分开的，写文档时也请分开。

## 形态

```
projv_files/skills/<name>/
  SKILL.md          前置字段（name + description）加正文
  scripts/          可选，正文让它跑时才跑
```

`SKILL.md` 开头是 `---` 之间的两个字段：

```
---
name: easyeda-eprj3
description: Create, edit and verify EasyEDA Pro .eprj3 projects.
---

……正文说明……
```

目录名可以和 `name` 不一样：`easyeda-eprj3-skill-main/` 里写的是
`name: easyeda-eprj3`，`/skill` 收的是 `name`。

## 怎么加载

```
/skill                     列出已安装的，一行一个
/skill <name>              加载并跑一轮（模型会先说它做什么）
/skill <name> <你的话>      加载并用你的话跑一轮
```

两种写法都是：正文注入一次，然后真跑一轮。**没有自动匹配**——你不点名，它就
不会进对话，不会有你看不见的动作。

## 一轮之后留下什么

正文只进一次。留下的是每轮重新拼出来的一行：

```
[Skills] active:
- easyeda-eprj3 (projv_files/skills/easyeda-eprj3-skill-main/SKILL.md)
Re-read that file before relying on its details.
```

这行**不存进对话历史**，所以压缩带不走它：`/compress` 之后模型仍知道用过哪个
skill、文件在哪，需要细节时回去读。

## skill / squad / role 的分工

| | role | skill | squad |
|---|---|---|---|
| 是什么 | 整场会话的人设 | 一页说明 | 一组会自己跑的 agent |
| 位置 | `projv_files/prompts/` | `projv_files/skills/<name>/SKILL.md` | `projv_files/squads/<name>/` |
| 何时进入 | 会话开始 | 你打 `/skill` | 你打 `/<name>` |
| 开销 | 常驻提示词 | 一次正文 | 它自己的多轮模型调用 |

下一篇 -> [10 MCP](10-mcp.md) | 想跑多个 agent -> [06 squad 编排](06-squads.md) | 想写一个 -> [09 编写 squad](09-squads-authoring.md)
