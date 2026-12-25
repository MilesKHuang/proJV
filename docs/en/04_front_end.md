# 04 · Front-end: architecture, then a map of the pixels

Read this when something on screen is wrong, or when you are about to move something on screen.

## 1. The architecture in one screen

```
projv_harness/view/            ONE derivation. Every string, label, colour name, row order
                               and count the user reads is decided here.
   view_model.{h,cpp}          Frame -> what the panes contain: rows, dock, bands, modals
   bubble_model.{h,cpp}        a message -> the bubble a user sees (markdown, tool rows, diff)
   chat_anchor.{h,cpp}         scroll arithmetic: which row starts the viewport
   theme_colors.h/.cpp         the complete colour vocabulary (a Theme's fields)
   theme_manager, theme JSON    which theme is active, and what a theme file may set
   status, status_bar, speaker_slots, diff_rows, markdown_text, slash_menu, paste_flatten

application/tui/               FTXUI: draws Frame, collects keys, and nothing else
application/studio/            Dear ImGui: same, plus the docking layout
```

**The rule that keeps the two honest:** a front-end may not invent content. If a label, a count,
a row order or a colour decision has to change, it changes in `view/` and both front-ends get it.
A hardcoded RGB in a front-end is a bug: every colour is a field of `ThemeColors`.

**Three decisions worth knowing before you touch a pixel:**

| Decision | Why |
|---|---|
| The derivation is a pure function (`view_model::build(Frame)`) | it is testable without a window, and `tests/baseline/view_model.json` compares the whole result byte for byte |
| The team band is an **overlay** over the chat card | reserving its height in the scroll content made a squad starting shift every bubble (fixed twice; the second fix removed the reservation) |
| The studio takes **one state snapshot per frame** | a getter that asks the engine again is an invisible per-frame cost; the panel counts come from the same snapshot |

## 2. Where is that thing on screen?

Run the window with a fabricated session — no model, no key — and turn on parts one at a time.
Each flag lights one region, so the map below is a thing you can see rather than imagine:

```bash
proJV_studio --demo-chat --screenshot shot.png                     # the plain frame
proJV_studio --demo-chat --agents 5 --todo --task --screenshot b.png
proJV_studio --demo-chat --composer --insert --screenshot c.png
proJV_studio --demo-chat --palette --screenshot d.png
```

| Region (what you see) | Flag that produces it | Drawn by | Derived by |
|---|---|---|---|
| header: wordmark + four system icons | always | `studio_ui.cpp` `drawHeader`, `drawSystemIcons` | `view_model` (title, tokens, theme) |
| role cards above the transcript | `--agents N` | `drawAgentStrip`, `drawRoleCard` | `view_model::AgentRow` (from the squad status snapshot) |
| transcript: markdown, tool rows, diffs, folds | `--demo-chat` | `drawChat`, `drawRowBody`, `drawFoldedTool`, `drawDiff*`, `drawSpinner`, `drawStreaming` | `bubble_model` + `view_model::ChatRow` |
| the right dock (TODO, tasks, agents) | `--todo`, `--task` | `drawDock` | `view_model` dock rows |
| the composer strip and text field | `--composer` | `studio_input.cpp` | `view_model` composer state |
| the insert selector | `--insert` | `studio_modals.cpp` | `slash_menu` |
| theme cards over the editor | `--palette`, `--paletteEditor` | `studio_theme.cpp` | `theme_manager` + `ThemeColors` |
| modals: settings, sessions, models, MCP | in the app | `studio_modals.cpp` | `view_model::Modal` |

The TUI has the same regions with its own painters: `application/tui/chat_view.cpp` (transcript),
`status_line*` (header), `todo_view.cpp` (dock), `markdown_view.cpp`, `diff_view.cpp`,
`config_view.cpp`, `mcp_view.cpp`, `theme_editor_view.cpp`.

## 3. Symptom → where to look

