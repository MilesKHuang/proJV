# Agent unification (design 12) — what is left and how to do it

Design 12 ends with one class that can call a model: `Agent`. `SubAgent` is a second
implementation of the same turn loop with seven things missing (no project prefix, no
storage, no send gate, no 413 recovery, no compaction, no approval, no diff record).
This page is the plan for deleting it, written after measuring the code rather than
after reading the design.

## How the turn loop is put together now (design 01, L1)

The stages below are history; this is the shape the code has today, and it is what a
change to a turn must respect.

- **One loop, two entry points.** `agent_loop.cpp` holds the nine steps (start of
  turn, request, send gate, exchange, recovery, record, tools, stop, finish).
  `Agent::run()` and `Agent::runRoleTurn()` are wrappers: they say "this is a main
  turn" or "this is a report turn" and hand the loop a `TurnPolicy`. There is no
  second loop and no role-only copy of a step.
- **The strategy slots** (`agent_types.h`, `TurnPolicy`): the approval path
  (`Dialog` / `Deny` / `Auto`), whether the stream is published, the plugin steps, and
  the report protocol. `policyFor(reportTurn)` resolves them: a declared agent follows
  its row, an undeclared one gets the entry point's own row.
- **The floor is inline, never a hook**: the send gate (`ensureRequestFits`, 90%
  checkpoint / 95% ceiling) and the 400/413 recovery. A role that runs for ninety
  rounds has a context too.
- **The declaration** (`agent_archetypes.h`): one row per kind of agent, and
  `apply(agent, kind)` at assembly time. The security boundary lives there -- main and
  daily fan out **read-only** children, only a squad's supervisor may dispatch writable
  workers.
- **The status path has no lock** (`agent.h`, section 4.2.2): the turn thread owns a
  draft, publishes an immutable copy through `atomic<shared_ptr<const AgentStatus>>`
  at most once per frame, and a reader's single atomic load cannot see a torn status.
  `newTurn()` / `clearSession()` are the second writer: they publish a fresh Idle
  snapshot and never touch the draft, which is safe only because they run at turn
  boundaries.
