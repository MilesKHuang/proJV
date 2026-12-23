# 05 · Engine: the manual

The engine is one library with one door and one shell. This page is the manual: what each part
is, what each example shows, and where to go deeper when you need to change a mechanism rather
than call one.

## 1. The layers

```
projv_harness/include/projv/sdk.h   the public header (includes nothing from the tree)
projv_harness/sdk/                  Harness = the door. SessionRuntime = the shell (first host)
projv_harness/core/runtime/         Engine: turn loop, sessions, tools assembly, prompts, daily
projv_harness/core/agent/           Agent, the one turn loop, roles, squads, wish
projv_harness/core/tool + tools/    the tool table, and the tools themselves
projv_harness/core/context|store/   prompts, memory, skills, compaction, database, snapshots
projv_harness/view/                 the derivation the front-ends paint
projv_harness/{client,platform,common}/  DeepSeek HTTP, OS services, small utilities
application/{tui,studio}/           the two hosts
```

| Part | In one sentence |
|---|---|
| `Engine` | runs a turn: build the request, stream it, execute tools, decide whether to continue, persist |
| `Harness` | the only door to an `Engine`: one queue, one worker, approvals, the database, the tool table, the callbacks |
| `SessionRuntime` (shell) | what an *application* decides: config, role prompt, resident/daily pane, sessions dir, the values a UI paints |
| `Agent` | one loop with strategy as data (`TurnPolicy`, `TurnParams`); roles and squad workers are the same class with different values |
| `view` | the single derivation from a session to what a user reads |

`Engine` never names a front-end (enforced by `check_deps`). `Harness` is what a host outside this
repository uses. `SessionRuntime` is what a host *inside* it uses — the TUI, the window and `run`.

## 2. The examples, one line each

Build them with `cmake --build build --config Release --target projv_demos`; run any of them with
no key (`demoConfig()` answers for itself), or pass one and they go over real HTTP.

| # | File | What it shows | Copy it when |
|---|---|---|---|
| 01 | `example/01_ask.cpp` | the whole API in six lines: config, `ask`, print | you want an answer, nothing else |
| 02 | `example/02_stream.cpp` | `onEvent`: text deltas, tool calls, notices | you need to show progress while a turn runs |
| 03 | `example/03_tool.cpp` | a host function the model may call (`local_time`) | your program already knows something the model needs |
| 04 | `example/04_approve.cpp` | approval: `Deny` / `Once` / `Always`, `Strict` refuses `Always` | a catalog command may be destructive |
| 05 | `example/05_state.cpp` | the snapshot a status bar paints: phase, tokens, TODO, wish | you are drawing chrome |
| 06 | `example/06_context.cpp` | a role and context blocks the host supplies, in the engine's order | you are embedding it in a product with its own house rules |
| 07 | `example/07_sessions.cpp` | one database per session, `openSession`, `canUndo` | you need history |
| 08 | `example/08_tasks.cpp` | a background task's report arrives by itself | you run long commands |
| 09 | `example/09_cancel.cpp` | `cancel()` mid-turn, and what you get back | you have a stop button |
| 10 | `example/10_squad.cpp` | a squad over YOUR tool table (path B) | you orchestrate several agents |
| 11 | `example/11_daily.cpp` | a schedule that drives a harness (`dbDays == 0` = one database) | you want a resident assistant |

`example/README.md` repeats this as the thing you read while the demo runs.

## 3. The API, as a manual

```cpp
projv::HarnessConfig cfg;
cfg.apiKey = key;  cfg.workspace = "D:/proj/a";      // instance identity, fixed
cfg.dirs = projv::projvFilesExample();                // what the app's projv_files looks like
cfg.persistToDisk = false;                            // false: no database, no sessions dir
cfg.builtin = projv::BuiltinTools::All;               // All | ReadOnly | None (customTools still register)

projv::Harness h(cfg);
if (!h.ok()) return 1;                                // h.error() says why
```

