# 05 - Daily use

> After this page you can manage sessions, watch the TODO panel and re-theme
> the app.

## Sessions

Every conversation is a SQLite database in `projv_files/sessions/`, written as
you type.

| Action | How |
|-------|-----|
| new chat | `F3` |
| open an old one | `F4` (picker) |
| clear the current one | `/clear` |
| shrink a long one | `/compress` - summarises early messages and keeps recent ones |

Sessions survive crashes: pages are checkpointed, and a `recovery.db` is used
when a write was interrupted.

## AGENTS.md

Put an `AGENTS.md` in the **workspace root** and proJV reads it into every new
conversation, wrapped in `[AGENTS.MD] ... [END AGENTS.MD]`. It is the place for
what you cannot infer from the code: build and test commands, house rules,
things the agent must never touch.

- Only the root file is read: sub-directories are not scanned, and there is no
  `CLAUDE.md` fallback.
- Editing it takes effect in the **next** conversation (`F3`) or after `/clear`,
  because the block is written into the session at its start.
- The content is capped at 8 KiB. A longer file is cut, and the cut states both
  byte counts and tells the model to read the rest with `read_file` -- a silent
  truncation would read as "that is the whole file".
- The workspace tree above it is capped at 600 characters for the same reason: it
  is a hint, and `list_dir` is one call away.
- Skills do not receive it: their role prompts are already mandatory reading, and
  ten concurrent workers would each pay for another copy.

## TODO panel

```text
update_todo(action="init" | "update" | "done", tasks="1. ...", brief="...")
```

The panel docks on the right (`F9` toggles it). When a task finishes it records
a one-line brief, so the panel doubles as a log of what the agent actually did.
Long entries soft-wrap; nothing is clipped.

## Themes

- `F6` switches theme.
- `F7` opens the visual editor: every colour is editable with a live preview,
  and themes import/export as JSON.
- 2 built-in (`Obsidian`, `Light`) + 6 files in `projv_files/theme/`
  (`artism_warm`, `cyber_punk`, `forest`, `vibrant_focus`, `colorblind_safe`,
  `monochrome_dark`).
- Your choice is saved to `config.toml` and restored on the next launch.

## Status bar

Shows model, role, token counts, a cost estimate (from `[model_prices]` in
`config.toml`) and context pressure. When pressure gets high, proJV compacts
using the `compactor` prompt.

Context is handled in two steps, and both are checked right before a request is
sent:

- at 90% of the input budget the model is asked to write its state to
  `doc/checkpoint.md` (what is done, the decisions already taken, the open
  problems, the single next step) and then carry on -- nothing is compacted yet;
- at 95% the older turns are summarised with the `compactor` prompt. 95% is also
  the send ceiling: a request still over it after compacting is not sent, and the
  turn says so instead of gambling on an HTTP 400.

Older messages are dropped only once a summary covers them, and the drop leaves a
visible `[compacted: ...]` line in the conversation. The warning appears once per
crossing, not once per turn.

## Dragging the window

In the studio, the left column's right edge, the dock's left edge and the divider
between Sessions and Files are all draggable; the cursor changes to a two-headed
arrow over them. Double-click a handle to go back to its default. The three sizes
are not saved: a restart starts from the defaults.

## Diff bubbles

`write_file`, `edit_file`, `md_file` and `format_file` show what they changed: a
`Diff` block appears under the tool call. When the chat column is at least 100
cells wide it is a two-column patch - old line numbers and text on the left, new
ones on the right, a changed line paired with its replacement on the same row.
Narrower terminals get the single-column unified diff (`+` added, `-` removed,
`@` hunk header).

- At most 40 rows per block; the full patch stays in the session database.
- Unchanged context is 2 lines per side, so a screen holds more than one hunk.
- `format_file` on an already-formatted file shows no block at all.
- The `F9` TODO dock takes 36 cells; with it open the chat column may drop below
  the split threshold and the diff falls back to one column.
- The diff is display-only. It is stored with the tool row, so `F4` replays it,
  but it is never sent to the model and costs no tokens.

## Reading the screen

| Element | Meaning |
|---------|---------|
| spinner + "Thinking..." | request in flight |
| collapsed reasoning line | press `F8` for the full thinking chain |
| `[Role]` bubbles | multi-agent skill output |
| `── Diff ──` block | what the last file write changed |
| agent sidebar | per-role status, message count and live activity |

## Long-term memory

`projv_files/memory.md` is the one file that survives conversations, workspaces
and projects. It holds three sections and nothing else:

```markdown
# Memory

## Profile
- how you work: language, timezone, stack, style, long-term direction

## Doing
- one line of recent progress per day or per project

## Achievement
- results you accepted, that can be verified
```

- The model maintains it with `update_memory(section, action, text)`: `append` adds
  one line, `replace` rewrites a whole section (that is how it tidies).
- Hard limits, so it cannot grow into a second copy of the codebase: 4 KiB total,
  120 characters per item, 10 profile / 7 doing / 10 achievement items. Over a
  limit the **oldest** entry goes, and the injected block says so.
