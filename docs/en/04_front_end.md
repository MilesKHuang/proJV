# Work on the TUI or the window

Two front-ends, one derivation. Anything a user *reads* comes from the shared view model, never
from a front-end's own copy — that rule is what keeps them from drifting, and it is the first
thing to check when a change has to appear in both.

```
application/tui/       proJV_tui   FTXUI, plus the headless `run` subcommand
application/studio/    proJV_studio  Dear ImGui
projv_harness/view/    THE shared derivation: view_model, bubble_model, markdown_text,
                       status, chat_anchor, speaker_slots, theme_colors/manager
```

## Where to change what

| You want to | TUI | Window | Shared |
|---|---|---|---|
| a new/changed bubble or row | `application/tui/chat_view.cpp` | `application/studio/studio_ui.cpp` | `projv_harness/view/bubble_model.cpp`, `view_model.cpp` |
| the status line | `application/tui/status_line*` | `studio_ui.cpp` (`statusBand`) | `projv_harness/view/status.cpp` |
| markdown rendering | `application/tui/markdown_view.cpp` | `studio_markdown.cpp` | `projv_harness/view/markdown_text.cpp` |
| a theme or a colour | `theme_map.cpp` | `studio_theme.cpp` | `projv_harness/view/theme_manager.cpp`; field list `theme_colors.h` |
| the fold/click behaviour of a tool row | `chat_view.cpp` | `studio_input.cpp` | `view_model::build` |
| scrolling | `chat_view.cpp` | `studio_ui.cpp` + `view/chat_anchor.h` | `chat_anchor` (pure arithmetic) |
| the composer / modal | `app_tui.cpp`, `config_view.cpp` | `studio_input.cpp`, `studio_modals.cpp` | — |

Every colour is a field of `ThemeColors`; a literal RGB in a front-end is a bug, not a shortcut.

## How to see the change in ten seconds

**Window, no model, no key** — a fixed transcript through the real derivation, then a PNG:

```bash
proJV_studio --demo-chat --screenshot shot.png
proJV_studio --demo-chat --agents 5 --todo --task        # more bands in the frame
```

**Window, frame time** — `--frame-stats` prints ms/frame to stdout; measured today 1.2 ms static,
1.7 ms while streaming, so a layout change that doubles it shows up immediately.

**TUI** — `proJV_tui --bench-frames 300 --bench-out f.json` prints fps for a run of frames.

## What has to stay green

```bash
ctest --test-dir build -C Release -L view     # the derivation and the golden renders
ctest --test-dir build -C Release -L studio   # the design system and the text surface
scripts/dev/baselines.py --check              # view_model.json is the studio's own derivation
```

`tests/golden/` renders text frames and compares them; `tests/baseline/view_model.json` is the
whole derivation for a fixed transcript. A change that alters what is on screen must show up in
one of those two, deliberately — and if it does, `--record` after reading the diff.

## Two traps worth knowing

- **The team band is an overlay.** It reserves no room in the transcript; the chat content is
  clipped to its bottom. Reserving height instead makes a squad starting shift every bubble (we
  fixed that twice; the second time by removing the reservation).
- **A frame loop that re-derives per frame costs more than it looks.** The studio takes one
  state snapshot per frame; a getter added to `TuiApp` that asks the engine again is a hidden
  cost per call.
