<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="900" alt="proJV"/>
</p>

<p align="center">
  <b>Ten lines turn your C++ application into an agent-native app.</b><br/>
  One header, one static library, no runtime to install.<br/>
  One engine drives two front-ends — TUI and GUI, Windows and Linux, unpack and run.
</p>

<p align="center">
  <a href="README_zh.md">简体中文</a> | <b>English</b> &nbsp;·&nbsp;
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
  <b>Now the core supports Android</b> — the phone app built on this engine lives in
  <a href="https://github.com/MilesKHuang/android-projv">android-projv</a>.
</p>

<p align="center">
  <img src="assets/hero.gif" width="900" alt="proJV window: one question, the tool rows running, the answer arriving"/>
  <br/>
  <sub><b>the window</b> &nbsp;·&nbsp; ask → it reads files and runs commands on its own → the answer streams in</sub>
</p>

> **Nothing on this page is a mock-up.** Every screen is the app in this repository; every code line is
> from a program in `example/` that compiles, runs and needs no API key. Both are the same engine.

### Why C++, why DeepSeek, why files

- **C++** — no runtime; and we believe agents will end up in all kinds of devices, where C++ is the
  common low-level language.
- **Only DeepSeek** — DeepSeek only for now, because among the models we compared it gives the most
  capability per yuan. More providers **may** come later.
- **Files over rebuilds** — in C++ the rebuild and the deploy are the real cost, so prompts, skills,
  squads, themes, tools and schedules are files read at run time. Complex behaviour is switched on by
  editing one file.

---

## What you can achieve

### Finish the wish, not just answer it

`/wish` gives the agent a goal: it writes its own checklist, makes the implementation decisions, and
keeps going until the TODO list is done — or until it truly cannot move further, when two replies in a
row without a tool call stop it.

<p align="center">
  <img src="assets/wish.gif" width="900" alt="typing the wish into the composer"/>
  <br/>
  <sub>write the wish — no need to split it into steps, it does that itself</sub>
</p>

<p align="center">
  <img src="assets/pet.gif" width="232" alt="what it built actually runs: a cat on the desktop, right-click to pet it or feed it"/>
  <br/>
  <sub>…and what it built is running on the desktop: pet it and it purrs; right-click to feed it, let it nap</sub>
</p>

### One command calls a standard multi-agent crew

`/squad` covers the common shapes: a round table, a research swarm, an expert vote, a dev/test pair, a
tidy-up. A squad is one `config.json` plus one markdown prompt per role — **multi-agent workflows
orchestrated by files alone**.

<p align="center">
  <img src="assets/squad.gif" width="900" alt="after /squad the supervisor and five workers appear"/>
  <br/>
  <sub>one command → a supervisor and five workers dividing the work</sub>
</p>

### A resident assistant

Point `routine.json` at a time of day and a prompt; the daily pane fires on its own and writes its
report to `reports/daily/<date>.md`, in its own per-day database.

```json
{
  "pane": {
    "title": "Daily"
  },
  "retention": {
    "dbDays": 7
  },
  "tasks": [
    {
      "id": "morning-brief",
      "period": "daily",
      "at": "09:00",
      "prompt": "Read last night's build and test runs, then write today's brief.",
      "instructions": "Under 300 words. Lead with anything that broke.",
      "output": "reports/daily/{date}.md",
      "cleanup": "llm",
      "covers": "current"
    }
  ]
}
```

`period` is `daily`, `weekly`, `monthly` or `yearly` (those three also take `weekday`, `day`,
`month`). `output` expands `{date}`, `{month}`, `{year}` and `{week}`; `cleanup: llm` hands the old
reports to the model to prune, `keep` never deletes; `covers: current` at 09:00 means today's run,
`previous` the one before.

### Themes that switch while you watch

Set the palette however you like and switch it in one click — your workspace, your colours.

<p align="center">
  <img src="assets/theme.gif" width="900" alt="the theme panel: pick one, the colours change immediately"/>
  <br/>
  <sub>ten themes, applied instantly, every colour editable</sub>
</p>

### The basics are built in, not outsourced

| What any agent must do | How this one does it |
|---|---|
| Talk, and stream | token by token, with tool rows opening as they run — not one lump at the end |
| Read, write, search, edit code | `read_file` `write_file` `edit_file` `md_file` `format_file` `file_search` `grep_files` |
| Run commands | `exec_shell`, foreground or background; long output keeps its tail, timeouts are visible |
| Several tool calls per turn | it keeps going until the model stops calling tools, with an iteration ceiling |
| Stop at any moment | Esc stops the turn and leaves the session intact; Ctrl+D asks first if a turn is running |
| Save and resume sessions | one database per session, `F4` reopens it with its history |
| Undo file changes | `/undo` restores the workspace to the snapshot before the last turn |
| Ask before anything destructive | the dialog shows the **exact command**; "always allow" remembers that one command |
| Survive a long context | at 90% it asks for a checkpoint, at 95% it compacts — long runs do not fall over |
| Take images | `@path` or drag one in; a vision model reads it directly |
| Take your own tools | MCP (`mcp.json`, one entry per server) + `pytool/<name>/` (a python folder is a tool) |
| Three ways to run it | terminal / window / `run -p ... --jsonl` for scripts and CI |
| Unpack and go | one binary with curl and SQLite inside, on Windows and Linux |

---

## Benchmark

Terminal-Bench 2.1, 89 tasks, `deepseek-flash`.