- What must never go in: architecture, directory trees, file lists, class or
  function names, code, logs, config bodies. That is what `AGENTS.md` and
  `[PROJECT]` are for, and repeating it makes the file useless in a month.
- It is injected once per turn as a `[MEMORY]` system block, right after the
  capability map. It is not written into the session database, so it costs no
  history and `/clear` does **not** clear it -- `F3` starts a new conversation
  with the same memory.
- A fresh install has an empty memory and sends nothing; the block appears the
  first time something is stored.

## Session titles

The first request of a conversation also asks DeepSeek for a short title
(`"title": {"enabled": true}`). It is stored in the session database
(`session_meta`), and `F4` / Open show it instead of the file name.

- Asked **once** per conversation, and only while that session has no title yet:
  reopening an old session tomorrow never asks again.
- The file name never changes: `session_<timestamp>.db` is the identity, the
  title is a label.
- No title came back (the first answer was a tool call, or the server refused)?
  The first user message is used, cut to 24 characters -- so an older or unlucky
  session still reads as something you recognise.
- That one request is also the only one where the provider picks the sampling
  settings itself (it ignores `temperature` and parallel tool calls there) and
  may wait up to five seconds for the title. The title itself is not billed.

## The daily pane (studio)

The studio opens on it: a **Daily** card sits above `Sessions` in the left column,
and sessions start at zero until you press `+ New`. Its conversation, its database
and its folder are its own.

```text
projv_files/daily/
  prompt.md          its role (no shell: nobody is there to approve one)
  routine.json       what runs, when, and what it writes
  routine/*.md       optional longer instructions per period
  state.json         when each task last ran (written by proJV)
  db/YYYY-MM-DD.db   one conversation per day, the last 7 kept
  reports/           daily/ weekly/ monthly/ yearly/
```

`routine.json` is a list of tasks:

| Field | Meaning |
|---|---|
| `id` | name used in the report of what ran |
| `period` | `daily` / `weekly` / `monthly` / `yearly` |
| `at` | local time, `"HH:MM"` |
| `weekday` | weekly only: 0 = Sunday .. 6 = Saturday |
| `day`, `month` | monthly / yearly anchor |
| `prompt` | the intent handed to the model |
| `instructions` | optional file, relative to `projv_files/daily/` |
| `output` | report path, relative to `projv_files/daily/`; `{date}` `{week}` `{month}` `{year}` are expanded |
| `format` | the structure the report must have |
| `absorb` | `daily`/`weekly`/`monthly`: which child reports this report covers (a weekly brief reads its own week's dailies, not every daily ever written). The driver lists them in the message; it deletes nothing |
| `cleanup` | `llm` (default) / `keep`: who removes the children once the parent is written. `llm` means the pane calls `absorb_report`; `keep` means they are read and left in place |
| `covers` | `current` (default) / `previous`: which period the report is about. `previous` is what a monthly report at `day: 1` means - the month that just ended - for both its window and its `{month}` / `{year}` placeholders |

- The slot is the current period's, and a missed slot is **not** caught up: a
  brief you slept through is history, not a backlog.
- The children are deleted by the model, in the same run that wrote the parent, and
  only through `absorb_report`. That tool refuses every path outside
  `daily/reports/`, refuses a parent that is missing or empty, and checks every
  child before removing the first one - so a run that failed keeps its sources, and
  nothing else in the folder can be touched. A `prompt.md` you wrote yourself may
  not list the tool: the pane then keeps the children and says so in its transcript.
- `covers: "previous"` is what makes a monthly or yearly report add up: without it,
  a task anchored at `day: 1`, `09:00` reads the month that started hours ago.
- The pane is never closed and never asks you a question. It has no shell for
  exactly that reason.
- `projv_files/daily/` is invisible to your normal conversations: reading or
  writing it from any other session is refused, and its path is not even named
  in the environment block.

## Closing the window

- On Windows, closing the window hides it to the notification area: the daily
  pane keeps running, and the tray icon brings the window back. `Exit` in the
  tray menu (or Quit in the app) really quits.
- A desktop without a tray icon keeps the old rule: closing the window quits.
- A turn that ends while the window is **not** focused sends a desktop
  notification (Windows: a flashing taskbar button and the system sound) instead
  of only beeping. In the foreground it just beeps.
- `F2` has both switches: `desktop_notify` and `desktop_autostart` (start at
  login; turning it off removes the login entry rather than leaving a stale one).
- A hidden or minimized window is not drawn at all, but it keeps working: the daily
  schedule and a running turn do not depend on somebody looking at the screen. This
  is also what stopped the window from going unresponsive when you switched away or
  dragged it with a turn in flight.
- If the window ever does freeze, the log says how long: `projv_files/logs/` gets
  `[studio] the UI thread has not advanced a frame for N ms`, one line per stalled
  second. That line is what a bug report needs.

---

Next -> [06 skills](06-skills.md) | Want to change it -> [storage / config](../dev-guide/module-map.md)
