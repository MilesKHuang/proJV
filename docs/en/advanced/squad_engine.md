# Internals: the squad engine

A squad is a JSON program over a crew of agents. The engine (`core/agent/squad_runner*.cpp`)
interprets it round by round; it never talks to a UI, and a UI never talks to a role.

## 1. The files, and what each one owns

```
projv_files/squads/<name>/config.json     the program: agents, tools, rounds, stop rule, converge
projv_files/squads/<name>/<role>.md       one prompt per role -- the role's whole instruction
projv_files/squads/<name>/tools/*.json    the VERBS a role may call to report
```

A folder with `config.json` is a squad; a folder with `SKILL.md` is a skill. They never collide.

## 2. Loading a run

`SquadRunner::run(name, topic)`:

1. parse `config.json` (`SquadConfig::loadFromJson`) — unknown keys are **warnings**, not failures;
2. clamp `max_parallel` and `max_fanout` to the global ceiling (`subagent_max_parallel`), never
   reject;
3. `loadAgents()` — one agent per role, built by the factory with its own table and boundary:

   | piece | where it comes from |
   |---|---|
   | kind | a dispatcher is `Supervisor`, everyone else `Worker` (the declaration's permission row) |
   | tools it may call | the roster's verbs + the squad's `tools` whitelist |
   | file boundary | the session's `ToolPaths`, or the worker's own when path A rebuilds it |
   | process runner | its own, when the caller supplied a tool builder (`ownsProcess`) |

4. rounds: `round_steps` (with `when` conditions) execute, each action one role talking.

## 3. The two tool paths (A/B) — the one design choice callers actually make

| | Path A (default) | Path B |
|---|---|---|
| caller | calls `setChildTools(builder, paths)` | passes a `ToolRegistry*` and nothing else |
| a worker's table | **rebuilt at its own boundary** with its own runner | forwards the caller's table |
| consequence | a worker does **not** inherit the host's custom tools | it does |
| who uses it | the app (`SessionRuntime`) | a host that supplies one table, `example/10_squad.cpp` |

Both are supported; neither is an accident. A is what keeps one lane's tools in that lane; B is
what a library user with a single table expects.

## 4. Rounds, votes, and when a run ends

| Rule | Meaning |
|---|---|
| `max_rounds` | hard ceiling |
| `when` (`round==1`, `round>1`) | which steps run in a round |
| `converge: all_agree` | stop when the vote is unanimous |
| `stop_when.slot == value` | stop on a text slot |
| `stop_when.flag` (`{"flag": "finish"}`) | stop when a verb call sets that boolean — the report can ride the same call |
| `on_converge` | the step that must produce the deliverable; "DONE" alone is retried once |
| a **walled** round | at least one action ran and every one errored (`roundIsWalled`) — stop, because ten more identical attempts only lengthen the log |

The engine emits one line per round even when the models said nothing: a silent round is a fact the
user must see, otherwise ten rounds look like one.

## 5. Where the output goes

Every narration, vote and document arrives as a `SquadEvent` (role + kind + text) *and* is persisted
as an assistant message with a `squad_run_id`, so a reopened session folds the debate back into one
block. The final document is the last `document` event; a caller that needs the text takes
`lastDoc()` — the chat is not a data channel.

## 6. Changing it

| You want | Start at | Pinned by |
|---|---|---|
| a new stop rule | `SquadRunner::stopRule`, `stopWhenMatches` | `test_squad_rounds` |
| dispatch (role asks another role) | `handleRequestAgent`, depth rule | `test_squad_parallel` |
| the deliverable check | `isTrivialDeliverable`, `on_converge` | `test_squad_deliverable` |
| tool inheritance | `setChildTools` / the forward branch | `test_sdk_tool_paths`, `test_squad_boundary` |
| authoring, not code | `projv_files/squads/_authoring/squad-authoring.md` (ships with the app) | — |

Write a squad before you change the engine: the five shipped ones cover a round table, a research
swarm, an expert vote, a dev/test pair and a tidy-up, and the authoring guide is the version your
squads actually run under.