| What is wrong | First file |
|---|---|
| a row's text, order, fold state, or which rows merge | `projv_harness/view/view_model.cpp` |
| a bubble's markdown, tool block or diff rendering | `bubble_model.cpp` (content) and the front-end's `drawRowBody` (paint) |
| scrolling jumps, or cannot scroll | `view/chat_anchor.h` (arithmetic) + the front-end's scroll site (`drawChat` / `chat_view.cpp`) |
| a colour is wrong in both front-ends | `theme_colors.h` (the field) + the theme JSON |
| a colour is wrong in one front-end only | that front-end's map: `theme_map.cpp` / `studio_theme.cpp` |
| a key does nothing, or does the wrong thing | the front-end's input file (`studio_input.cpp`, `app_tui.cpp`) → the action it calls |
| the window's layout at a size | `application/studio/tokens.h` (spacing, radii, type scale) + `studio_ui.cpp` |
| a sleeping card, the pane manifest (`studio_state.json`), the 15-minute rule | `application/studio/studio_state.h` + the slot table in `studio_app.cpp` |
| the terminal's layout at a width | `application/tui/` + `view/status_bar.cpp` |

## 4. See the change, then prove it

```bash
proJV_studio --demo-chat --screenshot shot.png     # the pixels
proJV_studio --demo-chat --frame-stats --screenshot s.png   # writes s.png.frame.txt (ms/frame)
proJV_tui --bench-frames 300 --bench-out f.json    # fps over a run of frames

ctest --test-dir build -C Release -L view          # derivation + golden text renders
ctest --test-dir build -C Release -L studio        # design tokens + text surface
scripts/dev/baselines.py --check                   # view_model.json: the studio's own derivation
```

A change that alters what is on screen must move one of those on purpose; a change that claims to
be neutral must leave all four baseline files identical. When a golden render or
`view_model.json` legitimately changes, `--record` after reading the diff.

## 5. Two traps

- **Re-deriving per frame is the expensive mistake.** Counts, labels and rows come from the one
  snapshot; an accessor that walks the conversation looks harmless and costs milliseconds.
- **The band is not in the layout.** Anything that needs room reserved at the top of the
  transcript will move every bubble when it appears — say it in the design before writing it.

## 6. The studio's left column and the pane table

The column is three bands, top to bottom: the **Daily** card (always there), the **Sessions /
Files** tab strip, and one content card that fills the rest. Sessions and Files are pages of that
one card — there is no splitter between them any more, and the default tab is Sessions on every
start (not persisted). The fold chevron sits at the right end of the tab strip; a folded column
leaves a narrow rail with the expand chevron, so folding is never a one-way door.

A session card's first line is the pane's identity:

    #<slot+1> <workspace leaf> : <session title>

The title comes from the session database (`session_meta.title`); a session with none shows
`New session`. Hovering the name shows the whole `workspace : title`. A pane with no runtime
instance says `Sleeping zzZ` and shows `-` for CPU, MEM and GPU — never a stale sample.

**The slot table.** The window has a fixed 15-slot table (`kMaxPanes` in
`application/studio/studio_state.h`); the slot index 0–14 is the pane's identity and the card
prints it `#1`–`#15`. A new pane takes the smallest free slot, a closed pane frees its slot, and
`+ New` at 15 panes refuses with `pane limit reached (15): close one first`. A slot is in exactly
one of three states:

| Slot state | Holds a runtime | The card |
|---|---|---|
| Empty | no | none |
| Sleeping | no | `Sleeping zzZ`, CPU/MEM/GPU `-` |
| Awake | yes (a runner + a SessionRuntime) | state word and gauges as usual |

`Pane::State` (`Starting` / `Ready` / `Failed`) is unchanged and only describes an awake
instance; the core's phase machine (Idle / Streaming / …) is the third thing, read only for an
awake, ready slot. Awake means it holds an instance; sleeping or empty means it holds none.

