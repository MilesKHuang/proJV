# Internals: one turn, end to end

Read this when you need to know *when* something happens, not just where it is. The code is the
source of truth; this page is the order of events and the reason for that order.

## 1. Two loops, not one

```
Engine::runTurnLoop          the OUTER loop: about a SESSION — does the conversation continue?
  └─ Agent::run              the INNER loop: about a REQUEST — is there another tool call to serve?
       runTurnLoop(params, policy)     nine steps, one per exchange
```

They answer different questions and must not be merged:

| Loop | Question | Ends when |
|---|---|---|
| inner (`Agent::runTurnLoop`) | "did the model ask for tools?" | the model answers with no tool call, the iteration cap hits, or a wall |
| outer (`Engine::runTurnLoop`) | "is there another reason for a turn?" | the driver chain says Stop |

## 2. The outer loop, in order

`Engine::doWork()` runs one unit of work; `runTurnLoop()` repeats it while a driver says continue.
Each iteration begins at a **turn boundary** — the only place where the tool table, the capability
map and the memory block may be mutated (the turn thread reads them while it builds a request):

1. apply a deferred tool reload (a config saved mid-turn)
2. sync MCP tools, then `refreshCapabilitiesBlock()`
3. `refreshMemoryBlock()`
4. `Agent::newTurn()` — resets cancel flags, the title flag, per-turn counters
5. emit `TurnStart`, `Agent::run()`, emit `TurnEnd` (reason: idle / error / cancelled)
6. **the driver chain**, in this order (`engine_turn_chain.cpp`, order from the enum, never from
   registration):

| Driver | Fires when | Decision |
|---|---|---|
| Image | `pendingImages_` — the model called `view_image` | inject a synthetic user message, Continue |
| Squad | `pendingSquad_` — `run_squad` or a typed `/<squad>` | run it blocking, nudge, Continue |
| Task | a background task finished (`taskReport_`) | report it, Continue |
| Queue | a queued user line exists | BreakToQueue — the caller drains it |
| Wish | the wish is still active | nudge or stop, Continue / Stop |

`TurnDriver` order is a property of the type, not of who registered first: adding a sixth reason
means one row and one `drive*` method, and the loop does not change.

## 3. The inner loop, nine steps

`agent_loop.cpp`, `runTurnLoop(params, policy)`. `policy` is data (`TurnPolicy`): a role turn and
the main turn run this same function.

| Step | What happens | Why it is there |
|---|---|---|
| 1 | turn snapshot, one-shot nudge, `/compress` request | the plugins; a role turn sets `plugins=false` |
| 2 | `buildTurnRequest` → `ChatRequest` | the prefix (P0/P1/P2/P3), the tools, the sampling values |
| 3 | **the send gate** (`ensureRequestFits`) | 90% injects the checkpoint protocol once; 95% compacts, and 95% is also the ceiling — an over-long request is not sent |
| 4 | `exchangeOnce` → the stream (or the scripted responder) | the only place a request leaves |
| 5 | recovery: 400 (repair the pair) / 413 (drop images, compact) / other = fail | a malformed body is our bug; a size refusal is fixable |
| 6 | record: assistant text, tool calls, usage | before anything else looks at them |
| 7 | execute tools (approval → registry → result), one round | the pairing `assistant(tool_calls)` → `tool` must stay intact |
| 8 | decide: another round, or end | `turnEndRequested`, the consecutive-failure check |
| 9 | turn end: status to Idle, snapshot end | the reader must not see "working" after the turn |

The send gate is inline, never a nullable hook: a role that runs 90 rounds has a context too.

## 4. Where the two meet

`runTurnLoop` (outer) calls `Agent::run()`; `Agent::run()` is `runTurnLoop(params, policy)` with
`reportProtocol=false`. A role's report turn is the same call with a different policy — which is
why there is no second loop to keep in sync.

## 5. Reading order for a change here

1. `projv_harness/core/runtime/engine_turn_chain.cpp` — the chain and the five `drive*` bodies.
2. `projv_harness/core/agent/agent_loop.cpp` — the nine steps.
3. `projv_harness/core/agent/agent_types.h` — `TurnPolicy`, `TurnParams`, `TurnEnd` (the data the
   two loops read).
4. `tests/unit/test_turn_driver.cpp`, `test_turn_params.cpp`, `test_turn_end.cpp` — what is pinned.

The behaviour gate is `scripts/dev/baselines.py`: this loop decides the request bytes, so a change
here moves `request_shape.jsonl` or `event_stream.jsonl` — deliberately, or not at all.
