# Module map

A route card per module: what it does, where it starts, what to read next to it,
and which test covers it. File names are the source of truth - if this page and
the code disagree, the code wins.

---

## 1. Entry and TUI shell

- **Responsibility.** Own the terminal, the app state machine and the event loop.
- **Entry.** `src/tui/main_tui.cpp` -> `TuiApp::setup()` and `run()` in
  `src/tui/app_tui.cpp`. `setupTools()` is where every tool gets registered; it lives
  in `src/core/runtime/session_runtime_tools.cpp`, the one file in `core` that is
  allowed to include `tools/` (design 11, P4).
- **Data flow.** key event -> `TuiApp` -> agent or squad; agent callbacks ->
  `ChatView` bubbles + status bar.
- **Fixed context injection.** The directory tree and `AGENTS.md` both come from
  `TuiApp::injectWorkspaceContext()`; startup and `F3` share it (`F3`
  goes through `reinitConversation(true)` and keeps the session file). The dynamic
  todo/overview messages are inserted by `Agent::buildChatRequest()` right after
  the fixed system block, so the prefix cache stays stable.
- **Read together with.** `chat_view.*`, `view/status.*` (status line and status
  bar, one file since design 11), `approval_logic.*`, `config_view.*`,
  `squad_trigger.*`, `core/agent/turn_requests.h`.
- **Slash menu.** `src/tui/slash_menu.{h,cpp}` is the `/` completion list: a pure
  table (builtins + installed squads, description read from `config.json`) plus a
  prefix-then-substring filter. `main_tui.cpp` drives it from `InputOption::on_change`
  and hijacks Up/Down/Enter/Escape in the existing `CatchEvent` while it is open.
  It only fills the input box; nothing in the execution path changes.
- **Background dock.** The right dock shows squad agents and running `bg#N` tasks
  (`TaskRegistry::snapshots()`), each with its latest output line. The line is the
  LAST non-empty line, not the first: a narration is a paragraph and the first line
  is its oldest sentence.
- **Frame rate, measured.** FTXUI repaints only when something invalidates the frame; while
  a turn is running `SpinnerTicker` requests the next animation frame on every tick, and
  idle it requests nothing at all. Measured with the real app and a real terminal
  (`--bench-frames N --bench-out FILE`, `src/tui/frame_bench.h`): **56.4 fps** busy, period
  17.73 ms of which **0.37 ms is rendering**. The rest is FTXUI's own cadence (it asks for
  the next animation task after 15 ms) plus the terminal write, which is why it is not the
  66 its arithmetic suggests.
  Windows' default timer is 15.625 ms, so that 15 ms request rounds up to two ticks and the
  loop runs at **32.1 fps** instead -- measured that way too (`--bench-low-res`), and
  measured with a probe linking FTXUI alone and no projv code at all: **32.2 fps**. That is
  the toolkit plus the OS, not this app. The TUI therefore raises the timer to 1 ms for its
  own lifetime (`tui::HiResTimer`), which is what recovers ~56 fps; `PROJV_NO_HI_RES=1`
  keeps the coarse timer for a machine on battery. The spinner glyph still changes every
  120 ms, so motion is ~8 changes a second at either rate. None of this affects a run
  without the flags except the timer itself.
- **Tests.** `tests/golden/*`, `test_approval_logic.cpp`, `test_squad_trigger.cpp`,
  `test_agents_md.cpp`, `test_turn_end.cpp`.

## 2. Markdown rendering

- **Responsibility.** Turn streamed text into coloured, wrapped lines.
- **Entry.** `src/view/markdown_text.cpp` (tokenise/wrap) and
  `src/tui/markdown_view.cpp` (FTXUI elements), `bubble_model.cpp` for bubbles.
- **Diff bubble.** `src/tui/diff_view.cpp` re-projects the stored unified diff
  into two panes (old line numbers | new line numbers, changes paired on one
  row) when the chat column is at least `kSplitMinWidth` wide, and into the
  single-column block otherwise. Parse and render only: the database stores the
  unified diff and nothing more, so old sessions replay in the new layout.
- **Read together with.** `theme_colors.*` (colours come from the theme);
  `chat_view.cpp` passes the measured chat-column width in.
- **Tests.** `test_markdown_text.cpp`, `test_bubble_model.cpp`,
  `test_diff_parse.cpp`, `golden/test_markdown_render.cpp`,
  `golden/test_chat_render.cpp`.

