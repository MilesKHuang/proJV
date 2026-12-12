# Embedding proJV: the SDK (`projv::sdk`)

> After this page you can put proJV's engine inside another program: one call for an
> answer, events while it works, your own tools, your own directories, and a schedule
> that drives it. Everything here is `#include <projv/sdk.h>` and nothing else.

## What this is

There is one engine. It runs proJV's terminal UI, proJV's window, and any host that
links `projv::sdk`; the three differ in what they assemble, not in what runs a turn.
The public header is `include/projv/sdk.h` and it includes nothing from `src/` -- a
host compiles against that one file.

Three layers, and the names say which is which: `Engine` runs a turn (factory, turn loop,
events, cancellation, persistence, tools, resources); `projv::Harness` is its only door --
it turns a `HarnessConfig` into what the engine takes, owns the one turn queue, and maps the
engine's events out; `SessionRuntime` is the **shell** an application builds on top (which
role prompt, `config.toml`, F3, the resident daily pane). proJV's own TUI, its window and its
`run` subcommand are three hosts of the same shell, which is why the shell is also the
worked example.

## The smallest thing that works

This is the whole surface you need. It is four lines, and it is `examples/ask.cpp`
verbatim (build it, run it with no key):

```cpp
#include <projv/sdk.h>
int main(int argc, char** argv) {
    projv::Harness h({.apiKey = argv[1], .workspace = "."});
    std::printf("%s\n", h.ask("Hello proJV").c_str());
}
```

Everything else on this page is optional: the events, the approval callback, your own
tools, your own directories. A host that wants none of it never mentions them.

The longer form below is the same thing with an in-process fake, which is how a program
runs without an API key (CI, an example, a test):

```cpp
projv::HarnessConfig cfg;
cfg.workspace = ".";
cfg.testResponder = [](const std::vector<projv::TestMessage>&) {
    return projv::TestReply("hi from proJV");
};
projv::Harness h(cfg);
const std::string answer = h.ask("Hello proJV");
```

`ask()` is a conversation turn and nothing else: it does NOT go through the
slash-command layer, so `h.ask("/usr/bin is gone, why?")` is a question. The command
language is reached through `activate()` (below), which builds a canonical line out of
values the engine itself listed and hands it to the one parser.

## The three ways in

| call | what it does | when it returns |
|---|---|---|
| `ask(text)` | one turn, blocking, no parsing | when the turn is over; the assistant's prose |
| `submitAsync(text)` | queue a line | immediately; `pendingCount()` shows the rest |
| `appendImage(path, prompt)` | attach an image to a turn | when that turn is over |

All three go through one queue per harness, one turn at a time -- the engine runs one
turn per session by design. `waitIdle()` waits for the queue to drain;
`cancel()` is the Esc key.

```cpp
h.submitAsync("write a.txt");         // starts now
h.submitAsync("check it is deleted"); // queued behind it
h.submitAsync("now delete a.txt");    // queued behind that
h.waitIdle();
```

## Commands: `activate()`

```cpp
for (const projv::SquadInfo& s : h.listSquads())
    h.activate(projv::Func::Squad, s, "survey the competitors");   // "/<name> survey ..."
for (const projv::SkillInfo& s : h.listSkills())
    h.activate(projv::Func::Skill, s, "rewrite this paragraph");   // "/skill <name> ..."
h.activate(projv::Func::Wish, "refactor the module");              // "/wish ..."
h.activate(projv::Func::Compress);                                 // "/compress"
```

The identity (`s.name`) comes from what the engine scanned, so it cannot be mistyped,
and the payload is escaped so it can never become a command of its own. `submit()`
stays the only parser: `activate()` is a builder, not a second syntax.

## Events and approval

```cpp
h.onEvent = [](const projv::Event& e) {
    if (e.kind == projv::EventKind::TextDelta) fputs(e.text.c_str(), stdout);
    if (e.kind == projv::EventKind::ToolCall)  printf("\n[tool] %s\n", e.name.c_str());
};
h.onApproval = [](const projv::ApprovalRequest& r) {
    return ask_the_user(r.command);   // called ON THE TURN THREAD: the turn waits
};
```

Two dials, deliberately separate:

| dial | question it answers | where |
|---|---|---|
| `HarnessConfig::approvalMode` | how strict the policy is (`Strict`/`Balanced`/`Loose`) | config |
| `onApproval` | who answers when the policy asks | callback |

No `onApproval` means the policy's own answer (yes). Callbacks fire on the thread that
runs the turn -- with `ask()` that is your thread, with `submitAsync()` it is the
harness's worker. Do not touch a UI from inside one; post and return.

