<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="720" alt="proJV"/>
</p>

<p align="center">
  <b>Make your C++ app agent-native.</b><br/>
  The agent runtime C++ never had: one header, one static library, no runtime to install.<br/>
  Six calls, each ten lines or fewer — and an app in this repository that runs on every one of them.
</p>

<p align="center">
  <b>English</b> | <a href="README_zh.md">简体中文</a> &nbsp;·&nbsp;
  <a href="#six-calls">Six calls</a> ·
  <a href="#embed-it">Embed it</a> ·
  <a href="#why-it-is-4-mb">Why 4 MB</a> ·
  <a href="#docs">Docs</a>
</p>

<p align="center">
  <img src="https://img.shields.io/github/actions/workflow/status/MilesKHuang/proJV/ci.yml?branch=main&amp;label=CI" alt="CI"/>
  <img src="https://img.shields.io/github/v/release/MilesKHuang/proJV" alt="Release"/>
  <img src="https://img.shields.io/github/license/MilesKHuang/proJV" alt="License"/>
  <img src="https://img.shields.io/badge/C%2B%2B-20-blue" alt="C++20"/>
  <img src="https://img.shields.io/badge/deps-curl%20%2B%20sqlite-lightgrey" alt="Deps"/>
  <img src="https://img.shields.io/badge/binary-~4%20MB-green" alt="Binary"/>
  <img src="https://img.shields.io/badge/runtime-none-brightgreen" alt="No runtime"/>
</p>

<p align="center">
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV studio: ask, watch it stream, open a tool row"/></a>
  <br/>
  <sub><b>the app in this repository</b> &nbsp;·&nbsp; running on the library this page is about</sub>
</p>

> **Nothing on this page is a mock-up.** Every code block is a program in `example/` that compiles
> and runs with no API key; every screen is the app in this repository, built from the same library.

---

## Why C++ needs this

Every LLM agent framework lives in Python or Node. Put one in a C++ application and you inherit a
runtime, an ABI, an installer and a process model you did not choose — or you hand-write HTTP, SSE,
tool dispatch, retries, context compaction and cancellation yourself, then do it again for the
second feature.

proJV is that missing layer: **a C++20 harness that owns the whole turn** — request, stream, tools,
approval, persistence, cancellation — behind one header and one static library. Your application
owns its UI and its business logic; it does not own a turn loop.

| | |
|---|---|
| **No runtime to install** | one `.lib`/`.a` and a header; no Python, no Node, no service |
| **No ABI bridge** | the agent is C++ in your process; your types are already there |
| **No plugin registry** | extensions are files: prompts, skills, squads, themes, MCP servers |
| **No re-implementation** | the same library drives the shipped terminal app and the shipped window |

## Six calls

Each row is a whole program body, then the same capability running in the app — so the code and the
evidence sit next to each other.

### 1 · Ask

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("List the files here and summarise the project.").c_str());
}
```

> **In the app** — *`assets/p-ask.gif` to record: the composer, the answer streaming in, done.*

### 2 · A tool your program already knows how to run

```cpp
std::string room_temperature() { return "21 C"; }

projv::CustomTool tool;
tool.name        = "room_temperature";
tool.description = "Report this room's temperature. Call it when the user asks how warm it is.";
tool.run         = [](const std::string&) { return room_temperature(); };
h.use(tool);           // or cfg.customTools.push_back(tool) before construction
```

> **In the app** — *`assets/p-tool.gif` to record: the tool row appears with `room_temperature`, open it, the result shows.*

### 3 · Approval you answer, three ways

```cpp
h.onApprovalAnswer = [](const projv::ApprovalRequest& r) {
    std::printf("%s ? ", r.command.c_str());
    return projv::ApprovalAnswer::Once;     // or Deny, or Always (refused in Strict mode)
};
```

> **In the app** — *`assets/p-approval.gif` to record: `del` a file, the dialog shows the exact command, choose Always, repeat — no dialog.*

### 4 · A squad: a multi-agent workflow from a `config.json`

```cpp
h.onEvent = [](const projv::Event& e) {     // watch the debate as it happens
    if (!e.role.empty()) std::printf("[%s] %s\n", e.role.c_str(), e.text.c_str());
};
h.activate(projv::Func::Squad, h.listSquads()[0], "survey the competition");
h.waitIdle();
```

> **In the app** — *`assets/p-squad.gif` to record: `/monica` on a real folder, five role cards appear, one round finishes, the report opens.*

### 5 · A wish: the loop keeps going until the checklist is empty

```cpp
h.activate(projv::Func::Wish, "make the test suite pass without changing its assertions");
h.waitIdle();          // ask() stops after one turn; a wish does not
```

> **In the app** — *`assets/p-wish.gif` to record: `/wish …`, the TODO list filling and ticking, then "Wish stopped (todo:done)".*

### 6 · A schedule that drives it: a resident assistant

```cpp
projv::DailyScheduler daily(h, projv::parseRoutine(projv::readFileText("routine.json")), "daily");
daily.onDue = [](const projv::DueTask& t) { std::printf("due: %s\n", t.id.c_str()); };
daily.start();         // leave onDue unset and it submits t.submission itself
```

> **In the app** — *`assets/p-daily.gif` to record: 09:00 arrives, the daily pane runs its brief and writes `reports/daily/<date>.md`.*

**Three hosts, one call path:** the terminal (`proJV_tui`), the window (`proJV_studio`) and the
headless `run` subcommand (`run -p "…" --jsonl --max-turns 4`) are assemblies of the same engine,
which is why the screens above and the code beside them cannot drift apart.

## Embed it

The release archive carries the library half — header, static library and a CMake package config,
so there is nothing to clone:

```
sdk/include/projv/sdk.h                  the whole public surface, one header
sdk/lib/libprojv_lib.a | proJV_lib.lib   the engine, static
sdk/lib/cmake/projv/projv-config.cmake   find_package(projv) works
sdk/README.md                            the link line per platform
```

```cmake
find_package(projv REQUIRED)             # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

