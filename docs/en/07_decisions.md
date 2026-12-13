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
The role turn already degrades `tool_choice` on retry; keep that path.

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

## 14. The tree, and the two edges that are allowed

The rule is kept by review: read every include of one module in another, and refuse the
edge. There is no script for it any more -- the build proves most of it (a front-end header in
`view/` does not compile) and review holds the rest. The tree:

    view -> core -> client | platform -> common
    tools -> core
    tui, studio -> everything (they are the leaves; nothing includes them back)

Three edges were removed rather than declared, on the principle that a declared
exception is a debt, not a design:

- `core -> view`: the runtime included the view model for one pure string helper
  (`sessionTitleFallback`). It now lives in `core/context/session.h`, where it
  belongs -- it derives a label from messages, which is a session concern.
- the header `core/runtime/session_runtime.h -> tools/shell/python_tool_manager.h`:
  a member type made every includer of the runtime header (the TUI, the studio, all
  the tests) pull a tools class in. The member is a `shared_ptr` to an incomplete
  type -- a shared_ptr captures its deleter, so the definition is not needed -- and
  the one static call the runtime makes is a core-level declaration
  (`core/tool/pytool_cache.h`) implemented in tools.
- `memory.md` was filed as a tool. The document format moved to
  `core/context/memory.{h,cpp}`: the runtime injects that block every turn, and only
  one of its writers is a tool. `tools/agent/memory_tool.cpp` keeps
  `registerMemoryTool`, which calls the one public entry `applyUpdateToFile(...)`
  and returns the identical tool-result string.

One remains, declared in `check_deps.py` with its reason:

| File | Why it reaches into `tools/` |
|---|---|
| `core/runtime/session_runtime_tools.cpp` | the assembly point: it puts the tools into the registry, and it owns the pytool manager |

The second one went away with `SubAgent`: its `turn()` is now `Agent::runRoleTurn`,
a role's tools run through the registry against a local whitelist, and no file in
`core/agent` includes `tools/` any more.

## 15. One public header, and one place for the version

`projv_harness/include/projv/sdk.h` is the only installed header and it includes nothing from the
tree: an embedder compiles against that one file. A second header under `include/` needs the same
rule and a line in `docs/<lang>/05_engine.md`. The internal glue
(`projv_harness/sdk/harness_impl.h`) is included by nothing outside `sdk/`.

The version lives in exactly one place, `project(proJV VERSION ...)` in `CMakeLists.txt`; the rest
of the tree reads the generated macro.