## Directories, persistence, tools

Every path is optional, and an **empty field is a subsystem that is off** -- not "fall
back to the folder next to the exe", because that fallback is how a library silently
writes into the program that loaded it.

```cpp
projv::HarnessConfig cfg;
cfg.workspace = "D:/proj/a";                       // instance identity, fixed
cfg.dirs      = projv::projvFilesExample("D:/proj/a/projv_files"); // the app's layout
cfg.persistToDisk = true;                          // false = no database at all
cfg.snapshots     = false;                         // /undo, off by default
cfg.builtin       = projv::BuiltinTools::ReadOnly;  // All | ReadOnly | None
cfg.customTools.push_back({
    "get_local_time", "Return the current local time.", {},
    [](const std::string&) { return now_string(); }});
```

- `BuiltinTools` decides proJV's own tools: `All`, `ReadOnly` (reads + web + the
  read-only fan-out), `None` (nothing). `customTools` are registered whatever the dial
  says -- they are the host's, not proJV's.
- `persistToDisk = false` hands the agent a no-op sink and creates no sessions
  directory. `loadSession()` needs `true`.
- `cfg.loadFromFile("config.toml")` fills the config from a file first; fields set in
  code afterwards win.
- `Logging{Logging::Kind::None}` (the default) writes nothing. `File` adds one log file,
  process-wide and idempotent.
- Two harnesses on two workspaces share nothing: their own tool table, their own
  process runner, their own database. `workspace` is fixed for a harness's lifetime --
  switching means a new instance.

### Squad workers: where their tools come from

| path | config | a worker's table |
|---|---|---|
| A (default) | `shareCustomToolsWithChildren = false` | rebuilt at the worker's boundary; it does **not** inherit `customTools` |
| B | `shareCustomToolsWithChildren = true` | forwards the harness's table, so it does |

