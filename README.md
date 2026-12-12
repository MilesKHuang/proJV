<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="760" alt="proJV"/>
</p>

<p align="center">
  <b>An AI coding agent you can embed — 4 MB, no runtime, one static library.</b><br/>
  Terminal, desktop window, headless, or inside your own program. Same engine, four shapes.
</p>

<p align="center">
  <b>English</b> | <a href="README_zh.md">简体中文</a> &nbsp;·&nbsp;
  <a href="#quick-start">Quick start</a> ·
  <a href="#what-you-get">What you get</a> ·
  <a href="#embed-it">Embed it</a> ·
  <a href="#docs">Docs</a>
</p>

<p align="center">
  <img src="https://img.shields.io/github/actions/workflow/status/MilesKHuang/proJV/ci.yml?branch=main&amp;label=CI" alt="CI"/>
  <img src="https://img.shields.io/github/v/release/MilesKHuang/proJV" alt="Release"/>
  <img src="https://img.shields.io/github/license/MilesKHuang/proJV" alt="License"/>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-lightgrey" alt="Platform"/>
  <img src="https://img.shields.io/badge/C%2B%2B-20-blue" alt="C++20"/>
  <img src="https://img.shields.io/badge/binary-~4%20MB-green" alt="Binary"/>
  <img src="https://img.shields.io/badge/runtime-none-brightgreen" alt="No runtime"/>
</p>

<!--
  GIFs to record (see "Recording notes" at the bottom of this file). Replace each italic
  placeholder line with the image tag once the file exists in assets/:
      <img src="assets/tour-studio.gif" width="820" alt="..."/>
-->

<p align="center">
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV: ask, watch it stream, tool rows open"/></a>
  <br/>
  <sub><b>the window</b> &nbsp;·&nbsp; ask, watch the answer stream, open a tool row &nbsp;·&nbsp; click for full size</sub>
</p>

> **Every line of code in proJV was written by proJV.** The agent, its TUI, its window, its SDK —
> the tool you are reading about wrote itself, in this repository, over 400 commits.

---

## Quick start

1. Download the archive for your platform from [Releases](https://github.com/MilesKHuang/proJV/releases)
   and unpack it. Keep the executable next to `projv_files/` — that pair is the installation.
2. Run `proJV_tui` in a terminal, or double-click `proJV_studio`.
3. Paste your DeepSeek API key into the dialog that greets you. It is the only setup step.

That is a full install: five squads, nine themes, the python tool and the daily scheduler are
already there. Build from source instead? One command:

```bat
scripts\clean_and_build.bat      :: Windows, from a plain prompt
```

```bash
./scripts/clean_and_build.sh    # Linux
```

## What you get

**A terminal agent that does the whole job.** Streaming answers, tool rows you can open, diffs,
a TODO checklist, a squad dock, nine themes, and `/wish` — the mode that decides the details
itself and keeps working until its checklist is empty.

*`assets/tour-tui.gif` — to record: type a task, watch it stream, press F5 on a tool row.*

**A desktop window over the same session.** Fold rows, drag panes, a right-hand dock, keyboard
first. The same engine, the same transcript, the same shortcuts.

*`assets/tour-studio.gif` — to record: ask a question, open the dock, switch the theme.*

**Multi-agent workflows you can read.** Five squads ship: a round table, a research swarm, an
expert vote, a dev/test pair, a tidy-up. A squad is a `config.json` plus one markdown prompt per
role — no SDK, no graph editor, no YAML.

*`assets/tour-squad.gif` — to record: `/monica` on a real folder, watch five roles argue, read the report.*

**A headless mode for scripts and CI.** One prompt in, a JSONL event stream out.

```bash
proJV_tui run -p "review the diff in example/" --jsonl --max-turns 4
```

## Embed it

The same engine is the library. The release archive carries `sdk/`: the header, a static library
and a CMake package config — `find_package(projv)` works, no clone needed.

```cmake
find_package(projv REQUIRED)          # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
target_link_libraries(myapp PRIVATE projv::sdk)
```

```cpp
#include <projv/sdk.h>

projv::Harness h({.apiKey = key, .workspace = "."});
h.onApproval = [](const projv::ApprovalRequest& r) { return true; };
std::puts(h.ask("Hello proJV").c_str());
```

`ask`, a queue, events, three-state approval, sessions with `/undo`, a tool table you fill
yourself, a scheduler that drives it — and `example/` holds eleven runnable programs from six to
twenty-two lines, each answering one question.

*`assets/tour-sdk.gif` — to record: `example/01_ask` running with no key, then with one.*

## Why it is this small

Small is not a slogan here; it is the architecture. Three things keep it at ~4 MB with no runtime
to install:

| What | How |
|---|---|
| **One engine, four shapes** | The TUI, the window, the headless `run` and your program are all hosts of one `Engine`. A host draws; it does not reimplement a turn. |
| **Prefix caching by design** | The system prefix is byte-stable (a fixed count of fixed messages), so a repeated turn reuses the provider's cache instead of re-paying for the same tokens. [How](docs/en/07_decisions.md) |
| **Everything extensible is a file** | Prompts, skills, squads, themes, python tools, MCP servers. No plugin registry, no package manager, nothing loaded as code. |

No Electron, no Node, no Python runtime, no service to start: a C++20 binary that links curl and
SQLite and nothing else.

*`assets/tour-size.gif` — to record: the download page next to a `ls -lh` of the two binaries.*

## Four shapes, one engine

| You want | Use |
|---|---|
| to work in a terminal | `proJV_tui` — mouse, themes, docks |
| a window | `proJV_studio` — ImGui, docking, folds |
| to write a script or a CI job | `proJV_tui run -p … --jsonl` |
| to build your own product on it | `projv::sdk` — the header and the static library in the release |

## Where the rest is

- **`docs/en/`** (mirror `docs/zh/`) — six numbered pages plus depth: build, first run,
  customize, front-end, engine, reference, the rules, the test map, and `advanced/` for the
  context budget, custom tools, the turn loop, approval, squads, and the architecture.
- **`example/`** — eleven demos, no assertions, no key needed.
- **`application/projv_files/`** — everything you can change without recompiling.

## Contributing

[CONTRIBUTING.md](CONTRIBUTING.md) · tests: `ctest --test-dir build -C Release` · the rule behind
a review comment: [docs/en/07_decisions.md](docs/en/07_decisions.md).

## License

[MIT](LICENSE)

---

<!--
  Recording notes (for the person making the GIFs)
  -------------------------------------------------
  Aim: 12-20 s each, 820 px wide, looping, no audio, dark theme, real work (not an empty window).
  Keep each file under ~4 MB so GitHub renders it inline.

  tour-tui.gif      terminal, 100x30: type "list the files here and summarise the project", let it
                    stream, press F5 on the read_file row so the fold opens, then /wish a small task.
  tour-studio.gif   window: same question in the composer, open the right dock, click a theme card.
  tour-squad.gif    terminal or window: "/monica tidy the docs folder", five role cards appear,
                    let one round finish, open the produced report.
  tour-sdk.gif      terminal, two panes: example/01_ask without a key (canned reply), then with one.
  tour-size.gif     browser on the release page beside a terminal running "ls -lh" on both binaries.
  star-cta.gif      optional: 3 s of clicking the Star button, placed after Quick start.
-->
