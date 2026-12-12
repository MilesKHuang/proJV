# Internals: the approval chain

Three questions, three places. Reading them out of order is how an "approval bug" gets reported
that is really a policy question, or a host question.

```
is this command dangerous?        core/tool/delete_guard.cpp        Verdict{Allow, Ask, Deny}
does this session ask for "Ask"?  Agent::policyNeedsApproval        mode + grants
who answers?                      Agent::awaitApproval              host callback, or the dialog
```

## 1. Is it dangerous

`delete_guard::evaluateCommandPolicy(command)` classifies the text: `Deny` for the red line
(formatting a device, partitioning), `Ask` for deletes, overwrites, redirects into a device,
`git commit/push`, `Allow` for everything else. It is a pure function over the command string, so
it is tested without a turn (`test_delete_guard`), and it has one home: a second classifier would
be a second answer to the same question.

## 2. Does this session ask

`Agent::policyNeedsApproval(verdict, command)` — a `Deny` is never asked (it is refused, there is
no override), an `Allow` never asks, and an `Ask` depends on the mode and on what was remembered:

| `approval_mode` | An `Ask` verdict | "Always" offered |
|---|---|---|
| `strict` | always asks | **no** — nothing is ever remembered |
| `balanced` (default) | asks for destructive commands; a functional overwrite such as `build > log.txt` runs | yes |
| `loose` | runs; only the red line is refused | yes |

`hasGrant(command)` is exact text equality — not a prefix, not a pattern. "Remembered" therefore
means "this one command", which is what makes the list safe to keep.

## 3. Who answers

`Agent::awaitApproval(call)` is called on the turn thread and the turn waits for it:

1. **A host answered first.** If `onApprovalAnswer` is set, the host returns
   `Deny` / `Once` / `Always`; the engine records `Always` **only** when `canAlways()` (i.e. not in
   strict) and calls `rememberGrant()`; `onApproval` (a bool) is the same thing with two answers.
   The host's answer cannot widen the policy: it answers the question it was asked.
2. **Otherwise the dialog.** The engine publishes `pendingApproval_`, sets the phase to
   `AwaitApproval`, and waits on the rendezvous (`approvalCv_`) that `approveTool(0|1|2)` wakes.
   `approveTool(2)` records the grant and asks the runtime to persist it (`onGrantPersist`).
3. **Cancel wins.** If the user pressed Escape while a host was deciding, the answer is discarded:
   `return granted && !cancelRequested_`.

A refusal is not an exception: the tool result comes back with `[error] blocked by policy: <why>`
and the batch is dropped, so the model sees one clear refusal instead of a half-executed batch.

## 4. Where "always" is remembered, and who writes the file

The engine keeps the list in memory (`grants_`, guarded by `approvalMutex_`). It never writes a
file itself: `onGrantPersist(command)` hands the record to the owner. In the app that owner is the
shell (an SDK session with `rememberGrantsIn` set writes one line to that file; with it empty the
list is memory-only, which is what a library should default to).

`rememberGrant()` checks `canAlways()` itself, so a host cannot create a remembered command in
strict mode by calling it directly.

## 5. What to change where

| You want | Change | Pinned by |
|---|---|---|
| a new dangerous pattern | `delete_guard.cpp` | `test_delete_guard` |
| a different default strictness | `Agent`/`HarnessConfig` default, and the table above | `test_approval_policy` |
| grants that survive differently | the owner of `onGrantPersist` (shell / host) | `tests/sdk/approval_goal.cpp` |
| a richer dialog (yes/no/always/cancel) | the front-end's modal; the engine's three answers are already there | `approval_goal`, `test_approval_logic` |

Two invariants worth naming: **the model can never grant itself anything**, and **critically, the
grant is bound to the exact text shown on screen** — the dialog shows `commandOf(call)` and the
grant stores the same string. If a change ever makes those two differ, the feature is a
vulnerability, not a convenience.