A is what the app wants (one lane's tools belong to that lane). B is what a host that
supplies a single tool table wants. Both are covered by
`tests/unit/test_sdk_tool_paths.cpp`.

## Driving several agents without a harness

```cpp
projv::ToolTable tools;
tools.registerTool({"report_numbers", "report a range", {}, fn});
projv::SquadRunner sr(cfg, &tools, "shared context");
sr.onEvent = [](const projv::SquadRoleEvent& e) { /* role | kind | text */ };
sr.run("counting", "count 1..10");
```

No session, no database, no turn loop of the host's: `ToolTable` + `SquadRunner` is the
orchestrator as a library (this is `tests/sdk/e6_squad.cpp`, which asserts that the
three workers' ranges tile 1..10 and that the supervisor's sum is 55).

## Scheduling: `DailyScheduler`

Daily is a controller, not a config field and not a second runtime. It owns the daily
root (`routine.json`, `state.json`, `reports/`, day databases), decides when a task is
due, and hands the line to a harness that does not know daily exists.

```cpp
projv::DailyRoutine routine =
    projv::parseRoutine(projv::readFileText("routine.json"));
projv::DailyScheduler daily(h, routine, "D:/proj/daily");
daily.onDue = [](const projv::DueTask& t) { h.submitAsync(t.submission); }; // optional
daily.start();   // one poll per 5 s; pollOnce(ms) is the deterministic form
```

`Routine.dbDays` has two meanings: `> 0` keeps the newest N day databases, `== 0` keeps
ONE (`db/daily.db`) and never rolls. With `onDue` unset the scheduler submits the line
it built itself.

Daily is the OUTER driver (when does a turn start). The engine's turn chain is the
INNER one (does this turn continue). `onDue` + `activate(Func::Wish, ...)` is exactly
the composition of the two.

## Where this differs from the design, and why

The design (`docs/archive/01_SDK_FRAMEWORK.md`) is the specification. Six points were
settled differently while building it; each one is a choice a reviewer can attack, so
the reasoning travels with the code.

| design | here | why |
|---|---|---|
| `HarnessDirectories` had `logs_dir` and `snapshots_dir` | dropped; gained `root`; `snapshots` is a config bool | logging is `Logging{File(path)}`, and the /undo store is keyed on the workspace, so a directory field would be a second source of truth. `root` is the writable install root the tool boundary and `[ENVIRONMENT]` need by name |
| `testResponder` was `[]{ return "text"; }` | takes the conversation, returns text **and** tool calls | E2 exists to exercise a tool and its approval; a text-only seam can never reach that path |
| the turn chain was virtual subclasses over `SessionRuntime&` | private member functions plus an ordered table | every driver reads private session state, and the design itself refuses to expose the chain to users |
| `DailyTask` was one type | `DailyTaskDef` (the file's schema) and `DueTask` (what `onDue` receives) | one is configuration, the other is an event; merging them makes the hook ask "which field is real" |
| the E5 sample submitted `t.prompt` through `activate(Wish, …)` | `DueTask::submission` carries the exact line the scheduler built | the built line names the output path and the format; the raw prompt loses both, and the report then lands nowhere |
| `model = "deepseek-pro"` | empty = the engine's default | that id does not exist; a default nobody can resolve is worse than none |

Two clauses are true in a narrower form than written, and both are deliberate. The TUI's
dialog keeps its own buttons: it answers through the shell's `approveTool()`, which parks the
question until a person clicks -- the engine's `onApprovalAnswer` is the seam underneath, and
one `awaitApproval` serves both. And the shell's surface is wider than the fifteen the plan
asked for: nine of its methods rebuild the value shapes the two front-ends already paint
(`AgentStatus`, `TodoData`, `bg_task::Snapshot`, `Message`). They return values, never engine
pointers, and they are what keeps two skins from inventing their own vocabulary.

## What the SDK does not do
- **No themes.** A theme is a front-end rendering concept; the engine uses no colour.
- **No plugins.** Everything registerable is a file (skills, squads, prompts, pytool,
  `mcp.json`). `customTools` is a host capability in your own process, and the sandbox
  for it is yours.
- **No configurable turn chain.** Whether a turn continues after a tool round, an
  image, a squad or a queued line is engine state, not a user opinion. It is an ordered
  chain internally (`core/runtime/turn_driver.h`) with no public switch.
- **No ABI promise.** v1 is source integration: `add_subdirectory(projv)` and link
  `projv::sdk`.

## The demos, and the acceptance

Two folders, two readers -- keeping them apart is what lets a demo stay small.

**`examples/` is for a person.** One file per capability, five to twenty lines, no
assertions: `ask`, `stream`, `tool`, `approve`, `squad`, `daily`. Each prints what
happened. With no key `demoConfig()` answers with a built-in canned reply, so every
demo runs anywhere; pass a key and the same file talks to the API.

```bash
cmake --build build --config Release --target projv_demos
build/examples/Release/ask              # the canned answer
build/examples/Release/ask sk-...       # the same program over real HTTP
```

**`tests/sdk/` is for CI.** Six goal files -- `e1_hello`, `e2_stream`, `e3_tools`,
`e3_squad_chain`, `e5_daily`, `e6_squad` -- which assert, print PASS/FAIL per check and
exit non-zero on failure. None of them needs an API key.

```bash
ctest --test-dir build -C Release -L sdk --output-on-failure
build/tests/Release/e1_hello            # one goal by hand
build/tests/Release/e1_hello sk-...     # and the same goal over real HTTP
```

## What the numbers were (2026-12-11, this machine)

Measured, not estimated. Anything that needs a live model used the key already in
`projv_files/config.toml` (passed as argv, never printed).

| Check | Result |
|---|---|
| `cmake --build build --config Release --parallel` | exit 0 |
| `ctest` | **20/20** -- 5 module executables, the studio copy probe, 14 SDK goals |
| engine doctest | 740 cases, all green |
| `check_deps` / `check_includes` / `check_tests` | 0 violations / 0 unresolved / 0 new untested |
| `gen_test_map.py --check` | up to date (101 files across 5 targets, plus the SDK goals) |
| baselines | `event_stream.jsonl`, `view_model.json`, `request_shape.jsonl` byte-identical; `counts.txt` moved only because ctest went 12 to 20 |
| e2e (`tests/e2e/run_e2e.ps1`) | ALL CHECKS PASSED, 0 failure, 224 request bodies |
| real API: `e1_hello` | 5/5 PASS, including "a question starting with `/` is answered, not parsed" |
| real API: `ask` demo | a real answer about the workspace, no fake |
| real API: `tool` demo | the model called the host's `local_time` and reported `2026-12-11 23:16:15` |
| headless (`projv run -p ... --jsonl`) | `turn_start` / `text_delta` / `usage` for one turn |
| deployed | `D:\ws\projv_tui.exe` and `projv_studio_new.exe`, both carrying this build |

Two defects the new goals found, both fixed: `BuiltinTools::None` still registered the
capability tools (the dial was a filter over a table that had already been assembled), and
`sessions()` listed other sessions' databases for a harness that does not persist.

## See also

- `include/projv/sdk.h` -- the surface, with the reasoning per field.
- `src/sdk/` -- the assembly, the queue, the mappings, the two controllers.
- `docs/en/dev-guide/decisions.md` -- the rules a change has to keep.
- `tests/unit/test_sdk*.cpp` -- the seams, pinned.
