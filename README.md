<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="720" alt="proJV"/>
</p>

<p align="center">
  <b>Make your C++ app agent-native.</b><br/>
  The agent runtime C++ never had: one header, one static library, no runtime to install.<br/>
  Build your agent in ten lines — and ship a real one on top of it.
</p>

<p align="center">
  <b>English</b> | <a href="README_zh.md">简体中文</a> &nbsp;·&nbsp;
  <a href="#ten-lines">Ten lines</a> ·
  <a href="#beyond-ask">Beyond ask</a> ·
  <a href="#embed-it">Embed it</a> ·
  <a href="#proof-it-ships">Proof it ships</a> ·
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
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV: ask, watch it stream, open a tool row"/></a>
  <br/>
  <sub><b>the app that runs on it</b> &nbsp;·&nbsp; the same library this page is about</sub>
</p>

> Every line of code in proJV — the engine, the terminal UI, the window, this SDK — was written by
> proJV. Four hundred commits, one agent, no human typing.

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
| **No re-implementation** | the same library drives a shipped terminal app and a shipped desktop app |

*`assets/tour-sdk.gif` — to record: `example/01_ask` with no key (canned reply), then with one.*

## Ten lines

The whole integration, from nothing to an answer:

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("List the files here and summarise the project.").c_str());
}
```

Everything below is the same harness, and each block is the whole program body.

**A tool your program already knows how to run** — the model decides when to call it:

```cpp
std::string room_temperature() { return "21 C"; }

projv::CustomTool tool;
tool.name        = "room_temperature";
tool.description = "Report this room's temperature. Call it when the user asks how warm it is.";
tool.run         = [](const std::string&) { return room_temperature(); };
h.use(tool);           // or cfg.customTools.push_back(tool) before construction
```

**Approval you answer, three ways:**

```cpp
h.onApprovalAnswer = [](const projv::ApprovalRequest& r) {
    std::printf("%s ? ", r.command.c_str());
    return projv::ApprovalAnswer::Once;     // or Deny, or Always (refused in Strict mode)
};
```

**A squad** — a multi-agent workflow whose roles and rounds live in `config.json`:

```cpp
h.onEvent = [](const projv::Event& e) {     // watch the debate as it happens
    if (!e.role.empty()) std::printf("[%s] %s\n", e.role.c_str(), e.text.c_str());
};
h.activate(projv::Func::Squad, h.listSquads()[0], "survey the competition");
h.waitIdle();
```

**A wish** — the turn loop keeps going until the agent's own checklist is empty:

```cpp
h.activate(projv::Func::Wish, "make the test suite pass without changing its assertions");
h.waitIdle();          // ask() stops after one turn; a wish does not
```

**A schedule that drives it** — a resident assistant:

```cpp
projv::DailyScheduler daily(h, projv::parseRoutine(projv::readFileText("routine.json")), "daily");
daily.onDue = [](const projv::DueTask& t) { std::printf("due: %s\n", t.id.c_str()); };
daily.start();         // leave onDue unset and it submits t.submission itself
```

## Beyond `ask`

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

## Proof it ships

A library with no product on top of it is a promise. This one drives three hosts, all in this
repository.

**A terminal agent.** Streaming answers, tool rows you can open, diffs, a TODO checklist, a squad
dock, nine themes, `/wish`.

*`assets/tour-tui.gif` — to record: a task, the stream, F5 on a tool row, then `/wish`.*

**A desktop window.** The same session in Dear ImGui: fold rows, drag panes, a right-hand dock.
Same engine, same transcript, same shortcuts.

*`assets/tour-studio.gif` — to record: ask, open the dock, switch the theme.*

**Headless**, for scripts and CI — one prompt in, a JSONL event stream out:

```bash
proJV_tui run -p "review the diff in example/" --jsonl --max-turns 4
```

*`assets/tour-squad.gif` — to record: `/monica` on a real folder, five roles argue, the report lands.*

## Why it is 4 MB

The same three decisions that make it embeddable make it small:

| Decision | Effect |
|---|---|
| **One engine, four shapes** | the TUI, the window, `run` and your program are hosts of one `Engine`; a host draws, it does not reimplement a turn |
| **Prefix caching by design** | the system prefix is byte-stable, including its message count, so a repeat turn reuses the provider's cache instead of re-buying the same tokens |
| **Extensions are files** | prompts, skills, squads, themes, python tools, MCP servers — no registry, no package manager, nothing loaded as code |

No Electron, no Node, no Python runtime, no service: a C++20 binary that links curl and SQLite. The
architecture, and what each split bought:
[docs/en/advanced/architecture.md](docs/en/advanced/architecture.md).

## Docs

| | |
|---|---|
| [01 build](docs/en/01_build.md) | clone → binary → package; app or SDK |
| [03 customize](docs/en/03_customize.md) | prompts, skills, squads, themes, MCP, python tools |
| [05 engine](docs/en/05_engine.md) | turns, sessions, tools, the SDK surface, the eleven demos |
| [advanced/](docs/en/advanced/architecture.md) | context budget, custom tools, turn loop, approval, squads, architecture |
| [06 reference](docs/en/06_reference.md) | commands, keys, config fields, tools |

`example/` holds eleven runnable programs, six to twenty-two lines, each answering one question and
none needing an API key.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) · tests: `ctest --test-dir build -C Release` · the rule behind a
review comment: [docs/en/07_decisions.md](docs/en/07_decisions.md).

## License

[MIT](LICENSE)

---

<!--
  Recording notes (for the person making the GIFs)
  -------------------------------------------------
  12-20 s each, 820 px wide, looping, no audio, dark theme, real work. Under ~4 MB per file so
  GitHub plays them inline. Replace the italic placeholder line with:
      <img src="assets/tour-XXX.gif" width="820" alt="..."/>

  tour-sdk.gif     two panes: example/01_ask without a key (canned reply), then with a real one.
  tour-tui.gif     terminal: type a task, let it stream, press F5 on the read_file row, then /wish.
  tour-studio.gif  window: same question in the composer, open the right dock, click a theme card.
  tour-squad.gif   "/monica tidy the docs folder": five role cards appear, one round finishes, the
                   report file opens.
-->