## 3. Theme

- **Responsibility.** Load/save theme JSON, map semantic roles to colours,
  drive per-speaker colours.
- **Entry.** `src/view/theme_manager.cpp`, `theme_map.cpp`, `theme_colors.cpp`,
  `speaker_colors.cpp`, editor in `theme_editor_view.cpp`.
- **Tests.** `test_theme_*`, `test_speaker_colors.cpp`, `golden/test_theme_editor.cpp`.

## 4. Agent core

- **Responsibility.** The turn loop: build the request, stream, approve and run
  tools, persist everything, compact when context is tight.
- **Entry.** `src/core/agent/agent.cpp` (`submitUserMessage`, tool phase, turn end),
  `session.cpp` (context window + DB), `prompts_loader.cpp` (roles),
  `context_assembler.{h,cpp}` (P1 environment, P3 capability map),
  `project_context.cpp` (P2: directory tree + AGENTS.md in one message).
- **Message layout.** Fixed prefix `[P0]` role, `[P1]` environment, `[P2]` project --
  three persisted system messages, always three: P1 and P2 write placeholders instead
  of disappearing, so the count cannot drift. `[P3]` capabilities is rebuilt every
  turn by the TUI right after `McpManager::syncTools()` and handed to the Agent as
  opaque text, so the map names exactly the tools the request carries. The per-turn
  dynamic block (user request, TODO, overview) goes after the prefix, and
  `Session::applyCompaction()` inserts its summary at the same index.
- **Why P3 is not persisted.** MCP servers register at a turn boundary and squads can
  be written at any moment, so a stored copy is stale by construction. Identical input
  produces identical bytes (tool names are sorted, servers and squads sorted too),
  which keeps the KV prefix cache hitting until the tool table really changes.
- **Data flow.** `AppConfig` + `Session` -> `ChatRequest` -> callbacks ->
  `Storage` (SQLite) + UI.
- **Read together with.** `client/models.h` (request/response types),
  `tools/registry.h`, `config.*`.
- **Tests.** `test_agent_request.cpp`, `test_turn_end.cpp`,
  `test_reasoning_content.cpp`, `test_prompt_*`.
- **Wish mode.** `src/core/agent/wish.h` is the whole state (objective, passes, idle
  rounds, decisions taken, blocked). `wish_decide` / `wish_block`
  (`src/core/agent/wish_tool.cpp`) are always registered and filtered out of the request
  by `Agent::getFilteredToolDefinitions()` whenever no wish is active -- registering
  and unregistering at runtime would write `ToolRegistry`'s bare maps from a second
  thread. `TuiApp::runAgentTurnLoop` keeps looping while the wish is active and the
  TODO is open, and stops on: TODO empty (after one was seen), two idle passes, the
  model's `wish_block`, 50 passes, or `/wish cancel`.
- **Tests.** `test_agent_request.cpp`, `test_turn_end.cpp`,
  `test_reasoning_content.cpp`, `test_prompt_*`, `test_wish.cpp`.

### Who owns what (the factory, and what is legitimately shared)

One Agent type, one turn loop, and a factory that is the only way in
(`agent_archetype::create`, `src/core/agent/agent_factory.cpp`). A `Spec` says what one
agent is -- its kind, its file boundary (`workspace/extraRoots/writeFiles`), its tool
whitelist and the exact schemas it shows the model. `create` returns an `AgentHandle`
that owns that agent and, unless the table is borrowed, its own `ToolRegistry`; the
agent's own state tools (`update_todo`, `wish_decide`, `wish_block`) are installed into
that table once, by the factory, never by the constructor.

**Every agent has its own table and its own boundary.** That is what removed the class
of bug where a helper built over the session's table took those three tools away from
the agent that owned them -- `test_readonly_agent.cpp` pins both halves (the safe
default, and the hazard when a caller opts into a shared table).

Three things are shared on purpose, and only these:

