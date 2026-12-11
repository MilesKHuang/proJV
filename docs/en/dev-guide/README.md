# proJV developer guide

> After this page you can build it, run the tests, and know which file to open
> for a given change.

## Request path

```
input box
   |  Agent::submitUserMessage
   v
Agent (src/core/agent.*)  -- session, context budget, compaction
   |  ChatRequest
   v
DeepSeekClient (src/client/deepseek.*)  -- libcurl, SSE, retries
   |  StreamCallbacks: text / thinking / tool_call
   v
Agent turn loop  -- approve? -> ToolRegistry::execute -> tool result
   |                      (or: squad phase, see below)
   v
ChatView / bubbles (src/tui/*)  <-- onEvent / onProgress
```

A squad is its own phase: after the tool phase ends, `SessionRuntime::runSkillBlocking`
constructs a `SquadRunner`, which owns a pool of role `Agent`s. Each one runs the
same turn loop the main agent runs, with the report-turn strategy values; the runner
interprets `config.json` (rounds, actions, slots, votes) and emits `[Role]` messages
into the same chat.

## Build and test

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
```

- Tests are doctest; `tests/unit/` is logic, `tests/golden/` renders FTXUI
  screens in memory (no terminal needed).
- `PROJV_BUILD_TESTS=ON` is the default; a release build ships no tests.
- CI (`.github/workflows/ci.yml`) runs the same three commands on
  `windows-latest` + `ubuntu-latest`; a `v*` tag runs `release.yml` instead,
  which also packages with CPack.

## Directory tree

```
src/
├── common/     debug log, base64, sha256, JSON helpers, shell output shaping
├── client/     DeepSeek API client, request/response models, error text
├── core/
│   ├── tool/      tool registry, path matrix (ToolPaths), diff capture slot
│   ├── context/   session, context assembler, project context, prompts, images,
│   │              token estimate, todo state
│   ├── agent/     Agent (main and role), the turn loop, the squad engine, wish, delete guard
│   ├── store/     config.toml, SQLite storage, snapshots
│   ├── runtime/   SessionRuntime, background tasks, daily routine, events
│   └── mcp/       MCP client (stdio JSON-RPC): framing, child control, config
├── view/       front-end-neutral derivation: view model, bubbles, markdown text,
│               diff rows, status readouts, approval logic, slash menu, themes
├── tools/      one directory per kind of tool: file/, shell/, web/, agent/
├── platform/
│   ├── process/   process runner + system utilities (Windows / Linux)
│   ├── system/    machine sampling (CPU, memory, load)
│   ├── desktop/   notifications and autostart
│   └── app/       CLI arguments, install shim, log files, every path helper
├── tui/        the terminal front-end (FTXUI only)
└── studio/     the GUI front-end (Dear ImGui): window, screens, design system
tests/          doctest unit tests + golden render tests
projv_files/    runtime data: theme/, pytool/, skills/ (+ config/prompts/sessions,
                which are created at first launch and never packaged)
external/       vendored deps: FTXUI, imgui (docking), SQLiteCpp, curl,
                json, toml++, loguru, doctest
```

## Dependencies

| Library | Purpose | Where |
|---------|---------|-------|
| FTXUI 7.0.3 | TUI | `external/` |
| Dear ImGui 1.93.0 (docking) | studio GUI | `external/` |
| SDL2 | studio window on Linux (IME) | system library |
| SQLiteCpp 3.3.3 | sessions | `external/` |
| libcurl 8.21.0 | HTTP | `external/` on Windows, system on Linux |
| nlohmann/json | JSON | single header |
| toml++ | config.toml | single header |
| loguru | logging | `external/loguru.cpp` |
| doctest | tests | single header |

No vcpkg / conan / npm / pip.

## Code conventions that actually matter

- **Threading.** The TUI thread owns FTXUI. Long work (API, tools, squads) runs
  on worker threads. UI callbacks (`onEvent`, `onProgress`) are called from the
  runner thread only after a join, never from a worker thread.
- **Cancellation.** `Esc` -> `Agent::cancel()` -> `ToolRegistry::cancelAll()` ->
  `IProcessRunner::Cancel()`; squads additionally use a cancel probe
  (`SquadRunner::setCancelProbe`) because the runner cannot be reached from the
  TUI directly.
- **One process runner.** `Run()` serializes the whole child-process lifetime on
  purpose. Do not turn it into a pool; concurrent workers must use in-process
  tools. See the note in `src/platform/process/iprocess_runner.h`.
- **Error format.** Tools return strings; errors start with `Error:` (or
  `[error]` inside squads) and are meant to be read by the model.
- **Test seam.** A role `Agent` accepts scripted responders
  (`setResponder` / `setResponderMulti` / `setResponderText`), so squad tests
  never touch the network.
- **Encoding.** Sources are UTF-8; MSVC builds need `/utf-8` (already set per
  target).

---

Read next -> [module map](module-map.md) | Recipes -> [recipes](recipes.md) | Authoring a squad -> [squads authoring](../user-guide/09-squads-authoring.md)

Why the code is the way it is -> [decisions](decisions.md): the twelve rules that break
something when you break them, plus the two recorded exceptions from the structure
refactor.

How the merge was done -> [agent unification](agent-unification.md): the measured plan
for folding the old role class into `Agent`, what each step cost, and the shape the turn
loop has now.

The window -> [studio](studio-gui.md): the same engine behind Dear ImGui, and the view model that keeps it identical to the TUI.

Security boundary -> [security model](security-model.md): what is checked, what is not, and why there is no sandbox.

Using the engine from another program -> [sdk](sdk.md): `include/projv/sdk.h`, the six goal files in `examples/`, and the two dials (how strict, who answers).
