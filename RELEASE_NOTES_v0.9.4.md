# proJV 0.9.4

0.9.4 adds the Squad window and the wish cards: a squad run gets a window of its own
and the chat gets one clean run card per run, while the wish has its own card and its
own soft background.

## Squad window (design 05)

- The chat rail's fifth round button (`Icon::Squad`, not in the actions table) opens
  the Squad window: a window of its own (ImGui multi-viewport; borderless, the header
  row drags it, the edges resize it).
- While the active pane's squad runs it shows the **Run** view: the definition frozen
  when the run was first seen, the live `squadStatus()` line, the round counter
  (`round 2 / 8`) and the stop rules on the loop box, the step whose `progress`
  template matches `squadStatus()` marked `now`, per-step output counts. Otherwise
  **Edit**: the selected squad's `config.json`, re-read when its files change.
- The diagram is the JSON's shape in words: a loop box holding one box per step
  (`step[i]`, `round 1 only` / `round 2+` / `every round`, `parallel`, `now`,
  `N out`); an action is a line `[agent] -> tool -> message / vote / document ->
  save <slot>` (the raw keys are on hover); `on_converge` is its own box; a `config`
  fold carries the fields that are not part of the diagram. Parallel actions sharing
  tool, emit and capture fold into one `xN` row.
- The agents strip shows working / idle / error as a dot and a word, with the counts
  on its label line.
- Clicking an agent opens its context: the live state (`state: working · N message(s)`),
  the run's bubbles for that agent (message / vote / document, rendered as chat bubbles
  with markdown), the narration stack (what the agent last said and the tools it
  called, collected for the run), its actions from the definition and the prompt file.
- The chat shows one run card per squad run: name, state chip, live progress, the
  deliverable fold and the process fold. The role bubbles, the `[squad]` system lines
  and the floating role strip are gone. A run card belongs to the pane that started
  the run, also after a pane switch.
- `--demo-squad NAME` and `--demo-squad-live` for acceptance screenshots.

## Wish

- **Wish cards**: the engine's three wish notices (`[wish] started: …`,
  `**Wish stopped** (reason)…`, `[wish] cancelled…`) are drawn as cards with a state
  glyph and a colour bar; Decisions / Still open are folded list headers.
- **The wish glow**: a low-resolution gradient painted behind the chat card while a
  wish runs (fades in over 0.4 s, out over 0.6 s, dims and slows after an idle pass).
  The total-internal-reflection seam in the shader is blended instead of jumping (no
  hard edge under the linear upscale), and the overlay is lighter.
- A line queued while the wish runs breaks the loop at the next pass.

## SDK

- `squadRun()` view: running / name / topic / runId for the active run.
- A wish pass counts only a work tool that succeeded.

## Fixes

- Every dialog (palette, config, help, …) opened a black full-screen window with
  multi-viewport on: the modal blocker was given its own OS window instead of being
  pinned to the main viewport.
- The Squad rail button worked every other click: the composer's focus policy took a
  click on the late-drawn rail for a click on the chat, and the field stole the click
  from the button on the next frame.
- The Squad window: body height relative to the window (not the screen), square border
  matching the OS window, step headers flush with their box.
- The wish card and the squad run card draw their colour bar on the card's left edge.
- macOS: "start at login" is refused with an explicit message (a login item there is
  a launchd LaunchAgent, not a Linux `.desktop` entry).

## Compatibility

- `config.toml` and the session databases from 0.8.x / 0.9.x load unchanged.
- No ABI promise: rebuild the library with the same toolchain as your program.
- The Squad window runs in its own OS window through ImGui's multi-viewport support:
  Windows WGL 3.3, Linux SDL GL, macOS SDL GL 3.2 core.
