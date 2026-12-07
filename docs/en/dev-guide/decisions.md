# Decisions

Twelve rules the code cannot state about itself. Each one is here because breaking
it produces a bug that is hard to connect to its cause, and each has been hit at
least once. Read the one you are about to touch before you touch it.

The two entries after the table are **deliberate exceptions** recorded during the
structure refactor, not oversights.

## 1. The prefix is fixed at P0-P3, and P3 is rebuilt every turn

P0 (the role seed), P1 (the environment block), P2 (memory / wish / todo) are
stable text across turns; P3 (the capability map) is rebuilt per turn and never
written to storage. Writing P3 into the prefix would change the cached prefix on
every turn, and the whole design pays for itself through prefix cache hits.

## 2. `view_model` is the only derivation

Both front-ends render what `src/view/view_model.h` describes. A label, a colour
reference, a derived summary or a row order that a front-end invents for itself
drifts from the other one within a release. New visual element: a view-model
field, not a TUI-only helper.

## 3. `IProcessRunner` runs one child at a time, holding its lock

`Run()` keeps the runner's lock for the whole child; `Cancel()` only ever targets
its own child. Turning it into a pool breaks `Cancel()`'s meaning (which child?)
and the TUI's ESC path. One runner per owner: the process (TUI, headless) or each
studio pane. See `src/platform/process/iprocess_runner.h`.

## 4. There is no OS sandbox; the file boundary is not isolation

`ToolPaths` decides which paths a tool may touch. That is a permission matrix, not
a sandbox: a shell command can do anything the user can. Do not describe it as
isolation, and do not rely on it against hostile input.

## 5. `__WORKSPACE_VIOLATION__` and `Error:` are string contracts

The model reads tool results as text. `Error:` at the start of a tool result, and
the literal token `__WORKSPACE_VIOLATION__` for a refused path, are parsed by the
model and by tests. Rewording them silently disables the behaviour they drive.

## 6. A forced `tool_choice` and thinking are mutually exclusive

Asking the API for a specific tool while a reasoning model is thinking is rejected.
`SubAgent` already degrades `tool_choice` on retry; keep that path.

## 7. An assistant turn that carried tools must return `reasoning_content`

When the assistant message has tool calls, the reasoning text has to be sent back
in the next request. Dropping it produces a 400 that looks like a schema error.

## 8. `followEnabled` is a latch the reader clears

The chat follows new output until the user scrolls up, and the flag is cleared by
whoever reads the scroll position, not by "content arrived". Clearing it on arrival
reintroduces the bug where the view snapped back mid-read.

## 9. The diff capture slot is `thread_local`

Tools run on several threads and share one registry. The slot where a file tool
parks its diff is thread-local for that reason; making it a member of the tool or
the agent lets two concurrent calls overwrite each other's diff.

## 10. Snapshots are sharded by workspace

One snapshot store per workspace, shared by every session in it, because /undo
restores files, not conversations. Sharding by session would make undo reach into
another session's edits.

## 11. Shell output keeps its tail

`exec_shell` truncates from the head and keeps the tail: the verdict of a build or
a test run is at the end. Keeping the head instead means the model never sees
"2 errors generated".

## 12. No tray, and closing the window quits

The window closes the process. A tray icon plus a hidden window was tried and
produced hangs on hide/restore; the reliable behaviour is the boring one.

## 13. Deliberate: `speaker_colors` stays in `src/tui/`

The refactor merged `status_line` + `status_bar` into `view/status.*`, and
`tool_list_parser` into `core/context/prompts.*`. It did **not** merge
`view/speaker_slots.*` into `speaker_colors.*` as planned: `speaker_colors.h`
includes FTXUI, so that merge would put a front-end header inside `src/view/`,
which is the one place the build enforces "no FTXUI, no ImGui".

## 14. Deliberate: one `core -> view` include remains

The tree rule is executable: `python scripts/dev/check_deps.py` reads every include
under `src/` and prints each edge the tree does not allow. It reports **26** today,
and every one of them is in the four `session_runtime` translation units: the split
(design 11, P4) gave each new file the single file's whole include block, and
`core/runtime/session_runtime.h` still includes a tools header for one member. Those
26 are a work list, not a design: each is a `#include` line plus the one real
question behind it.

`src/core/runtime/session_runtime.cpp` includes `view/view_model.h` for exactly one
call, `view_model::sessionTitleFallback(messages)` -- a pure string helper that
builds a picker label from the first user message. Moving that function into
`core/context/session.h` and deleting the include is the fix; it is left as the one
recorded edge because the label is defined by what the picker shows, and the next
handler of this file should decide where it belongs rather than inherit a guess.

Everything else holds: `tools` reaches `core` through `core/tool`, `core/runtime`
and `core/agent` only; nothing in `src/view/`, `src/core/`, `src/client/` or
`src/platform/` includes FTXUI or ImGui; and `core` includes `tools/` from three
files instead of the twenty it used to:

| File | Why it still reaches into `tools/` |
|---|---|
| `core/runtime/session_runtime.cpp` | the assembly point: it puts the tools into the registry |
| `core/runtime/session_runtime.h` | it owns the `PythonToolManager` member |
| `core/agent/sub_agent.cpp` | a role writes its requested files through the file tool |

The first is by design. The other two are the next step: the manager belongs to the
assembly point, and a role's file request belongs behind a callback.

