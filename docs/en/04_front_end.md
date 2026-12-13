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
