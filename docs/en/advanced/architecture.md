# Advanced: the architecture, and the four things it bought

This is the shape of the software, why it is shaped that way, and what each decision bought. It is
written for someone about to change the structure, not for someone using it.

## 1. One engine, one door, one shell

```
        your program                     proJV_tui          proJV_studio          `run`
             │                              │                   │                 │
             └──────────────┬───────────────┴─────────┬─────────┴─────────────────┘
                            ▼                         ▼
                     projv::Harness            SessionRuntime  (the shell)
                            │                         │
                            └────────────┬────────────┘
                                         ▼
                              Engine   (core/runtime)
                    turns · sessions · tool assembly · prompts · persistence
                                         │
                    ┌────────────────────┼────────────────────┐
                    ▼                    ▼                    ▼
             core/agent            core/context|store        tools/
        the one turn loop        prompts, memory, SQLite   the tools themselves
```

| Layer | Owns | Never |
|---|---|---|
| `Engine` | a turn: build the request, stream, execute tools, decide whether to continue, persist | names a front-end, opens a window, decides a colour |
| `Harness` | the only door: one queue, one worker, approvals, the database, the tool table, the callbacks | decides what a *pane* decides (config file, role, resident pane) |
| `SessionRuntime` (shell) | exactly that: `config.toml`, the role text, the sessions directory, the values a UI paints | runs a turn of its own |
| `view/` | the single derivation from a session to what a user reads | draws |
| `application/*` | drawing, input, layout | invents content |

The judgement criterion in one sentence: **`Engine` is the only thing that runs a turn, and there
are three assemblies of it** — the SDK door, the shell that proJV's own front-ends use, and your
program.

## 2. What the split bought

**The SDK is the same binary, not a port.** `projv::sdk` is an alias of `proJV_lib`; the release
ships that archive plus the header. Nothing is compiled twice, so an embedding bug and a TUI bug
are the same bug and are fixed once.

**The engine is testable without a UI.** `proJV_lib` contains no FTXUI and no ImGui type; the TUI
and the window are executables over it. That is why 21 test targets build and run on a machine
with no window at all, and why the Linux job can run the suite without SDL2.

**A layout change cannot break a turn.** `application/` may include anything; `projv_harness/` may
not include `application/`. The rule is enforced by the build itself (a front-end header in
`view/` does not compile when the front-end is not linked) and by review.

## 3. The invariants that cost the most to learn

Four rules were not obvious, and each has a bug behind it:

| Invariant | What happens without it |
|---|---|
| **One runner per owner, never a pool** (`IProcessRunner`) | one pane's Escape cancels another pane's build; the TUI and the studio both got this wrong before it was written down |
| **One derivation** (`view_model`) | the same transcript renders differently in the terminal and the window, and the difference is discovered by a user |
| **The system prefix is byte-stable, including its message COUNT** | a varying count moves everything after it and the provider's prefix cache misses — the bill goes up, and nothing looks broken |
| **The team band is an overlay, never a reserved block** | a band whose height changes with the number of roles shifts every bubble when a squad starts (fixed twice; the second fix removed the reservation) |

The first three are in [07_decisions](../07_decisions.md) with their reasoning; the fourth is
commented where it lives, in `application/studio/studio_ui.cpp`.

## 4. Why the tree looks like two roots

```
projv_harness/     the library: everything a host links (engine, view derivation, the SDK door)
application/       the hosts: tui/, studio/, and projv_files/ (the data they read at run time)
example/           eleven programs, one question each
tests/             ctest targets; baseline/ owns the runner and its expected files
```

Two include roots, and **no source file prefixes its include with a tree name**: `"core/agent/
agent.h"` and `"tui/app_tui.h"` resolve as written. Moving a module is a CMake edit, not three
hundred include edits. `cmake/` stays at the root because it builds the whole tree, not the
library alone.

## 5. Reading order for a structural change

1. `docs/en/07_decisions.md` — the rules, one clause each, with the failure behind it.
2. `projv_harness/core/runtime/engine.h` — the turn orbit, and `engine_turn_chain.cpp` for the chain.
3. `projv_harness/sdk/harness_impl.h` — the queue and the mappers, the only place that knows both
   the engine's types and the SDK's.
4. `projv_harness/core/runtime/session_runtime.h` — what a shell is allowed to decide.
5. `tests/unit/test_shell.cpp`, `test_turn_driver.cpp`, `tests/sdk/*_goal.cpp` — what is pinned.

A structural change that alters behaviour must move a baseline on purpose
(`python tests/baseline/run.py --check`); one that claims to be neutral leaves all four identical.