| Shared | Why it must be one instance | What an agent gets instead |
|---|---|---|
| `mcp::Manager` | one connection per server; a second manager forks the servers twice | a handle |
| `TaskRegistry` | background tasks are the session's processes, and the dock lists them | a handle |
| `Storage` | one writer per database file, or the audit trail interleaves | a handle (main/daily borrow the session's table as well) |

Everything else belongs to the instance: the client, the process runner, the tool
table, the session, todo/wish state. `writeScope` and `diff_capture` are thread-local
on purpose -- roles run concurrently and share nothing but their own thread.

**A workspace has three layers of protection**, in this order:

1. **bind** -- `create(spec)` builds the agent's `ToolPaths` from its spec, so the tools
   it holds enforce that agent's roots, not the session's;
2. **isolate** -- two agents with different workspaces cannot see each other's files at
   all; that is the normal case for panes and for dispatched helpers;
3. **serialise** -- when agents DO share a workspace, destructive and build/test shell
   commands take one mutex per workspace (`core/tool/workspace_lock`). Read-only
   commands never take it, so parallelism is untouched, and a dispatcher never has to
   know any of this.

A turn may also be read-only (`TurnParams::mayWrite = false`): the boundary refuses
every write for its duration, and `exec_shell` refuses to run at all. A dispatch can
narrow that further with `request_agent{files: [...]}`, which becomes the batch's write
scope -- the model is then told which files it may touch instead of being trusted with
the workspace.

## 5. API client

- **Responsibility.** Serialize a request, stream SSE, retry, cancel, and format
  the official Search / Fetch responses.
- **Entry.** `src/client/deepseek.cpp` (`buildRequestBody`, `streamBlocking`,
  `parseSSEChunk`), types in `models.h` / `models.cpp`.
- **Gotchas.** Assistant messages must always carry `reasoning_content` when
  `tools` are present; a forced `tool_choice` is incompatible with thinking mode
  (proJV disables thinking in that case).
- **Tests.** `test_deepseek_sse.cpp`, `test_reasoning_content.cpp`,
  `test_image_input.cpp`.

## 6. Tools

- **Responsibility.** One function per capability, exposed through a registry
  with JSON schemas.
- **Entry.** `src/core/tool/registry.cpp`; `file_tool.cpp` (read/write/list/grep),
  `edit_file_tool.cpp`, `md_file_tool.cpp`, `file_search_tool.cpp`,
  `format_tool.cpp`, `shell_tool.cpp`, `web_tools.cpp`, `todo_tool.cpp`,
  `python_tool_manager.cpp`, `tool_paths.{h,cpp}` (the permission matrix).
- **Rule.** Every path goes through `validateToolPath` (`file_tool.h`), which asks
  `ToolPaths::resolve` (`tool_paths.h`). The roots are: the workspace (read+write),
  `projv_files` (read+write), `projv_files/sessions` and `projv_files/logs` (read
  only). The deepest matching root decides, so the two read-only sub-roots sit
  inside the writable one. `forWrite` is a parameter, not a convention: a read-only
  root refuses `write_file` / `edit_file` / `md_file` / `format_file` with the same
  `__WORKSPACE_VIOLATION__:` marker `Agent::run()` matches, and the message lists
  every root so a retry goes somewhere legal.
- **Wiring.** `SessionRuntime::setupTools()` (moved out of the TUI in design 08) builds one `ToolPaths::forSession(workspace,
  projv_files)` and hands it to all six path-taking register functions. Tests pass
  `ToolPaths(root)` (implicit single writable root).
- **Diff capture.** The four writing tools snapshot the file around their own
  write and call `diff_capture::record` (`diff_capture.{h,cpp}`). The slot is
  `thread_local`, not a registry member: squad workers share one registry across
  parallel threads. `Agent::executeTool` resets it before the call and takes it
  after, then hangs it on the tool message. Display-only -- it is persisted with
  the row and never serialized.
- **Tests.** `test_file_tools.cpp`, `test_diff_capture.cpp`, `test_web_api.cpp`.
- **Output shaping.** `src/tools/shell_output.{h,cpp}` is the single place that
  truncates command output, and it keeps the TAIL: compilers and test runners print
  the verdict last. Two layers use it -- the platform runner keeps 4 MB (a memory
  guard, dropping the middle) and `exec_shell` keeps the last 400 lines, or 200 KB
  under `full_output`. Cuts back off to a UTF-8 boundary.
- **Background tasks.** `src/core/task_registry.{h,cpp}` spawns detached children
  that write straight to a per-task temp file -- a pipe nobody drains deadlocks the
  child once the OS buffer fills. One monitor thread per registry (not per task),
  joined in `shutdown()`; Windows adds a Job Object with `KILL_ON_JOB_CLOSE` so a
  proJV crash takes the children with it. `exec_shell(background:true)` starts one,
  `task_output` reads it, `/end_task` kills it.
- **A finished task reports itself.** The monitor thread calls the registry's finish
  hook (`setOnFinished`), the runtime files the id in one slot, and whoever is awake
  drains the slot: a running turn at its round boundary, an idle session by starting
  a turn of its own (`SessionRuntime::wakeForFinishedTasks()`, called per frame next
  to `drainPendingQueue`). A batch leaves as ONE message, so three tasks ending
  together cost one model call, not three. A kill counts as a finish -- otherwise the
  model waits forever on an id that will never speak again. The report text is
  `bg_task::finishedReportText`, pure and unit-tested.
## 7. squad engine

- **Responsibility.** Run a JSON-described multi-agent program: fixed agents,
  rounds, parallel actions, slots/votes, convergence, event emission.
- **Entry.** `src/core/agent/squad_runner.cpp` (`run`, `executeSteps`, `mergeAction`,
  `handleRequestAgent`), `sub_agent.cpp` (one LLM loop per role, tool
  dispatch), `squad_config.h` (DSL + validation). Nothing is compiled in and
  seeded: a squad is a folder the user (or the agent) writes.
- **Concurrency.** One reply may contain several `request_agent` calls: they are
  grouped by target, groups run concurrently (bounded by `max_parallel`), each
  target stays serial, results are written back in call order. Dispatch is one
  layer deep: only agents in `round_steps` / `on_converge` get the tool.
- **Read together with.** `tools/registry.h`, `client/deepseek.h`,
  `squads/*/config.json`, `projv_files/squads/_authoring/squad-authoring.md` (the shipped
  authoring guide; no `config.json`, so `listSquads()` never lists it).
- **Tests.** `test_squad_runner.cpp`, `test_squad_engine.cpp`,
  `test_squad_swarm.cpp`, `test_squad_parallel.cpp`, `test_squad_thinking.cpp`,
  `test_squad_monica.cpp`.

## 8. Storage and config

- **Responsibility.** `config.toml` round-trip and SQLite session persistence.
- **Entry.** `src/core/store/config.cpp` (TOML load/save, defaults),
  `src/core/store/storage.cpp` (DB create/open, message append, checkpoint).
- **Schema.** `messages` carries three display-only columns: `diff TEXT` (the
  unified diff a file-writing tool produced), `duration_ms` (how long the call
  took) and `squad_run_id` (which skill run wrote that role message, so a replay
  folds the same way the live session did). None of them may reach `to_json`.
  Older databases get them through the same try-`ALTER TABLE` block as
  `reasoning_content` / `image_paths` / `synthetic`, and the two new ones read back
  as `0` / empty -- "unknown", never "instant".
- **Tests.** `test_storage_diff.cpp` covers the `diff` round trip and the
  migration from a pre-`diff` schema; everything else is covered indirectly by
  the squad and agent suites.

## 9. Platform

- **Responsibility.** Hide Windows vs POSIX differences.
- **Entry.** `src/platform/process/iprocess_runner.h` + `process_runner_win.cpp` /
  `process_runner_linux.cpp`, `system_util_*`, `isystem_util.h`.
- **Rule.** A runner is serialized on purpose (see the comment in the header). The TUI
  and the headless paths own one; the studio owns one per pane (`Pane::runner`), so a
  pane's ESC cancels only its own child.

## 10. MCP client

- **Responsibility.** Talk to external MCP servers over stdio JSON-RPC and put
  their tools in front of the model.
- **Entry.** `src/core/mcp/mcp_manager.cpp` (`start` / `stop` / `syncTools` /
  `callTool`), `src/core/mcp/mcp_protocol.cpp` (newline framing, `_meta`,
  `resultType`), `src/core/mcp/mcp_process.cpp` (three pipes, Job Object / `killpg`),
  `src/core/mcp/mcp_config.cpp` (`projv_files/mcp.json`), `src/tui/mcp_view.cpp` (F5).
- **Rule.** One `worker_` thread per server, joined by `start` / `stop` /
  `shutdownAll`, never detached. `syncTools()` is the only writer of
  `ToolRegistry` and `Agent::autoToolNames_`, and it runs on the agent thread at a
  turn boundary. `mcp__<server>__<tool>` lives in `autoToolNames_`, never in the
  prompt allowlist -- an empty allowlist must keep meaning "allow everything".
- **Tests.** `test_mcp.cpp` plus the `fake_mcp_server` executable fixture in
  `tests/fakes/`, spawned as a real child process. `--mcp-check` / `--mcp-call`
  verify against a live server without starting the TUI.

---

## 11. Headless runtime, the event stream and `run`

- **Responsibility.** Run one user turn with no view attached, and describe what
  happened as a stream of events. This is what a GUI, a CI job or a box talks to;
  there is no second interface.
- **Entry.** `src/core/session_runtime.{h,cpp}`. Three ways in -- `submit(text)`
  (dispatch every slash command, the `@image` markers and the squad trigger;
  returns "a turn is pending"), `run()` (blocking) or `startAsync()`, `cancel()`.
  One way out -- `std::function<void(const events::Event&)> onEvent`.
- **Event contract.** `src/core/runtime/events.h` is header-only and byte-deterministic:
  one JSON object per line, `t` is the event name, empty fields are omitted, and
  `toLine(e, withTimestamp=false)` drops timestamps so two runs compare equal.
  The schema version lives in `turn_start` only. `run --schema` prints the table.
- **Producers.** Five kinds come from the Agent's own callbacks, not from the
  runtime polling: `text_delta` / `thinking_delta` from `Agent::onDelta` (the raw
  stream deltas, which never reach the database), and `tool_call` / `tool_result` /
  `diff` from `Agent::onToolCallStart` / `onToolResultDone` around `executeTool`.
  In-process front-ends listen to none of them -- they read `AgentStatus` and the
  database -- so the callbacks are unset there and cost a null check.
- **Ownership.** The runtime owns the one `AppConfig`, the `Agent`, the tool
  registry, `ToolPaths`, the MCP pool, storage, the background-task registry, the
  squad runner, the pending queues and the capability map. `TuiApp` is a view: it
  holds the bubbles, the scroll position, the theme and the dialogs, and forwards.
- **Threading.** `run()` and `startAsync()` latch on one `busy_` flag, so they never
  overlap. Callbacks fire on the turn thread; a front-end queues a redraw instead
  of touching its widget tree. `TuiApp::onNotice` pushes into a mutex-guarded
  queue that the per-frame sync drains on the TUI thread.
- **`run` subcommand.** `src/platform/cli_args.{h,cpp}` parses it,
  `src/tui/main_tui.cpp` (`runHeadless`) executes it before `initTerminal()`, so no
  alternate screen and no OSC bytes reach a redirected stdout. Exit codes:
  0 ok, 1 error, 2 cancelled, 3 an approval was needed but `--approve never`
  refused it. With no dialog available, a supervisor thread answers every
  approval request (deny, or allow under `--approve always`).
- **Tests.** `tests/unit/test_session_runtime.cpp` (event contract) and
  `tests/e2e/run_e2e.ps1` (the real `TuiApp` over the runtime, against a fake API).

  The fake API (`tests/e2e/fake_server.py`) has to model BOTH request shapes the
  client sends: streaming (`stream: true`, an SSE body) and non-streaming
  (`stream: false`, `choices[0].message.content`). Compaction is the non-streaming
  one (`agent_request.cpp` sets `stream = false` for the summariser), so a fake that
  only speaks SSE makes every compaction come back `Failed` -- and the send gate then
  does the correct thing with a failed compaction, which is to hold the turn back and
  say so. The symptom looks like a product defect ("compaction never rescues a long
  run") and is entirely in the harness: measured 99 of 220 turns refused before the
  fix, 1 after.

## 12. The studio front-end

- **Responsibility.** Draw the same session in a window. It owns layout, input and
  the two pieces of view state a window has and a terminal does not: what is
  folded open, and whether the transcript follows its end.
- **Entry.** `src/studio/main_studio.cpp` (Win32 + WGL, the IME-complete half) and
  `src/studio/main_studio_sdl.cpp` (Linux, SDL2). Both build `studio::App`
  (`studio/studio_app.{h,cpp}`) and call `studio::drawFrame`.
- **What is on screen comes from `src/view/view_model.h`.** `App::fillSource()`
  fills a `view_model::Source` from the active pane, `build()` derives a `Screen`,
  `studio_ui.cpp` only places it. A label, a colour reference, a row order or a
  derived summary added in `studio_ui.cpp` is the divergence `view_model` exists to
  prevent: put it in the derivation and let the TUI ignore it.
- **The chat.** `view_model::ChatRow` carries the fold fields (`key`,
  `collapsible`, `collapsed`, `summary`, `status`, `durationText`, `diffSummary`,
  `diffText`, `extraFull`, `lines`) and `children` for a squad run's role blocks.
  The fold is DERIVED (`deriveChat`), the state is INPUT (`Source::toolsCollapsed`
  / `skillsCollapsed` / `expandedKeys`), and the row identity is `Source::bubbleKeys`
  -- built in `studio_app.cpp` where bubbles are appended, never a row index.
  Adding a foldable kind: fill those fields in `deriveChat`, then draw it in
  `drawFoldedTool` (`src/studio/studio_ui.cpp`).
- **Following the end.** `App::followEnabled()` is a latch the reader owns; a wheel
  turn or a scrollbar drag sets it, `ui::scrollToBottom()` runs every frame while
  it is on. Content arriving never touches it -- see the studio guide for the frame
  trace that killed three earlier designs.
- **Layout.** `studio/design/layout.{h,cpp}` is a tiny row/col solver;
  `computeFrame` (`studio_ui.cpp`) is the whole window as nested nodes, so a band
  is moved by editing that one function. `studio/design/tokens.{h,cpp}` is the
  type/space/radius ladder -- a hard-coded pixel value in a draw call is a bug.
- **Chrome that is not the view model.** `studio/design/work_clock.{h,cpp}` (turn
  length and throughput, injected timestamps, no clock in the view model; a finished
  turn freezes its length in `finalElapsedMs`, and the bar keeps showing it until the
  next turn starts), `studio/design/text_select.{h,cpp}` (what a drag covers: order,
  line range, column span -- ImGui-free, so it is tested) and
  `studio/png_writer.{h,cpp}` (`--screenshot`: stored-deflate PNG, no image
  library). `studio/ui/ui.{h,cpp}` is the widget kit; one radius, one padding.
- **Screenshots.** `proJV_studio --screenshot out.png [--frames N] [--demo-chat]
  [--expand KEY] [--scroll-up N] [--demo-stream N]` renders through the real draw
  path and writes a PNG. `--demo-chat` / `--demo-stream` supply a transcript, so an
  acceptance image never needs a model or a key.
- **Tests.** `tests/unit/test_studio_design.cpp` (tokens, layout, fitting, the
  header's button table, `work_clock`) and `tests/unit/test_png_writer.cpp`. None of
  them include ImGui, so they run without a GPU or a window.

## 13. Memory, the daily assistant and the desktop

- **`update_memory` / `[MEMORY]`.** `src/tools/agent/memory_tool.cpp` owns the file
  format, the caps and the tool; `SessionRuntime::refreshMemoryBlock()` reads it
  once per turn and `Agent::buildChatRequest()` inserts it right after the
  capability map. The block is byte-stable for an unchanged file -- a block that
  changed every turn would break the KV prefix cache. Tests: `test_memory.cpp`.
- **The daily assistant.** `src/core/runtime/daily_routine.cpp` turns
  `projv_files/daily/routine.json` into "what should run now" (pure date logic:
  slots, `{date}`/`{week}` placeholders, `absorb`, `cleanup`, `covers`, retention)
  plus the `Driver` the studio ticks once a minute. The pane itself is an ordinary
  `SessionRuntime` with `setResident(true)` and its own database directory. The
  studio wires it in `App::ensureDaily()` / `tickDaily()`; the left column opens on its Daily card. Tests:
  `test_daily_driver.cpp`, `test_absorb_tool.cpp`.
- **Who deletes a report.** The driver used to remove absorbed children itself;
  it does not touch a report any more. The submission message lists the children
  (absolute paths, from `reportsToAbsorb()`), and the model calls `absorb_report`
  (`src/tools/agent/absorb_tool.cpp`) once, after writing the parent. That tool is
  registered only for the resident pane, only touches files under
  `daily/reports/`, and refuses a parent that is missing or empty -- the capability
  is the permission, which is why it needs no approval dialog nobody could answer.
  `cleanup: "keep"` in `routine.json` turns the deletion off and says so in the
  message. The seed `prompt.md` is upgraded in place when it is still the shipped
  text (`upgradeSeededPrompt("daily.md", ...)`); a role you rewrote is left alone
  and the pane reports the missing tool in its transcript.
- **Hidden root.** `ToolPaths::forSession(..., resident)` gives every session a
  `projv_files/daily` root that is refused both ways and left out of `describe()`,
  so the path is never named to the model. The resident pane gets it writable.
  Test: `test_tool_paths.cpp`.
- **Desktop surfaces.** `src/platform/desktop/idesktop.h` (notifier, autostart); both
  `desktop_win.cpp` and `desktop_linux.cpp` implement them. There is no tray icon:
  closing the window quits on every desktop (`WM_CLOSE` posts `WM_QUIT`,
  `SDL_WINDOWEVENT_CLOSE` ends the loop), so a window can never hide itself into a
  state where the frame loop stops answering. The studio creates the notifier in
  `main_studio*.cpp` and turns `App::takeNotify()` into a notification only while
  the window is unfocused.

## 14. The SDK assembly (`src/sdk/`, `include/projv/`)

- **Responsibility.** Let another program use the engine, and give proJV's own hosts the
  same door. Three layers, one engine: `Engine` (core/runtime) runs a turn; `Harness` is its
  only public door and owns the turn queue; `SessionRuntime` (the shell, also core/runtime)
  is what an application builds on -- role prompt, config.toml, F3/F4, the resident daily
  pane -- and owns one Harness. The TUI, the studio and `run` are three hosts of that shell.
- **Entry.** `include/projv/sdk.h` is the only public header and includes nothing from
  `src/`: an embedder compiles against that one file. `src/sdk/harness_session.cpp`
  builds the runtime (directories, persistence, the tool dial, the no-key responder),
  `harness_api.cpp` is the three ways in (`ask`/`submitAsync`/`appendImage`) plus
  `activate()`, `squad_sdk.cpp` and `daily_scheduler.cpp` are the two controllers.
- **The queue.** One worker thread per harness, one turn at a time. The engine refuses
  two concurrent turns by design (`run()` is guarded by one atomic), so the waiting
  happens here once instead of in every host. `ask()` is an item plus a wait on that
  item's own result; `submitAsync()` is the same item without the wait.
- **What it must not do.** No theme (a front-end concept), no plugin registry (an
  extension is a file), no configurable turn chain (`core/runtime/turn_driver.h` is
  private), and no second command parser: `activate()` builds a line and `submit()`
  parses it -- `session_runtime_ask.cpp` is the door that skips both.
- **Boundary.** `check_deps.py` knows an `sdk` module: it may name `core`, `client`,
  `platform` and `common`, and may NOT name `tools/` or `view/` (the assembly inside
  `SessionRuntime` registers the tools; the SDK must not reach around it).
- **Acceptance.** `tests/sdk/` -- six goal files, `ctest -L sdk`, no API key; the demos
  a reader copies from live in `examples/`. See [sdk](sdk.md).

---

Back -> [dev guide](README.md) | Recipes -> [recipes](recipes.md)

## Files that are still more than one thing

Design 11 split `agent.cpp` into four translation units, `session_runtime.cpp` into
four (including the `session_runtime_tools.cpp` assembly point) and `view_model.cpp`
into two (derivation and serialization). Three files were left whole on purpose,
because a mechanical split needs a first step that has not been done:

- `src/client/deepseek.cpp` — the SSE half shares a `ctx` struct and three marker
  tables with the request half. Those four declarations have to move into a
  `deepseek_internal.h` before the split holds.
- `src/core/agent/squad_runner.cpp` — eight file-local helpers (`strArr`, `toLower`,
  `checkEnum`, `editDistance`, `warnUnknownKeys`, `appendSquadMetric`,
  `isTrivialDeliverableImpl`, `firstLineImpl`) are used by both the loading and the
  running half.
- `src/studio/studio_app.cpp` — 107 definitions, nearly all touching ImGui state, so
  the split needs a window to test in, not just a compiler.

`scripts/dev/split_tu.py` is the tool that did the three that moved. It moves
definitions byte-identically, rebuilds the original by deletion, and refuses to
guess which top-level statements are constants.