**Transitions.** Focusing a sleeping slot wakes it (new runner + runtime through the same
lazy-init queue a new pane uses, then `switchToDialog` on the remembered session so the
transcript rebuilds). A non-focused, ready, idle slot goes to sleep after 15 minutes out of focus
(`kIdleSleepMs`, swept every 5 s in `tick()`); focused slots never sleep, and a slot that is busy,
has a queued line, waits for an approval or runs a background task is not idle. Sleeping releases
the runtime and the runner (`rt` before `runner`) and keeps identity, workspace, session path,
title, the unsent draft and the transcript.

**The manifest.** `projv_files/studio_state.json` (next to `config.toml`) records the desk:
`version`, one top-level `focused` slot (`-1` = Daily), and one row per pane — `id`, `workspace`,
`session`, `title`, `sleeping`. It is written at each change (new / close / focus / sleep / wake /
session or title moved), atomically (temp file + rename), and read once at start-up: cards first
(no engine work), then the awake rows are initialised one per frame with the focused one first;
sleeping rows are not initialised at all. A missing file, broken JSON or unknown `version` is an
empty desk (the Daily view). Rows without a workspace are dropped, at most 15 are kept in file
order, a duplicate / missing / out-of-range `id` takes the smallest free slot, a `focused` that
names no row becomes `-1`, and a focused row is forced awake. One-shot runs (`--dump-view-model`,
`--screenshot`, `--demo-*`) neither read nor write it (`setStatePersistenceEnabled(false)`).
Restoring never resumes an interrupted turn: the core starts from Idle.

**Files tab.** Double-clicking a file opens it with the desktop's default program
(`application/studio/design/open_path.*`: `ShellExecuteW` on Windows, `xdg-open` on Linux, `open`
on macOS); a double-click on a directory still re-roots the tree, and the row icons plus the
context menu still send the path / `@path`. A file that cannot be opened puts
`cannot open <name>: <reason>` in the receipt and nothing crashes.

`--demo-sleep` fills the table with sleeping cards (identity only, no runtime, no manifest) so a
screenshot can show that state.

## 7. The Squad window, the run card, and the wish cards

- **Squad window** (design 05, P2): the chat rail's fifth round button (`Icon::Squad`, not in the
  actions table) opens the Squad window. It is a window of its own: ImGui multi-viewport is on in
  the window (and off in a `--screenshot` run, where it floats inside the main one), so the Squad
  window gets its own OS window (borderless; the header row is the drag handle). Its chrome is the
  studio's own, not ImGui's: a drawn header (`Squad - <name>`, the mode chip, the squad selector
  in Edit, `Open config`, the close cross), the studio palette and widget kit, a drawn dropdown
  list, drawn fold headers; no ImGui title bar, no docking, no ImGui-style buttons. While the
  active pane's squad runs it is the **Run** view —
  the definition frozen when the run was first seen, the live `squadStatus()` line, the current step
  lit by matching its `progress` template; otherwise **Edit** — the selected squad's `config.json`
  read through `SquadConfig::loadFromJson` and re-read when its files' signature changes (once a
  second). The diagram is the JSON's shape (agents strip, loop limits as icons, steps, actions,
  `on_converge`, a config fold); clicking an agent opens its context panel (prompt file, topic,
  what it produced in this run, its actions). `Open config` hands `config.json` to the desktop.
- **Run card** (P2-7): the chat shows one card per squad run (`kind == "squadcard"`): name (or
  `Squad run` for a run known only from the database), state chip, live progress, the deliverable
  fold and the process fold. The roles' own bubbles, the `[squad]` system lines and the floating
  role strip are gone. Studio builds the card from the run's bubbles (`buildSquadCards` /
  `decorateSquadCards` in `studio_app.cpp`, `squad_ui.*`); the TUI output is untouched.
- **Wish cards** (P3-2): the engine's three wish notices (`[wish] started: …`,
  `**Wish stopped** (reason)…`, `[wish] cancelled…`) are parsed by `parseWishNotice`
  (`studio_state.*`) and drawn as a card with a state glyph and a colour bar; Decisions / Still
  open are folded list headers. While `wishActive()`, `wish_glow.cpp` paints a low-resolution
  gradient (`#version 150`, off-screen target, stretched over the chat card with one ImGui image)
  behind the bubbles; it fades in over 0.4 s, out over 0.6 s, dims and slows after an idle pass.
  No GL program, no glow: the card simply stays plain.