| Call | Meaning |
|---|---|
| `h.ask(text)` | one conversation turn, blocking, **no command parsing**; empty on failure, `askError()` explains |
| `h.submitAsync(text)` + `h.waitIdle()` | queue a line; the harness drains the queue one turn at a time |
| `h.activate(Func::Squad, info, "topic")` | build the canonical command line from an object the engine listed, then hand it to the one parser |
| `h.appendImage(path, prompt)` | attach an image to the next turn |
| `h.onEvent` / `onNotice` / `onPhase` / `onState` / `onTask` | what is happening (turn thread; post, do not paint) |
| `h.onApproval` (bool) or `h.onApprovalAnswer` (`Deny`/`Once`/`Always`) | who answers a destructive command |
| `h.sessions()` / `openSession()` / `canUndo()` / `newChat()` | history |
| `h.state()` / `todo()` / `tasks()` / `transcriptSince(id)` | the values a UI paints |
| `h.cancel()` / `turns()` / `pendingCount()` / `turnFailed()` | control and polling |
| `h.listSquads()` / `listSkills()` / `use(tool)` | what is installed, and adding a host tool mid-session |
| `h.squadRun()` | the squad run in flight: `running`, the squad's name, its topic, and the `runId` ("squad-<epoch-ms>") stamped on every message the run writes (`ChatItem::squadRunId`) |

`h.squadRun()` is a read-only snapshot (`projv::SquadRunView`). One session runs at most one squad
at a time, so it describes the current run, not history: all fields are set from the moment the
run starts until it ends (done, cancelled, failed or with no events at all), and empty while
nothing runs.

Two dials are separate and must stay so: `approvalMode` (how strict the policy is) and
`onApproval*` (who answers). `ask()` never goes through the slash layer; only `activate()` builds a
command string; `submit()` is the single parser.

## 4. When the manual is not enough: change a mechanism

| You want to change | Start at | Test that will tell you |
|---|---|---|
| how a request is assembled (prefix, blocks, tools) | `core/agent/agent_request.cpp` | `test_agent_request` |
| what happens after a round (continue or stop) | `core/runtime/engine_turn_chain.cpp` (`drive*`), `turn_driver.h` | `test_turn_driver` |
| what counts as a dangerous command | `core/tool/delete_guard.cpp` + `agent_side.cpp` (`awaitApproval`) | `test_delete_guard`, `test_approval_policy` |
| a new builtin tool | `tools/<kind>/…` + one line in `core/runtime/engine_tools.cpp` | `test_capabilities` |
| the session/prompt assembly | `core/context/`, `core/runtime/engine*.cpp` | `test_session_init`, `test_prompt_*` |
| the shell's policy (config, roles, resident pane) | `core/runtime/session_runtime.cpp` | `test_shell` |
| a squad's engine | `core/agent/squad_runner*.cpp` | `test_squad_*` |
| the SDK surface itself | `include/projv/sdk.h` + `sdk/` | `tests/sdk/*_goal.cpp` |

Where each mechanism is explained in full: the headers are the design record — `agent.h` (one
loop, strategy as data), `engine.h` (the turn orbit), `session_runtime.h` (a shell's surface),
`harness_impl.h` (the queue and the mappers), `turn_driver.h` (the ordered chain). Read the
header's comment before the code; every one of them says why it exists, not just what it does.

The rules a change must keep — module boundaries, one runner per owner, the baseline gate, the
`render from the view model` rule — are in [07_decisions](07_decisions.md), one clause each.

### Three mechanisms explained end to end

Pages that answer *when* and *why*, not *where* — read one before changing the thing it describes:

| Page | Answers |
|---|---|
| [advanced/context](advanced/context.md) | **why the context is cheap**: the fixed prefix and why its length is fixed, the 90/95% gates, what compaction keeps, what to put where |
| [advanced/tools](advanced/tools.md) | **tools the host adds**: the route from your function to the model, and the five places a tool disappears |
| [advanced/turn_loop](advanced/turn_loop.md) | how a turn actually runs: the outer loop and its five drivers, the inner loop's nine steps, where the two loops meet |
| [advanced/approval](advanced/approval.md) | the approval chain: what counts as dangerous, what the session asks, who answers, where "always" is remembered |
| [advanced/squad_engine](advanced/squad_engine.md) | the squad interpreter: how roles are built, the A/B tool paths, rounds and votes, when a run ends |
| [advanced/architecture](advanced/architecture.md) | the shape of the software: one engine / one door / one shell, what the split bought, and the four invariants that cost the most to learn |

Everything else about behaviour is in the code's own comments — start with the header of the file
you are about to change; each one says why it exists.

## 5. Before you call it done

```bash
ctest --test-dir build -C Release                 # 21 targets: 5 modules + copy probe + 15 sdk goals
python tests/baseline/run.py --check              # event stream, view model, request shape, counts
```

A behaviour change moves one baseline on purpose. A change that claims to be neutral leaves all
four identical. Which test covers what: [08_test_map](08_test_map.md).
