# First run: unzip → key → working

The promise is four steps, and it holds on both front-ends.

1. Unzip. Keep the executable and `projv_files/` in the same folder — that pair **is** the
   installation; nothing is written outside it except one log file.
2. Start it: `proJV_tui` in a terminal, or double-click `proJV_studio`.
3. Paste your DeepSeek API key into the dialog that greets you. Both front-ends ask when no key
   is configured yet (`projv_studio` → "Welcome to proJV"; `proJV_tui` → a welcome overlay), and
   both save it to `projv_files/config.toml`.
4. Ask something.

That is a complete install: the key dialog is the only setup step, and the default role, the
five squads, nine themes and the python tool are already there.

## What is in the box, and what appears on first run

| In the archive | Created on first run |
|---|---|
| `proJV_tui`, `proJV_studio` | `projv_files/config.toml` (the moment you save the key) |
| `projv_files/squads/` — five squads + the authoring guide | `projv_files/prompts/assistant.md` + `compactor.md` (seeded, never overwritten) |
| `projv_files/theme/` — nine themes | `projv_files/mcp.json` — `{"servers": []}`; add servers by hand |
| `projv_files/pytool/` — the diagram tool | `projv_files/memory.md` — the cross-session memory the model fills |
| `README.md`, `README_zh.md`, `LICENSE` | `projv_files/sessions/*.db`, `projv_files/logs/` |

Deliberately absent from the archive: a key, a session, a log, and `prompts/` (a user who edited
their prompt must not have it replaced by an upgrade).

## Check that it works

Type `你好` or `hi`. You should see text stream in; a tool-using question ("list the files
here") shows the tool row too. If the very first request fails, the cause is almost always one
of three things:

| Symptom | Cause |
|---|---|
| "Authentication fails" / 401 | the key was pasted with a trailing space, or is a different provider's |
| A window with nothing in it, no dialog | `projv_files/` is not next to the executable |
| Windows quarantined the exe | it is unsigned: "More info" → "Run anyway", or add an exclusion |

## First five things worth knowing

- **`/` is the command menu.** Type `/` and read; every command is listed in
  [reference](06_reference.md).
- **F2 opens the config form** in the TUI (model, key, approval mode, toolchain paths); the
  studio has the same form behind its gear.
- **`/wish <goal>`** is the mode that decides details itself and keeps working until its
  checklist is empty — the difference between "answer me" and "get this done". A pass counts
  as progress only when a work tool succeeds (editing the checklist or the memory file is
  not work); once the checklist is clear, two passes without real progress end the wish,
  and so do the 50-pass ceiling and `/wish cancel`.
- **`/<squad> <topic>`** hands the job to a five-role workflow (see [customize](03_customize.md) to
  add your own).
- **Everything it can be told to do differently is a file** under `projv_files/`, and the next
  page is that file list.
