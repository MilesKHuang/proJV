# Advanced: a context that stays cheap

The claim in the README — "full prefix caching, hit rate normally above 95%" — is not a feature
switch. It is the result of three rules, and this page is those rules plus what to do when the bill
goes up.

## 1. The request has a fixed prefix, and its LENGTH is fixed too

Every request starts with the same messages in the same order:

```
P0  the role prompt            prompts/<role>.md, or HarnessConfig::role     persisted
P1  [ENVIRONMENT]             workspace, projv_files, shell cwd, toolchains   persisted
P2  [PROJECT]                 the workspace tree + AGENTS.md                  persisted
------ (the cached prefix ends here, in practice) ----------------------------
P3  [CAPABILITIES]            the tool map, rebuilt every turn                 request only
    [MEMORY]                  projv_files/memory.md, trimmed                   request only
    [WISH] [TODO] [OVERVIEW]  rebuilt from state each pass                     request only
    the turn nudge / skill block                                               request only
```

Two rules make the cache hit:

- **P0–P2 are three messages, always.** `injectFixedBlocks()` writes every line even when a value
  is empty, because a prefix whose message COUNT varies moves everything after it and the cached
  prefix is lost. That is also why a config save replaces P1 in place
  (`replaceEnvironmentBlock`) instead of appending.
- **The per-turn blocks go last.** P3, memory, wish and todo are functions of state, and a change
  inside them does not invalidate the bytes before them.

`tests/unit/test_agent_request.cpp` pins the count and the order; `request_shape.jsonl` in the
baselines pins what a turn actually sends.

## 2. Two thresholds, one place, both relative to the input budget

Before any request leaves, `ensureRequestFits` checks the request's OWN payload (measured with the
tool schemas included, so the estimate and the gate cannot disagree):

| Crossing | What happens | Why there |
|---|---|---|
| 90% of available input | the checkpoint protocol is injected **once** | the model writes down state and keeps working — no summary call, no lost turn |
| 95% | compact, and 95% is also the **send ceiling** | a request we know is too big is never sent; the alternative is an HTTP 413 and a retry loop |

Compaction is `Done` / `Skipped` / `Failed`, and only `Done` drops the originals: a failed
summariser call must not cost the transcript. The history alone is measured first
(`compactHistoryIfNeeded`), because the derived blocks are not history — mixing them makes the
compactor summarise the panel text.

## 3. What "cheap" costs you, and how to keep it

| You do this | Effect |
|---|---|
| edit the role prompt | the prefix changes for **one** turn, then caches again — cheap, and only on F3/restart |
| save a config that changes a toolchain path | P1 is rewritten in place: the prefix moves once (that is the price of the path being in the prompt) |
| add an MCP server or a `pytool` | P3 grows and the tool list changes: one cache miss, then stable |
| write a long `AGENTS.md` | it is P2: it rides **every** request. Keep it a page |
| let memory.md grow | it is trimmed to caps (`kMaxFileBytes`, per-item length), and the block is byte-stable for an unchanged file |
| attach an image | the image is part of the user message; it is not cached and it is not cheap |

Rule of thumb: **anything that must be in every request belongs in P0–P2 and must be short;
anything that is occasionally useful belongs in a skill** (loaded on demand, one turn only).

## 4. When the bill goes up

| Symptom | Look at |
|---|---|
| cache hit rate dropped and stayed down | did the P0–P2 count change? A new persisted system message moves everything after it |
| usage per turn creeping up | `memory.md` size, an `AGENTS.md` that grew, or a skill left active (`[Skills] active:` keeps a pointer, not a body) |
| compaction runs often | the history is genuinely long — `/compress` on purpose, or start a session; do not raise the ceiling |
| a turn refused at the gate | the history alone is over 95%: compaction could not shrink it. Start a new session; the line says so |

Measured on a 220-turn soak: 204 messages, ~15k tokens of history, one gate refusal after the fake
API was taught to answer the non-streaming compaction shape. The number to protect is the *prefix*
hit rate, not the frame time.

## 5. Where to change it

| You want | Start at | Pinned by |
|---|---|---|
| the prefix composition (P0–P3 order) | `core/agent/agent_request.cpp` | `test_agent_request` |
| what goes into the capability map | `core/context/context_assembler.cpp` | `test_capabilities` |
| memory trimming rules | `core/context/memory.cpp` | `test_memory` |
| the 90/95% thresholds, the checkpoint text | `Agent::ensureRequestFits`, `injectCheckpoint` | `test_token_estimate`, `test_agent_request` |
| what compaction keeps and drops | `core/agent/compactor.cpp`, `doCompaction` | `test_compactor` |

The one thing not to do: add a per-turn block **before** P3. Every message you put in front of the
dynamic part is a message that must not change, and the cache is spent on keeping it that way.
