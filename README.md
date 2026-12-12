<h1 align="center">proJV</h1>

<p align="center">
  <img src="assets/social-preview.png" width="780" alt="proJV: a native C++ AI agent core"/>
</p>

<p align="center">
  <b>English</b> | <a href="README_zh.md">简体中文</a>
</p>

<p align="center">
  A native C++ AI agent core — one engine, three front-ends, built on DeepSeek.<br/>
  <code>proJV = Project Just Vibing</code>
</p>

<p align="center">
  <img src="https://img.shields.io/github/actions/workflow/status/MilesKHuang/proJV/ci.yml?branch=main&amp;label=CI" alt="CI"/>
  <img src="https://img.shields.io/github/v/release/MilesKHuang/proJV" alt="Release"/>
  <img src="https://img.shields.io/github/license/MilesKHuang/proJV" alt="License"/>
  <img src="https://img.shields.io/badge/platform-Windows%20%7C%20Linux-lightgrey" alt="Platform"/>
  <img src="https://img.shields.io/badge/C%2B%2B-20-blue" alt="C++20"/>
  <img src="https://img.shields.io/badge/binary-~4%20MB-green" alt="Binary"/>
</p>

<p align="center">
  <a href="assets/demo.gif"><img src="assets/demo.gif" width="820" alt="proJV studio: a question, a streamed answer, the dock on the right"/></a>
  <br/>
  <sub>the window front-end &nbsp;·&nbsp; one engine, three front-ends &nbsp;·&nbsp; click for full size</sub>
</p>

<p align="center">
  <b>Every line of code in proJV was written by proJV.</b>
</p>

---

## 1. Install

**Download and run** — [Releases](https://github.com/MilesKHuang/proJV/releases), unzip, keep
`proJV_tui` / `proJV_studio` next to `projv_files/`. That pair is the installation;

**or build it** (CMake 3.16+, MSVC 2019+ or gcc 11+, every dependency vendored):

```bat
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
cmake --build build --config Release --parallel
```

```bash
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build --parallel
```

`clean_and_build.bat` / `clean_and_build.sh` do configure → build → test → `cpack` in one go.
Full detail, both platforms, and the package contents: [docs/en/01_build.md](docs/en/01_build.md).

## 2. Quick start

1. Start it: `proJV_tui` in a terminal, or double-click `proJV_studio`.
2. Paste your DeepSeek API key into the dialog that greets you — it is the only setup step, and
   it is saved to `projv_files/config.toml`.
3. Ask something.

Then: `/` is the command menu, `F2` is settings, `/wish <goal>` decides the details itself and
works until its checklist is empty, `/<squad> <topic>` runs a five-role workflow.
What is in the box and what appears on first run: [docs/en/02_first_run.md](docs/en/02_first_run.md).

## 3. Features

- **One engine, three front-ends.** The terminal (`proJV_tui`), the window (`proJV_studio`) and a
  headless `run` share one engine, and the engine's tests build without either UI.
- **The engine is a library too.** `projv::sdk` embeds it in another program: `ask`,
  `submitAsync`, events, approval, sessions, tools, a scheduler — eleven runnable demos in
  `example/`.
- **Text-driven multi-agent workflows.** Five ready squads (round table, research swarm, expert
  vote, dev/test pair, tidy-up) and a schema you can write your own in.
- **Everything extensible is a file.** Prompts, skills, squads, themes, python tools, MCP
  servers — edit a file under `projv_files/`, no plugin, no rebuild, no code loaded from disk.
- **Full prefix caching, hit rate normally above 95%.** A fixed system prompt and deliberate
  context management keep the cached prefix stable turn after turn.
- **One binary, no runtime.** ~4 MB, no package install, no service; the key is the only setup.

## 4. Three ways to use it

**Terminal** — a mouse-and-key TUI: streaming, tool rows with diffs, a squad dock, TODO, themes.

```bash
proJV_tui
```

**Window** — the same session in Dear ImGui: fold rows, drag panes, right-hand dock.

```bash
proJV_studio
proJV_studio --demo-chat --screenshot shot.png     # no model, no key: a fixed transcript
```

**Headless** — one prompt in, a JSONL event stream out; for scripts and CI.

```bash
proJV_tui run -p "review the diff in src/" --jsonl --max-turns 4
```

**As a library** — four lines, then build on it:

```cpp
#include <projv/sdk.h>
projv::Harness h({.apiKey = key, .workspace = "."});
h.onApproval = [](const projv::ApprovalRequest& r) { return true; };
std::puts(h.ask("Hello proJV").c_str());
```

## Docs

Six numbered pages, one per thing you came to do:

| | |
|---|---|
| [01 build](docs/en/01_build.md) | clone → binary → package; app or SDK |
| [02 first run](docs/en/02_first_run.md) | unzip → key → working |
| [03 customize](docs/en/03_customize.md) | prompts, skills, squads, themes, MCP, python tools |
| [04 front-end](docs/en/04_front_end.md) | where to change the TUI or the window |
| [05 engine](docs/en/05_engine.md) | turns, sessions, tools, the SDK surface |
| [06 reference](docs/en/06_reference.md) | commands, keys, config fields, tools |

Contributing: [CONTRIBUTING.md](CONTRIBUTING.md) · rules a change must keep:
[docs/en/07_decisions.md](docs/en/07_decisions.md) · security: no OS sandbox — `exec_shell`,
squads and MCP servers run as your user, and the sandbox you have is the workspace boundary
([reference](docs/en/06_reference.md)).

## License

[MIT](LICENSE)