Dependencies at link time: curl (vendored on Windows, the system's on Linux). SQLite is compiled
in. The window half — Dear ImGui, SDL2 — is **not** in the library: a host draws its own interface.

## What you get beyond `ask`

| You get | Because a host needs it |
|---|---|
| a queue (`submitAsync`, `pendingCount`, `waitIdle`) | one turn at a time is the engine's rule; the waiting is not your problem |
| events (`onEvent`, `onPhase`, `onTask`, `onState`) | a UI needs progress, not a promise |
| three-state approval | a destructive command is the one thing a host must answer, not delegate |
| sessions with `/undo` (`sessions`, `openSession`, `canUndo`) | history is a product feature, not a log file |
| a tool table you fill (`builtin` dial + `customTools` + `use`) | your program knows things the model does not |
| A/B tool inheritance for squads | one lane's tools stay in that lane, or are shared on purpose |
| context that stays cheap | a byte-stable system prefix keeps the provider's cache warm ([why](docs/en/07_decisions.md)) |
| `BuiltinTools::None` | embed the engine with none of proJV's tools, if your product has its own |

## Why it is 4 MB

| Decision | Effect |
|---|---|
| **One engine, four shapes** | the TUI, the window, `run` and your program are hosts of one `Engine`; a host draws, it does not reimplement a turn |
| **Prefix caching by design** | the system prefix is byte-stable, including its message count, so a repeat turn reuses the provider's cache instead of re-buying the same tokens |
| **Extensions are files** | prompts, skills, squads, themes, python tools, MCP servers — no registry, no package manager, nothing loaded as code |

No Electron, no Node, no Python runtime, no service: a C++20 binary that links curl and SQLite. The
architecture, and what each split bought:
[docs/en/advanced/architecture.md](docs/en/advanced/architecture.md).

*`assets/p-size.gif` to record — optional: the release page beside `ls -lh` on both binaries.*

## Docs

| | |
|---|---|
| [01 build](docs/en/01_build.md) | clone → binary → package; app or SDK |
| [03 customize](docs/en/03_customize.md) | prompts, skills, squads, themes, MCP, python tools |
| [05 engine](docs/en/05_engine.md) | turns, sessions, tools, the SDK surface, the eleven demos |
| [advanced/](docs/en/advanced/architecture.md) | context budget, custom tools, turn loop, approval, squads, architecture |
| [06 reference](docs/en/06_reference.md) | commands, keys, config fields, tools |

`example/` holds eleven runnable programs, six to twenty-two lines, each answering one question and
none needing an API key. Every line of proJV — engine, terminal UI, window, this SDK — was written
by proJV itself: four hundred commits, one agent.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) · tests: `ctest --test-dir build -C Release` · the rule behind a
review comment: [docs/en/07_decisions.md](docs/en/07_decisions.md).

## License

[MIT](LICENSE)

---

<!--
  Recording notes — one GIF per capability, each next to its code block.
  -------------------------------------------------
  12-20 s, 820 px wide, looping, no audio, dark theme, real work, under ~4 MB each.
  Replace the italic placeholder under each `> **In the app**` line with:
      <img src="assets/p-XXX.gif" width="820" alt="..."/>

  p-ask.gif       studio: type the question from section 1, watch it stream, stop when done.
  p-tool.gif      terminal: ask for the temperature, the tool row `room_temperature` appears,
                  press F5 to open the returned text.
  p-approval.gif  terminal: `del` a temp file, the dialog shows the exact command, choose Always,
                  then repeat the same command -- no dialog.
  p-squad.gif     terminal or studio: "/monica tidy the docs folder", role cards appear, one
                  round completes, open the produced report.
  p-wish.gif      terminal: "/wish make the tests pass", TODO panel filling and ticking,
                  ends with "Wish stopped (todo:done)".
  p-daily.gif     studio: the daily pane fires at its slot and writes reports/daily/<date>.md.
  p-size.gif      optional: release page beside ls -lh of the two binaries.
-->