- Acceptance switches: `--demo-sleep`, `--demo-wish N`, `--demo-squad NAME`, `--tab files`.

## 8. Attachments, file references and voice input (design 06)

- **Dropping files** onto the main window (Win32 `WM_DROPFILES`, SDL `SDL_DROPFILE`) goes
  to `App::addDroppedPaths`: an image (sniffed JPEG/PNG/GIF/WebP header, not the
  extension) becomes an `"image"` pill, anything else (directories too) a `"file"` pill.
  Duplicates are ignored; the 8 images / 30 MiB per file / 32 MiB encoded limits come
  from `image_input.h`; a command pill (`/wish`, squad, skill) refuses attachments, and
  picking a command clears them (a receipt either way).
- **Composer capsules** sit on their own row between the control strip and the text
  field (`Frame::composerAttach`; no attachments, no extra height): thumbnail or file
  icon, name, remove cross, `+N` when the row overflows. Clicking an image opens the
  preview modal (`modal == "preview"`, `studio_modals.cpp`; closed by the cross, a click
  on the mask or Esc). Deleting a capsule only removes it from `App::attachments_` --
  the texture cache in `studio_image.*` is shared with the bubbles.
- **Sending** stays plain text: `view_model::composeInput` serializes
  `InputView.attachments` after the pills and before the typed text -- images as
  `@"<abs>"`, files as the bare path. The engine parses the markers as before; the TUI
  never sets `attachments` and is unchanged.
- **Sent bubbles**: `Bubble.imagePaths` / `ChatRow.imagePaths` carry the attached paths;
  the Studio drops the trailing `[Image] <name>` lines from what it draws and shows
  thumbnails under the text (click -> preview). File paths in a user/assistant text get
  one row of reference capsules below the text (`studio_paths.*` `findFileRefs`:
  absolute/relative/quoted/greedy-with-spaces, existing files only, code, links and
  http(s) URLs skipped); a click opens the file with `openLocalPath`. Both consume the
  click, so the text-selection surface stays out of it. A row builds its extras once
  it is at or above the bottom of the viewport and keeps them while it scrolls up
  (no height changes under the reader); the per-row reference cache is dropped when
  the viewed session changes (pane switch, new chat, session switch).
- **Voice**: the mic button at the end of the field row records 16 kHz mono 16-bit PCM
  (miniaudio, `studio_audio.*`; Windows WASAPI, Linux best effort, macOS not available),
  uploads the WAV to `POST {baseUrl}v1/tools/asr` (`DeepSeekClient::transcribeAudio`,
  multipart `file`) and appends the returned text to the prompt. There is no overlay and
  no lock: the same mic button is the whole control (while recording it is a stop square
  with the elapsed time `0:07` beside it -- press it again to stop and transcribe; while
  transcribing it shows `transcribing` and a press cancels; Esc cancels too). The text
  goes to the pane the recording started in (the Daily view counts as one); if that
  pane was closed meanwhile the text goes to the current pane and the receipt says so.
  A cancelled or finished request never blocks the window: cancelling aborts the upload
  (curl progress callback) and a finished job is joined on a later poll. Only an idle
  pane with an API key can start; errors (400/408/413/429/503/504, no mic, no key,
  silence) come back as receipts. Images are bounded before decoding (file <= 64 MiB,
  edge <= 16384, <= 64 MP); a retried request clears its response body per attempt.
- **Design-05 leftovers fixed**: a run card with no terminal line (or `stopped after`) is
  `stopped`, not `done`; runId -> name is remembered per session with a transcript
  fallback (`/<squad>` line or `[squad] '<name>' started`); the wish glow keeps its own
  clock (dimming halves the speed, no phase jump) and its shader is 3 octaves, frequency
  2.8, 1.5 stretch, 2-texel normal stencil.
- Acceptance switches: `--demo-attachments [preview]`,
  `--demo-voice recording|transcribing`.
