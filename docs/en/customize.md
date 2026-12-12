# Change its behaviour: the `projv_files/` manual

Everything the program can be told to do differently is a file here. No plugin, no rebuild: edit
the file, and the next turn sees it (exceptions are named in the table).

| Path | What it is | Takes effect |
|---|---|---|
| `prompts/assistant.md` | the role prompt — the model's standing instructions | F3 / new chat |
| `prompts/*.md` | more roles; F3 lists them, `compactor.md` is `/compress`'s prompt | F3 |
| `skills/<name>/SKILL.md` | a how-to for one job, injected only when you ask: `/skill <name>` | next `/skill` |
| `squads/<name>/config.json` | a multi-role workflow; `/<name> <topic>` runs it | next run |
| `theme/*.json` | colours; the theme menu reads every file | restart |
| `pytool/<name>/` | a python tool (`tool.json` + `main.py`) the model may call | F2 save or restart |
| `mcp.json` | external MCP servers (`{"servers": [...]}`), each with a description | before the next turn |
| `memory.md` | cross-session memory the model maintains through `update_memory` | every turn |
| `sessions/*.db`, `logs/` | history and logs — read-only to the agent, never shipped | — |

Two more places that are not under `projv_files/`:

- **`AGENTS.md` in the workspace** — project instructions, injected into every request as
  `[PROJECT]`. This is where "how this repository works" belongs.
- **the `skill`** — a folder with a `SKILL.md` is a skill, a folder with a `config.json` is a
  squad; the two never collide.

## Recipe: teach it a house rule (cheap, always on)

Create `AGENTS.md` in the directory you launch from:

```markdown
# This project
- Build: `cmake --build build --config Release`
- Tests must pass before you commit; never commit `build/`.
- Answer in Chinese, code in English.
```

It rides on every request, so keep it short (a page). For anything longer, use a skill.

## Recipe: package a manual the model can look up

A skill is *loaded on demand*, which is exactly what a long document wants: it costs nothing
until it is asked for.

```
projv_files/skills/release-notes/SKILL.md
```

```markdown
---
name: release-notes
description: How this team writes a release note. Use when asked for release notes, a changelog
  or a version summary.
---

1. One heading per user-visible change; no internal refactors.
2. Each entry: what changed, why it matters, what the user must do.
3. Breaking changes first, in their own section.
```

Then `/skill release-notes` injects the body for the coming turn, or the model picks it by its
description when the request matches. **This is the cheapest way to lower understanding cost:**
copy the sections you care about out of these pages into a `SKILL.md` and the model reads the
same text a human does.

## Recipe: a squad of your own

```
projv_files/squads/review/config.json      # agents, rounds, verbs
projv_files/squads/review/<agent>.md       # one prompt file per role
projv_files/squads/review/tools/*.json     # the verbs the roles call to report
```

`/<squad> <topic>` (or the `run_squad` tool) runs it. The full schema, four runnable examples and
a pre-flight checklist are in `projv_files/squads/_authoring/squad-authoring.md` — shipped with
the program, so it is the version your squads actually run under.

## Recipe: a python tool

```
projv_files/pytool/my_tool/tool.json   {"name","description","parameters":[...]}
projv_files/pytool/my_tool/main.py     reads JSON args on stdin, prints the result
```

Registered at startup, callable like any builtin. It runs in the workspace's python; the model's
arguments arrive on stdin as JSON.

## Recipe: an MCP server

`projv_files/mcp.json`:

```json
{"servers": [{"name": "fs", "description": "Read files in one folder",
              "command": "npx", "args": ["-y", "@modelcontextprotocol/server-filesystem", "."],
              "trusted": true, "enabled": true}]}
```

`trusted` and `enabled` are the two switches; a `false` in either means the process is never
started. The description is what the model is told the server is for — write it as a sentence a
newcomer would understand.

## What not to edit

`sessions/` and `logs/` are the program's own history; the agent may read them and never writes
them. `config.toml` is written by the settings form (F2) and by nothing else.
