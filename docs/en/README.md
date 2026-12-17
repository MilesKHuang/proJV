# proJV docs

Five things people actually come here to do. One page each; nothing else to read first.

| You want to | Read |
|---|---|
| **build it** — clone → build → package, on Windows or Linux, app or SDK | [build](01_build.md) |
| **use it now** — unzip, paste a key, start working | [first-run](02_first_run.md) |
| **change its behaviour** — prompt, skill, squad, theme, MCP server, daily routine | [customize](03_customize.md) |
| **work on the TUI or the window** — where to edit, how to see the change | [front-end](04_front_end.md) |
| **work on the engine** — turns, sessions, tools, the SDK surface | [engine](05_engine.md) |
| look something up — a slash command, a key, a config field | [reference](06_reference.md) |
| the rules a change must keep | [decisions](07_decisions.md) |
| which test covers what | [test map](08_test_map.md) (generated) |
| how it scores on Terminal-Bench 2.1, and what could not be scored | [benchmark](09_benchmark.md) |
| **which platforms build, and how far each one is verified** — Windows, Android, Linux, macOS | [platforms](10_platforms.md) |

Two rules this set keeps, because the previous set broke them:

- **One audience per page.** A first run is not a build, and neither is a refactor.
- **A fact is stated where it is checked.** Paths, commands and defaults here were taken from
  the tree at the commit that wrote them; when one moves, this page moves with it.

The `zh/` tree mirrors this one file for file.

## What proJV is, in one paragraph

A native C++20 agent for the DeepSeek API. One engine (`projv_harness/`) drives three
front-ends: a terminal UI (`proJV_tui`), a desktop window (`proJV_studio`), and a headless
`run` subcommand for scripts. The same engine is also a library — `projv::sdk` — so another
program can embed it, with six numbered demos in `example/` to copy from. Everything
extensible is a file under `projv_files/`, and the program loads no code from disk.
