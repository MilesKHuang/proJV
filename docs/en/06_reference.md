# Reference

## Slash commands (typed in the composer)

| Command | What it does |
|---|---|
| `/` | the command menu, built from what is installed right now |
| `/<squad> <topic>` | run an installed squad; `/<squad>` alone prints its usage |
| `/squad list` | installed squads |
| `/skill` · `/skill <name> [text]` | list skills · inject one into the next turn |
| `/wish <goal>` · `/wish` · `/wish cancel` | start a wish · status · stop (the checklist is kept) |
| `/compress` | compact the history now |
| `/approval` · `/approval clear` | the policy and the remembered commands · forget them |
| `/end_task <id>` · `/end_task all` | stop a background task |
| `/help` | the key list and the commands |
| `/workspace` | the directory the tools are bounded to |

Squads and skills are files: `/squad list` and `/skill` read the folders, so what you see is what
is installed.

## Keys (TUI)

| Key | What it does |
|---|---|
| Enter | send; Shift+Enter newline |
| Esc | stop the running turn (the session is intact) |
| F2 | settings: model, key, approval mode, toolchain paths |
| F3 | new chat (also lists roles) |
| F4 | open a saved session |
| F5 | MCP servers: toggle, restart |
| F6 | theme menu |
| F7 | MCP/test panel · F8 TODO · F9 dock · F10 model |
| Ctrl+D | quit (asks if a turn is running) |

The studio has the same actions on its own keys and buttons; the composer shows them.

## `config.toml`

Written by the settings form only. The fields worth knowing:

| Key | Meaning |
|---|---|
| `api_key`, `base_url`, `model` | where requests go |
| `max_tokens`, `temperature`, `reasoning_effort` | sampling; effort is none/low/high/max |
| `context_window` | 0 = derive from the model |
| `approval_mode` | `strict`, `balanced`, `loose` — how much asks before a destructive command |
| `approval_grants` | exact commands you said "always" to |
| `cpp_compiler_path`, `python_path`, `clang_format_path` | toolchain paths used by the tools |
| `theme` | startup theme, by display name (`"proJV"`, `"Monochrome Dark"`) or by file (`"projv.json"`) |
| `osc_status` | report working/blocked/done to the hosting terminal (OSC 7501) |
| `subagent_fanout`, `subagent_max_parallel` | the read-only helper fan-out and its ceiling |
| `snapshots_max_workspace_gb`, `snapshots_keep_days` | `/undo` capacity and retention |

## Command line

```bash
proJV_tui                       # the TUI
proJV_tui run -p "…" [--jsonl] [--max-turns N] [--session PATH] [--approve always|never]
proJV_tui --help | --version
proJV_studio                    # the window
proJV_studio --demo-chat --screenshot shot.png     # a fixed transcript, no key
proJV_studio --dump-view-model out.json            # the derivation as JSON
proJV_studio --demo-chat --frame-stats --screenshot s.png   # s.png.frame.txt: ms/frame
proJV_tui --bench-frames 300 --bench-out f.json    # fps over a run of frames
```

## Files the program reads and writes

| Path | Read | Written by |
|---|---|---|
| `projv_files/config.toml` | every start | the settings form (F2) |
| `projv_files/prompts/*.md` | on F3 / new chat | you; seeded on first run |
| `projv_files/skills/<n>/SKILL.md` | on `/skill` and by match | you |
| `projv_files/squads/<n>/` | on run | you |
| `projv_files/mcp.json` | before every turn | you |
| `projv_files/memory.md` | every turn | the model, through `update_memory` |
| `projv_files/sessions/*.db` | on open | the runtime |
| `projv_files/logs/*.log` | — | the runtime (7 days kept) |

## Builtin tools

File: `read_file`, `write_file`, `edit_file`, `md_file`, `format_file`, `list_dir`, `file_search`,
`grep_files`. Run: `exec_shell`, `task_output`. Web: `web_search`, `fetch_url`. Agent:
`dispatch_agents`, `run_squad`, `view_image`, `update_todo`, `update_memory`, `wish_decide`,
`wish_block`. Plus every `pytool/` and every MCP server you enabled.

The set a request carries is decided per turn, and the model is told exactly that set in its
capability block — a tool that is not there is not described.

## Environment variables

| Variable | Effect |
|---|---|
| `PROJV_NO_OSC=1` | never emit OSC 7501, even if `osc_status` is on |
| `PROJV_LOG_LEVEL` | loguru verbosity for the file sink (Release defaults to WARNING) |