| arm | passed | scored | pass@1 |
|---|---:|---:|---:|
| plain | 59 | 86 | 68.6% |
| wish | 58 | 81 | 71.6% |

Not a full run: the conditions were harsh (mainland China, WSL + VPN + Docker —
disconnects, broken images, timeouts, VPN drops). 8 of 89 tasks have no score,
and one plain judgement is invalid. Help completing the full run is welcome.
Details: [English](docs/en/09_benchmark.md) · [简体中文](docs/zh/09_benchmark.md).

## Platforms

| Platform | Status |
|---|---|
| **Windows x64** | The main platform — TUI, window, SDK and release packages; used and debugged daily |
| **Android** (arm64-v8a, x86_64) | Library only (no TUI, no shell); verified on a real device |
| **Linux x64** | Builds and passes the basic tests (`ctest` 22/22); not used day to day |
| **macOS** | Compiled and tested on an Apple Silicon Mac (`ctest` 22/22, the studio window opens); not used day to day |

How each one is verified, and the macOS / Android build steps:
[docs/en/10_platforms.md](docs/en/10_platforms.md).

Special thanks to 于鹏飞 (PengFei Yu): macOS compiles, passes its 22 tests and opens the
studio window thanks to his help on an Apple Silicon Mac.

## How to start

### Use the app

1. Download the archive for your platform from [Releases](https://github.com/MilesKHuang/proJV/releases)
   and unpack it — the executable and `projv_files/` must sit together; that pair *is* the installation.
2. Run `proJV_tui` in a terminal, or double-click `proJV_studio`.
3. Paste your DeepSeek API key into the dialog that greets you. **That is the only setup step**: the
   squads, themes, python tool and schedule are already in the box.

`/` is the command menu, `F2` is settings, `F4` opens past sessions. What appears on first run, and the
three failures that actually happen: [docs/en/02_first_run.md](docs/en/02_first_run.md).

### Use the SDK

The release archive carries the library half — `sdk/include/projv/sdk.h`, the static library and a
CMake package config — or vendor this repository and `add_subdirectory(projv)`. Then, in seven lines:

```cpp
#include <projv/sdk.h>

int main() {
    projv::Harness h({.apiKey = key, .workspace = "."});
    if (!h.ok()) return 1;
    std::puts(h.ask("List the files here and summarize this project.").c_str());
}
```

That is already a whole turn: the request, the stream, tool calls, retries, persistence. What it does
**not** decide for you is what your application should decide — whether approval pops up, what the
interface looks like, which sessions to show, which extra tools to offer.

```cmake
find_package(projv REQUIRED)             # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

Then read them in this order: `example/01_ask.cpp` (the program above) → `example/03_tool.cpp` (your
own tool) → `example/04_approve.cpp` (three approval answers) → `example/10_squad.cpp` (multi-agent) →
`example/11_daily.cpp` (a scheduler). Eleven programs, six to twenty-two lines, each answering one
question, none needing a key. After that,
[docs/en/05_engine.md](docs/en/05_engine.md) for the map and
[docs/en/advanced/](docs/en/advanced/architecture.md) for how the machinery turns.

Link-time dependencies: curl (the copy in this repository on Windows, the system's on Linux); SQLite is
compiled in. The window half (Dear ImGui, SDL2) is **not** in the library — a host draws its own
interface.

## Why it is 4 MB

| How | What it buys |
|---|---|
| **One engine, four shapes** | the terminal, the window, `run` and your program are all hosts of one `Engine`. A host draws; it does not reimplement a turn |
| **Prefix caching by design** | the system prefix is byte-stable, message count included, so a repeated turn hits the provider's cache instead of paying for the same tokens twice |
| **Extensions are files** | prompts, skills, squads, themes, python tools, MCP servers — no registry, no package manager, nothing loaded from disk as code |

No Electron, no Node, no Python runtime, no service to start: one C++20 binary that links curl and
SQLite. The architecture, and what each split bought:
[docs/en/advanced/architecture.md](docs/en/advanced/architecture.md).


## Docs

| | |
|---|---|
| [01 build](docs/en/01_build.md) | clone → binary → package; as an app or as an SDK |
| [02 first run](docs/en/02_first_run.md) | unzip → paste a key → working, and what first run creates |
| [03 customize](docs/en/03_customize.md) | prompts, skills, squads, themes, MCP, python tools |
| [04 front-end](docs/en/04_front_end.md) | changing the TUI or the window: which file |
| [05 engine](docs/en/05_engine.md) | turns, sessions, tools, the SDK surface |
| [advanced/](docs/en/advanced/architecture.md) | context budget, custom tools, turn loop, approval, squads, architecture |
| [06 reference](docs/en/06_reference.md) | commands, keys, config fields, tools |
| [09 benchmark](docs/en/09_benchmark.md) | Terminal-Bench 2.1 results, the tasks without a score, how they are counted |
| [10 platforms](docs/en/10_platforms.md) | what builds on Windows / Android / Linux / macOS, and how far each one is verified |

Every line of proJV — engine, terminal UI, window, this SDK — was written by proJV itself: four hundred
commits, one agent, nobody typing for it.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) · tests: `ctest --test-dir build -C Release` · the rule behind a
review comment: [docs/en/07_decisions.md](docs/en/07_decisions.md).

## Support

If it helps you, you can buy me a coffee:

<img src="assets/wechat_donate.jpg" width="260" alt="WeChat tip jar"/>

## License

[MIT](LICENSE)
