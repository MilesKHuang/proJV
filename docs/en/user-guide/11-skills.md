# 11 - Skills (prompt injection)

> [中文](../../zh/user-guide/11-skills.md) | **English**

> After this page you know what a skill is, how to load one, and where the model
> finds it again after the conversation has been compacted.

A **squad** runs other agents. A **skill** does nothing by itself: it is a page of
instructions that enters the conversation when you ask for it. This repository keeps
the two words apart on purpose, and so should you.

## The shape

```
projv_files/skills/<name>/
  SKILL.md          frontmatter (name + description) and the instructions
  scripts/          optional, run by the model when the instructions say so
```

`SKILL.md` opens with two fields between `---` lines:

```
---
name: easyeda-eprj3
description: Create, edit and verify EasyEDA Pro .eprj3 projects.
---

...the instructions...
```

The folder name may differ from `name`: `easyeda-eprj3-skill-main/` holds
`name: easyeda-eprj3`, and `/skill` takes the `name`.

## Loading one

```
/skill                     list what is installed, one line each
/skill <name>              load it and run a turn (the model says what it is for)
/skill <name> <your words> load it and run the turn with your words
```

Both forms inject the body once and run a turn. There is no automatic matching: a
skill never enters the conversation unless you ask, so nothing happens behind your
back.

## What stays after the turn

The body enters the conversation once. What survives is a line rebuilt on every
turn from what this session has loaded:

```
[Skills] active:
- easyeda-eprj3 (projv_files/skills/easyeda-eprj3-skill-main/SKILL.md)
Re-read that file before relying on its details.
```

That line is not stored in the conversation, which is why compaction cannot take it
away: after a `/compress` the model still knows the skill was used and where the
file lives, and reads it again when it needs the detail.

## Skills versus squads versus roles

| | role | skill | squad |
|---|---|---|---|
| What it is | a whole-session persona | a page of instructions | several agents that run |
| Where | `projv_files/prompts/` | `projv_files/skills/<name>/SKILL.md` | `projv_files/squads/<name>/` |
| Loaded | at session start | when you call `/skill` | when you call `/<name>` |
| Cost | always in the prompt | one body, once | its own model turns |

Next -> [12 MCP](10-mcp.md) | Run several agents -> [06 squads](06-squads.md) | Write one -> [09 authoring a squad](09-squads-authoring.md)
