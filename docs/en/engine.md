# Work on the engine

One engine, one door, one shell:

```
projv_harness/          the library — everything a host links
  include/projv/sdk.h   the public header (includes nothing from the tree)
  sdk/                  Harness (the door) + the shell-facing state/mappers/controllers
  core/runtime/         Engine: turn loop, sessions, tools assembly, prompts, daily
  core/agent/           Agent, the one turn loop, roles, squads, wish
  core/tool + tools/    the tool table and the tools themselves
  view/                 the shared derivation the front-ends paint
application/            the hosts: tui/, studio/ (and projv_files/, their data)
example/                eleven runnable demos, 01_ask … 11_daily
```

`Engine` runs a turn. `Harness` is the only door to it: it owns the queue, the approvals, the
database and the tool table. `SessionRuntime` is the **shell** an application builds on — it
holds one `Harness` and decides what a *pane* decides (config, role, resident/daily). The TUI,
the window and `run` are three hosts of that shell.

## Use it before you read it

```bash
cmake --build build --config Release --target projv_demos
build/example/Release/01_ask          # no key needed: demoConfig() answers for itself
build/example/Release/07_sessions sk-...   # the same program over real HTTP
```

| Open this to see | File |
|---|---|
| the whole API in six lines | `example/01_ask.cpp` |
| events while a turn runs | `example/02_stream.cpp` |
| a host tool the model calls | `example/03_tool.cpp` |
| approval, three answers | `example/04_approve.cpp` |
| the state a status bar paints | `example/05_state.cpp` |
| context the host supplies | `example/06_context.cpp` |
| sessions, databases, undo | `example/07_sessions.cpp` |
| background tasks reporting themselves | `example/08_tasks.cpp` |
| cancel mid-turn | `example/09_cancel.cpp` |
| a squad from a host's tool table | `example/10_squad.cpp` |
| a schedule that drives a harness | `example/11_daily.cpp` |

`example/README.md` has the same table with the one sentence that explains each.

## Where to change what

| You want | File | Test that will tell you |
|---|---|---|
| how a request is built (prefix, blocks, tools) | `core/agent/agent_request.cpp` | `test_agent_request` |
| what happens after a round (continue / stop) | `core/runtime/engine_turn_chain.cpp` (`drive*`), `turn_driver.h` | `test_turn_driver` |
| approval policy (what is dangerous) | `core/tool/delete_guard.cpp`, `agent_side.cpp` | `test_delete_guard`, `test_approval_policy` |
| a new builtin tool | `tools/<kind>/…` + one line in `core/runtime/engine_tools.cpp` | `test_capabilities` |
| the session/prompt assembly | `core/context/`, `core/runtime/engine*.cpp` | `test_session_init`, `test_prompt_*` |
| the SDK's surface | `include/projv/sdk.h` + `sdk/` | `tests/sdk/*_goal.cpp` |
| squads | `core/agent/squad_runner*.cpp` | `test_squad_*` |

## The SDK in one screen

```cpp
projv::Harness h(projv::demoConfig());          // or a full HarnessConfig
h.onEvent   = [](const projv::Event& e) { /* text, tools, notices */ };
h.onApproval= [](const projv::ApprovalRequest& r) { return true; };   // or an enum: Deny/Once/Always
std::string a = h.ask("…");                     // blocking, one turn, no command parsing
h.submitAsync("…"); h.waitIdle();               // queued
h.activate(projv::Func::Squad, h.listSquads()[0], "topic");          // canonical command line
```

`ask()` is a conversation turn; **only** `activate()` builds a command string, and `submit()`
stays the single parser. Approval is two dials: `approvalMode` (how strict) and `onApproval*`
(who answers).

## Before you call it done

```bash
ctest --test-dir build -C Release                     # 21 targets: 5 modules + copy probe + 15 sdk goals
python scripts/dev/check_deps.py                      # module boundaries (two roots since the split)
python scripts/dev/check_includes.py                  # every quoted include resolves
python scripts/dev/check_tests.py                     # every header is reachable from a test
scripts/dev/baselines.py --check                      # event stream, view model, request shape, counts
```

A behaviour change must move one of those baselines on purpose. A change that claims to be
neutral must leave all four identical — that is the cheapest review there is.

## Two invariants this code keeps

- **`IProcessRunner`: one child at a time per runner, one owner per runner.** The TUI and the
  shell own one; the studio one per pane; a squad worker its own. Turning that into a pool is
  how one pane's Escape cancels another pane's build.
- **The engine never names a front-end.** `check_deps` enforces it; `Engine` may include `core`,
  `client`, `platform`, `common`, and nothing from `application/`.
