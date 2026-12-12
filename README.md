<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="720" alt="proJV"/>
</p>

<p align="center">
  <b>Make your C++ app agent-native.</b><br/>
  The agent runtime C++ never had: one header, one static library, no runtime to install.<br/>
  Use the app, or embed the engine that runs it.
</p>

<p align="center">
  <b>English</b> | <a href="README_zh.md">简体中文</a> &nbsp;·&nbsp;
  <a href="#what-you-can-achieve">What you can achieve</a> ·
  <a href="#how-to-start">How to start</a> ·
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
  <sub><b>the window</b> &nbsp;·&nbsp; ask, watch the answer stream, open a tool row</sub>
</p>

> **Nothing on this page is a mock-up.** Every screen is this repository's app; every code line is
> from a program in `example/` that compiles and runs with no API key. Both are the same engine.

---

## What you can achieve

### Work until it is done, not until it answers

`/wish` gives the agent a goal instead of a question. It writes its own checklist, decides the open
questions itself, and keeps taking turns until that checklist is empty — the difference between
"suggest a fix" and "the fix is in, the tests pass".

> *`assets/p-wish.gif` to record: `/wish make the tests pass without changing assertions`, the TODO
> panel filling and ticking, ending at "Wish stopped (todo:done)".*

### A team, not a prompt

Five squads ship: a round table, a research swarm, an expert vote, a dev/test pair, a tidy-up. A
squad is a `config.json` plus one markdown prompt per role — you watch the roles argue in the
transcript and read the report they leave on disk.

> *`assets/p-squad.gif` to record: `/monica tidy the docs folder`, five role cards appear, one round
> finishes, the report file opens.*

### It can use your code

A function your program already has, a name and one sentence, and the model calls it when the
question needs it — the result comes back into the transcript as a tool row you can open.

> *`assets/p-tool.gif` to record: ask for the temperature, the `room_temperature` row appears, press
> F5 to open the returned text.*

### Nothing destructive happens behind your back

Deletes, overwrites and pushes stop at a dialog that shows the exact command, and "always allow"
remembers that one command and nothing else — strict mode refuses even that.

> *`assets/p-approval.gif` to record: delete a file, the dialog shows the command, choose Always,
> repeat the same command — no dialog.*

### History you can keep, and undo

Each session is a database; sessions list with titles, reopen with their full history, and `/undo`
puts the workspace files back the way they were before the last turn.

> *`assets/p-sessions.gif` to record: F4 opens the session list, reopen an old one, then `/undo`
> after an edit.*

### A resident assistant

Point `routine.json` at a time of day and a prompt; the daily pane fires on time and writes its
report to `reports/daily/<date>.md`, in its own day database.

> *`assets/p-daily.gif` to record: the daily pane firing at its slot and writing the report.*

---

## How to start

### Use the app

1. Download the archive for your platform from [Releases](https://github.com/MilesKHuang/proJV/releases)
   and unpack it — keep the executable next to `projv_files/`; that pair is the installation.
2. Run `proJV_tui` in a terminal, or double-click `proJV_studio`.
3. Paste your DeepSeek API key into the dialog that greets you. That is the only setup step: the
   squads, the themes, the python tool and the schedule are already in the box.

`/` is the command menu, `F2` is settings, `F4` opens past sessions. What appears on first run, and
the three things that go wrong: [docs/en/02_first_run.md](docs/en/02_first_run.md).

### Use the SDK

The release archive carries the library half — `sdk/include/projv/sdk.h`, the static library, and a
CMake package config — or vendor this repository and `add_subdirectory(projv)`. Then, in seven lines:

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("List the files here and summarise the project.").c_str());
}
```

That is a whole turn: request, stream, tool calls, retries, persistence. What it does *not* do is
decide what your application decides — approval, UI, which sessions to show, which tools to add.

```cmake
find_package(projv REQUIRED)             # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

Go deeper in this order: `example/01_ask.cpp` (the program above) → `example/03_tool.cpp` (a host
tool) → `example/04_approve.cpp` (three answers) → `example/10_squad.cpp` (multi-agent) →
`example/11_daily.cpp` (a schedule). Eleven programs, six to twenty-two lines, each answering one
question, none needing a key. Then [docs/en/05_engine.md](docs/en/05_engine.md) for the map, and
[docs/en/advanced/](docs/en/advanced/architecture.md) for the mechanisms.

Dependencies at link time: curl (vendored on Windows, the system's on Linux); SQLite is compiled in.
The window half — Dear ImGui, SDL2 — is **not** in the library: a host draws its own interface.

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
| [02 first run](docs/en/02_first_run.md) | unzip → key → working, and what appears on first run |
| [03 customize](docs/en/03_customize.md) | prompts, skills, squads, themes, MCP, python tools |
| [04 front-end](docs/en/04_front_end.md) | where to change the TUI or the window |
| [05 engine](docs/en/05_engine.md) | turns, sessions, tools, the SDK surface |
| [advanced/](docs/en/advanced/architecture.md) | context budget, custom tools, turn loop, approval, squads, architecture |
| [06 reference](docs/en/06_reference.md) | commands, keys, config fields, tools |

Every line of proJV — engine, terminal UI, window, this SDK — was written by proJV itself: four
hundred commits, one agent.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) · tests: `ctest --test-dir build -C Release` · the rule behind a
review comment: [docs/en/07_decisions.md](docs/en/07_decisions.md).

## License

[MIT](LICENSE)

---

<!--
  Recording notes — one GIF per capability, in the order they appear above.
  -------------------------------------------------
  12-20 s, 820 px wide, looping, no audio, dark theme, real work, under ~4 MB each.
  Replace the italic placeholder under each heading with:
      <img src="assets/p-XXX.gif" width="820" alt="..."/>

  p-wish.gif      terminal: "/wish make the tests pass without changing assertions", TODO panel
                  filling and ticking, ends with "Wish stopped (todo:done)".
  p-squad.gif     "/monica tidy the docs folder": five role cards appear, one round completes,
                  open the produced report.
  p-tool.gif      ask for the temperature, the `room_temperature` tool row appears, F5 opens the
                  returned text.
  p-approval.gif  delete a file, the dialog shows the exact command, choose Always, repeat the same
                  command -- no dialog.
  p-sessions.gif  F4 opens the session list, reopen an old session, then "/undo" after an edit.
  p-daily.gif     the daily pane fires at its slot and writes reports/daily/<date>.md.
  p-size.gif      optional: the release page beside ls -lh of the two binaries.
-->