- **What must not be lost**, whatever the loop looks like next: the approval
  rendezvous (`awaitApproval` waiting on `approvalMutex_`/`approvalCv_` while the UI
  answers) stays in the `Dialog` branch; publishing may be switched off but
  `currentContent_` must keep accumulating (a role's text IS its report); and a
  host-answered tool (`request_agent`) is not a registry tool, so no whitelist may
  refuse it.

## Where we are

| Stage | State |
|---|---|
| 1 — tool interceptor on `Agent` | done (`Agent::setToolInterceptor`, consulted in `executeToolInner` after the allowlist check) |
| 2a — `resident`'s three effects get names | done (`SessionRuntime::Capabilities`: `dailyRoot`, `snapshots`, `absorbReport`) |
| 1 — turn parameters / turn result, capability objects instead of booleans, role status held by `Agent` | not started |
| 2b — `SubAgent` merged into `Agent` | **done**: `Agent::runRoleTurn` carries the loop, `SquadRunner` holds `Agent`, `sub_agent.cpp` is deleted |
| 3a/3b/3c — dispatch injection, write scope, read-only sub-agents | not started |

## 2b: the measurement

**Test injection points: 83, in ten files, in three shapes.**

| Shape | Count | Meaning |
|---|---:|---|
| `setResponder` | 64 | one scripted tool call |
| `setResponderMulti` | 15 | several calls in one reply (parallel dispatch) |
| `setResponderText` | 4 | prose with no tool call |

The design predicted that these would have to be rewritten (it budgets a third of the
effort for it). They do not: as long as `SquadRunner::setResponder*` keeps its
signature and forwards to the `Agent` behind it, **not one call site changes**.

**Production sites that must change: four.**

| Site | Today | After |
|---|---|---|
| `squad_runner.cpp` (`loadAgents`) | `make_unique<SubAgent>(displayName, prompt)` | `make_unique<Agent>(role mode)`: no storage, no snapshot store, no tool registration |
| `squad_runner.h` | forward decl, `map<string, unique_ptr<SubAgent>>`, `agentById() -> SubAgent*` | the same, typed `Agent` |
| `agent_run.cpp` (or a new `agent_role.cpp`) | `Agent` has only the main loop | `runTurn(text, verb, force) -> std::string`, carrying `SubAgent::turn()` over, including the `[no report]` / `[error]` result contract |
| `agentStatuses()` | returned a squad-only snapshot type; today it returns `AgentStatus` for both consumers | projected from `AgentStatus`, plus `id` / `displayName`; the studio and TUI consumers follow |

### The step that is not additive

`Agent(DeepSeekClient&, ToolRegistry&)` holds **references** and owns only its
`Session`. `SubAgent` owns its own `DeepSeekClient` *and* its own `Session`. So "give
`Agent` a role mode" is not one more field on the class:

- a role needs a client of its own -- model, thinking flag and tool_choice differ per
  request and per role;
- the cheapest correct split is to let the **host** own those clients: `SquadRunner`
  keeps one `DeepSeekClient` per role and hands `Agent` a reference. The client is a
  resource, the turn is the agent (design 12, section 6.1).

That is the first commit of 2b, and it touches `SquadRunner` only. `Agent` keeps its
constructor, the main path stays byte-identical, and the four baselines prove it.

### Porting notes: what `SubAgent::turn()` actually does

Read before writing a line of `Agent::runTurn`. Seven steps, five of which map onto
code `Agent` already has:

| # | Step in `turn()` | On `Agent` today |
|---|---|---|
| 1 | Build the request (model, budget, `toolChoice`, `thinking`) | `buildChatRequest()` + `client/request.h`; a role supplies its own values through `TurnParams` |
| 2 | Answer from a test responder instead of the API (three shapes) | missing — only `setToolInterceptor` exists |
| 3 | Stream-accumulate text, reasoning and tool calls | `makeCallbacks()` |
| 4 | Append the assistant message **with `reasoningContent`** | present; the rule is `decisions.md` 7 |
| 5 | The verb tool: parse `file_requests`, run them while iterations remain, else answer `OK` and finalize | `executeFileRequests()` lives in `SubAgent` and is the reason for that file's `tools/file` include — it becomes a callback the assembly point installs |
| 6 | Every call in the response gets a tool result (no orphan `tool_calls`) | an invariant `Agent` must keep too |
| 7 | `request_agent`: group by target, same target serial, different targets concurrent under a `Semaphore(maxParallel)`, results written back in call order, waiting is cancellable | missing by design — design 12 section 4.2 injects the dispatcher instead of building it in |

Step 5 is what removes the second `core -> tools` exception, and step 7 is stage 3a.
Neither has to be in the first commit: `runTurn` can port steps 1–4 and 6 first, with
the file request path stubbed to the same `"OK"` it returns today when iterations run
out.

### The runner swap: one method at a time

`SquadRunner` calls `SubAgent` through a handful of methods. `Agent` now has a
`role*` counterpart for every one of them, so the swap is a substitution, not a
redesign:

| `SubAgent` (today) | `Agent` (after 885e6a4) |
|---|---|
| `turn(msg, verb, force) -> std::string` | `runRoleTurn(msg, TurnParams)` -> `TurnResult.text` |
| `setResponder` / `Multi` / `Text` | `setRoleResponder` / `Multi` / `Text` (same `std::function` shapes) |
| `configure(cfg, tools, whitelist, iters, thinking)` | ctor + `setRoleTools(defs, whitelist, iters)` + `setRoleThinking` |
| `registerToolDef(def)` | the vector passed to `setRoleTools` |
| `seedSharedContext(text)` | `addRoleUserNudge(text)` (it is a user message, as before) |
| `setFinishFlagName` / `setSubmitReserve` / `setMaxParallel` | `setRoleFinishFlag` / `setRoleSubmitReserve` / `setRoleMaxParallel` |
| `busy()` / `cancel()` / `messageCount()` / `firstToolName()` | `roleBusy()` / `cancel()` / `roleMessageCount()` / `roleFirstToolName()` |
| `lastNarration()` / `lastIterations()` / `lastWasReport()` / `lastFinishFlag()` | `roleNarration()` / `roleLastIterations()` / `roleLastWasReport()` / `roleLastFinishFlag()` |

Two things the swap must add, not substitute:

- **A client per role.** `Agent` holds `DeepSeekClient&`, so `SquadRunner` owns one
  `DeepSeekClient` per role and hands each `Agent` a reference.
- **The role's system prompt** is `setRoleSystemPrompt`, which appends a System
  message to that agent's own conversation — what `SubAgent`'s constructor did.

`SquadRunner::setResponder*` keeps its signature and forwards, which is why the 83
test call sites must compile without a single edit. If they do not, the forwarding is
wrong, not the tests.

### The twelve touch points of the runner swap

Measured, so the next pass does not have to search again:

| File | Site | Change |
|---|---|---|
| `squad_runner.h` | `class SubAgent;` | `class Agent;` |
| `squad_runner.h` | `std::map<std::string, std::unique_ptr<SubAgent>> agents_` | `Agent`; plus a parallel `map<string, unique_ptr<DeepSeekClient>> clients_` (the host owns them; `Agent` takes a reference) |
| `squad_runner.h` | `SubAgent* agentById(...)` | `Agent*` |
| `squad_runner.cpp` | `make_unique<SubAgent>(displayName, prompt)` | make the client, then `make_unique<Agent>(*client, tools)` + `setRoleSystemPrompt` + `setModel` / `setRequestParams` + `setRoleThinking` |
| `squad_runner.cpp` | `sa->configure(cfg, tools, whitelist, iters, thinking)` | `setRoleTools(defs, whitelist, iters)`; the config fields go through `setModel` / `setRequestParams` |
| `squad_runner.cpp` | `->setResponder*`, `->setMaxParallel`, `->setSubmitReserve`, `->setFinishFlagName`, `->registerToolDef`, `->seedSharedContext` | the `role*` names from the substitution table |
| `squad_runner.cpp` | `for (auto& kv : agents_) kv.second->cancel();` | unchanged once the map holds `Agent` |
| `squad_runner_run.cpp:119` | `if (SubAgent* ag = agentById(act.agent))` | `Agent*` |
| `squad_runner_run.cpp:180`, `:199` | same pattern | `Agent*` |
| `squad_runner_run.cpp:431` | `SubAgent* SquadRunner::agentById(...)` | `Agent*` |
| `squad_runner_run.cpp:437` | `agentStatuses()` builds a squad-only snapshot from `->busy()` / `->lastNarration()` / `->messageCount()` / `->lastIters()` | `roleBusy()` / `roleNarration()` / `roleMessageCount()` / `roleLastIterations()` |
| `squad_runner_run.cpp:465` | `SubAgent* ag = agentById(id); ... ag->turn(msg, verb, force)` | `ag->runRoleTurn(msg, params).text` |

`Agent::runRoleTurn` already has three unit tests (`tests/unit/test_agent_role.cpp`),
so if this swap goes red the port is not the suspect -- only the wiring is.

### What the first attempt at the swap learned

The type swap compiled -- and, as predicted, the five squad test files needed **not one
edit**. It then failed at run time in two places, which is what the next attempt
starts from:

| Symptom | Cause (found by reading, not by guessing) |
|---|---|
| `test_squad_monica` segfaults | `~Agent()` calls `cancel()`, and `cancel()` touches the `DeepSeekClient&` the agent holds. C++ destroys members in **reverse declaration order**, so if `clients_` is declared *after* `agents_` the clients die first and every `Agent` destructor runs on a dangling reference. `clients_` must be declared **before** `agents_`. |
| `test_squad_budget` misses the budget nudge | `runRoleTurn` falls back to `roleSubmitReserve_` only when `params.submitReserve == 0`; `executeSteps` builds a fresh `TurnParams` and never fills it, so the fallback has to be right — check that `setRoleTools` (which sets `roleMaxIters_`) runs *before* the first turn and that `roleSubmitReserve_` is set from `config_.submitReserve` even when it is 0. |

Neither is a design problem; both are wiring. That is the whole point of porting
`runRoleTurn` first and testing it separately: when the swap goes red, the port is not
the suspect.

## 3b: write scope -- where it goes

Design 12 section 4.3. A role may only write the files its batch was given, enforced by
the mechanism rather than by the prompt.

The decision point already exists: `ToolPaths::resolve(path, wantWrite, out)` in
`src/core/tool/tool_paths.cpp` is what produces the `__WORKSPACE_VIOLATION__:` prefix
(`kWorkspaceViolationPrefix`, line 8). So the scope is one more check **after** the
may-write decision and **before** returning success:

- a `thread_local` scope, the same shape as `diff_capture`'s slot (decisions.md 9): one
  slot per working thread, set when a batch starts and cleared when it ends;
- `setWriteScope(paths)` / `clearWriteScope()`, with a scope guard so an early return
  cannot leak it;
- inside the scope, a write outside the list returns the existing
  `__WORKSPACE_VIOLATION__:` prefix plus the allowed paths -- the model reads it the
  same way it reads every other refusal;
- reads are never restricted (a role has to read to change anything), and with no
  scope set the behaviour is exactly today's, which is what the four baselines prove.

Four tests, straight from the section: write inside the scope passes, write outside is
refused with the marker and names the scope, reads are unaffected, and two threads do
not see each other's scope.

### 3b is enforced but not yet installed -- and why

`setWriteScope` / `clearWriteScope` exist and are tested (`test_tool_paths.cpp`), and
`ToolPaths::resolve` refuses a write outside the scope with the existing
`__WORKSPACE_VIOLATION__:` marker. What is missing is who calls it.

`SquadRunner` creates the batches, but it does not know **which files a batch is
allowed to write**: the file list lives in the dispatch message as prose ("Files:
a.cpp, b.h"), and parsing prose to derive a permission would be the prompt enforcing
itself with extra steps. A per-action config field is static, which is useless for a
squad whose batch changes with the topic.

So the file list has to come from the dispatcher -- the same piece of code 3a adds.
Order to do it in:

1. **3a**: the dispatch call carries `{target, message, files}`; `handleRequestAgent`
   receives them.
2. **3b wiring**: around each dispatch group, a scope guard that calls
   `setWriteScope(files)` on the worker thread and clears it when the group ends.
3. A test at the squad level: a worker that writes a file outside its `files` gets the
   marker back, with the allowed list in it.

That is why 3a comes before finishing 3b: without the file list, the mechanism has
nothing to enforce.

## 3c: the read-only sub-agent -- the input it needs

Design 12 section 3c: the main agent may dispatch a **read-only** sub-agent, off by
default. Everything it needs already exists; what follows is the one thing a reader
would otherwise have to derive.

The registry's tools split cleanly, measured from the `def.name` of each one:

| Read-only | Why it is safe |
|---|---|
| `read_file` | reads a path the session may read |
| `list_dir` | names entries |
| `file_search` | finds files by name |
| `grep_files` | searches content |
| `web_search` | network, no local write |
| `fetch_url` | network, no local write |

Everything else is out, and two of them for a reason worth writing down:

- `exec_shell` is excluded even though a given command might be harmless: it can write
  anything the user can, so a "read-only" agent holding it is a lie.
- `task_output` is excluded because a sub-agent has no background tasks of its own; the
  registry it would read belongs to the session.

The rest (`write_file`, `edit_file`, `md_file`, `format_file`, `update_memory`,
`absorb_report`) are writes or deletes and are simply absent from the whitelist, which
is the point: a tool that is not in the table cannot be called, and `runRoleTurn`
already refuses anything outside `roleWhitelist_`.

So 3c is assembly, not new mechanism: construct a role `Agent` with that whitelist,
`depth = 1`, `mayWrite = false`, no storage, no snapshot, one task of a `dispatch_agents` batch
tool on the main agent behind a config flag, and return the role's `TurnResult.text`.

## What must not be lost

Three behaviours are why a squad can run ten roles for ninety rounds; they are the
reason this is not a mechanical type swap:

1. **Each role cancels on its own.** One role's ESC must not stop the others.
2. **One turn at a time per role.** Two dispatches to the same role would write over
   its conversation.
3. **Same target serial, different targets parallel.** Monica's parallelism depends
   on it, and so does determinism.

Plus the two string contracts every tool result already obeys: a role's text comes
back with `[no report]` or `[error]` prefixes, and `Agent`'s own results must keep
the `Error:` / `__WORKSPACE_VIOLATION__` shape (see `decisions.md` 5).

## Order of work

1. `Agent::runTurn` next to the existing loop (both live for one commit; the main
   path is untouched, so the four baselines must not move).
2. `SquadRunner` holds `Agent`; `setResponder*` forwards. The 83 sites stay as they
   are — if they do not compile unchanged, the forwarding is wrong.
3. `agentStatuses()` projects `AgentStatus`; the dock consumers follow.
4. Delete `sub_agent.cpp`, and the `core -> tools` edge it owns with it (see
   `decisions.md` 14: it is the second of the two declared exceptions).

Each step is one commit, and each is gated by: build, the six test executables, the
four baselines, `check_deps.py`, `check_tests.py`, `check_includes.py`.
