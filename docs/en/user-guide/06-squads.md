# 06 - Squads

> After this page you can run a multi-agent squad, read the sidebar, and author
> your own squad folder.

## What a squad is

A squad is a folder of data, not code. Drop it into `projv_files/squads/` and it
becomes runnable; nothing is recompiled.

```
projv_files/squads/monica/
├── config.json        agents, round_steps, convergence
├── supervisor.md      one system prompt per agent
├── worker.md
└── tools/emit.json    the verb tools the agents may call
```

## Run one

```
/skill list               # what is installed
/monica D:\ws\myproject   # run "monica" on a project
/bigbang add a tile cache # three-role debate -> one execution doc
```

The squad name doubles as the command. `Esc` stops it.

## Example squads

### bigbang

Three roles debate a topic until they all agree, then produce one plan
document. Thinking mode stays on; the debate is the product.

The topic does not have to be software: the rules read "file path / class /
interface" as "part / step / material / person", so a shop-opening plan or a
course outline gets the same three reviewers. The squad can search the web, and
the document opens with five lines a new graduate can follow before any detail.
Writes `docs/reports/bigbang-<slug>.md`.

### monica

Project tidy-up for 50-200 file repositories:

1. the **supervisor** lists the tree, splits it into batches of 6-10 coupled
   files and dispatches several batches **in one reply**;
2. **worker_1 .. worker_10** run concurrently, each on its own files: format,
   ASCII / full-width cleanup, Chinese comments translated to English, and a
   read-only dead-code audit;
3. the supervisor verifies the reports, re-dispatches failures, then writes the
   consolidated report.

Dead code is only ever reported. Workers have no shell; formatting goes through
`format_file` (clang-format when installed, a whitespace pass otherwise).

### The SOP pipeline: avenger -> steve -> musk

Three squads that chain into one commercialisation pipeline, and they show the
two ways a squad can be orchestrated:

1. **avenger** - research on any topic. Stark is the only driver. Round 1 sends
   `research_aud` alone to learn the field and write a knowledge map (vocabulary,
   key questions, the *type* of source each line should hunt, and the local
   unknowns no search can settle). Round 2 dispatches the market / users /
   open-source lines plus any optional line (tech / compliance / money /
   ecosystem) the map justifies, then audits every report and sets `finish` on the call
   that carries the final document.
   Writes `docs/reports/avenger-<slug>.md`, opening with 3-5 plain lines. Every line
   report numbers its facts (`[MKT-01]`, `[USR-01]`, ...) and closes with a
   `## Sources` section; the merged map keeps those ids and ends with one
   reference list, so every number traces back to a URL and an access date.
2. **steve** - product design. No driver at all: seven roles sit in the script
   (four designers -> PM -> QA -> everyone votes) and the **engine** runs it.
   `converge=all_agree` means unanimity is counted, not claimed; one dissent
   sends the plan back to PM. Writes `docs/reports/steve_<slug>.md`.
3. **musk** - execution. Musk drives dev x test pairs against a one-line DoD
   each, judges on quoted evidence, escalates after three returns. Writes
   `docs/reports/musk_<slug>.md`.

    /avenger e-invoice archiving for small shops
    /steve   e-invoice archiving for small shops
    /musk    build docs\reports\steve_e-invoice-archiving.md in D:\ws\sop-test

Rule of thumb: a fixed cast that must vote unanimously -> let the engine
orchestrate (steve, bigbang); a cast that must be picked at runtime -> one
driver (monica, avenger, musk).

## The activity strip

While a squad runs, a strip under the title bar lists every role: its live icon
and the last line it narrated. The strip wraps, so a 120 column terminal shows
three roles per row and a narrow one shows two; an idle app keeps a single
"(no active agents)" line so the chat above never jumps. Running background
tasks are not shown here -- they stay in the dock, on the right, next to the
TODO list. Workers light up in parallel, which is how you can tell that dispatch
really is concurrent.

## Author your own

Ask the agent in plain language, or read the guide yourself:

```
> write me a squad that reviews a PR diff
```

The authoring guide ships with the binary at
`projv_files/squads/_authoring/skill-authoring.md` -- a folder without
`config.json`, so it is documentation the agent can read, not a runnable squad.
You can also copy `projv_files/squads/monica/` and edit it.

Squads are ordinary files, and `projv_files/squads/` is **writable** for the agent
(the same permission as the workspace). Two consequences worth knowing:

- A squad runs with the tools listed in its own `config.json` `tools` array. If a
  workflow is supposed to modify files, the squad must list `write_file` /
  `edit_file` -- the engine does not widen it for you.
- A squad that lists `exec_shell` has the full power of your shell. Read a
  third-party squad's `config.json` before installing it. Nothing prompts you.
- squad writes are not shown in the diff bubble (that view belongs to the main
  agent), so review the result with `git status` / `git diff`.

There is no built-in squad generator any more; the old `skill_maker` was removed in
v0.8.0. If you still have `projv_files/squads/skill_maker/`, delete the folder.

Keep in mind:

- `tools` is **squad-wide**, every agent sees the same capability tools;
- only agents that appear in `round_steps` / `on_converge` may dispatch
  (`request_agent`); workers never get it;
- an illegal config value fails loudly, an unknown key is reported as a
  warning in the chat.

---

Next -> [07 pytool](07-pytool.md) | Design your own workflow -> [09 authoring a squad](09-squads-authoring.md) | Want to change the engine -> [module map](../dev-guide/module-map.md)
