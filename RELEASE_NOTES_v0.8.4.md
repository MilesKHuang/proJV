# v0.8.4 - a long task keeps going, and the context has one rule

Long work failed in a way that looked like the model's fault: given a big enough
task it would announce that it was out of turns or out of context and stop. Three
things caused it, and none of them was the model being lazy. The instructions it
was given told it to wrap up; the numbers that decide when to compact did not
agree with the numbers that decide what may be sent; and the summary it was handed
after each compaction was shaped like a handover.

This release fixes those, and three things around them. No new tool, no new config
key, no session-schema change.

## Stop telling it to stop

Five pieces of text, each of which a model reads as "finish now":

- the context warning said "keep responses very concise";
- two failed tool calls said "give your final answer now, do not use more tools";
- running out of reasoning budget said "do not produce a long chain of thought";
- the wish prompt said "if you truly cannot proceed, call wish_block";
- the compactor's output shape was "Progress / In Progress / Blocked / Next step".

They now say what is true: the context is compacted automatically, a failure means
change the approach, rework is normal work, and the compactor writes a work log for
a session that continues. Wish mode also reports its budget ("pass 12 of 50"), so
"not enough turns" is not something it can invent -- and the first pass in which it
calls no tool at all now gets a nudge naming the open checklist, instead of quietly
becoming the last one. The 50-pass ceiling and the two-idle-pass stop are unchanged.

## One context rule, checked where the request is sent

The old scheme had four different bases: the status bar at 75%/90% of the input
budget, the compactor at 80% of the raw window, the warning at 75% of the window,
and the destructive prune at the input budget. Compaction's own trigger counted
content and reasoning but not tool-call arguments or images, so it always fired
late, and the prune ran whether or not the summary had worked.

There are now two thresholds, both relative to the input budget, both checked in
one place: immediately before a request goes out.

- at 90% the model is asked to write its state to `doc/checkpoint.md` and carry on;
- at 95% the older turns are summarised -- and 95% is also the send ceiling, so a
  request still over it is not sent and the turn says so instead of gambling on an
  HTTP 400.

Compaction reports three states (`Done` / `Skipped` / `Failed`). Only `Done` may
drop the originals it covers; a failure keeps the whole history and says why. The
destructive prune leaves a visible `[compacted: ...]` line instead of silently
deleting the oldest messages. The compactor's input cap went from 24K to 96K
characters, and the tool schemas are counted in the estimate now, so the status bar
and the send gate finally agree on one number.

## A 413 is a context overflow too

DeepSeek answers an over-long prompt with 413 ("request body too large") as well as
with a 400 that names the maximum context length. The retry path treated 413 as a
48 MiB gateway limit: it dropped the attachments, resent the same text, and told the
user to start a new session. It now shrinks either way -- drop attachments, compact,
prune, retry -- and it tells a context overflow apart from a 401, a 402 and a 429
instead of compacting three times on an expired key. When the error body names the
real window, that number is adopted, so a model that is 128K while we assume 1M
stops failing every long turn.

## `run` has something to say

`projv run` printed an empty body: `events.h` defines 17 event kinds and only 8 had
a producer, so the readable transcript showed turns and nothing inside them. Text,
thinking, tool calls, tool results and diffs are produced now, from the agent's own
callbacks. The transcript labels them -- `[thinking]`, `[answer]`, `[tool]`,
`[ok]` / `[error]`, then the diff -- once per switch, not per token. Tool arguments
are cut to a head plus their size, so a `write_file` call is one line instead of the
whole file; the payload stays in the session database.

## The studio's three dividers move

The left column's width was a per-frame formula, the dock's width was a token, and
the handle between Sessions and Files changed the cursor and threw the drag away.
All three drag now, a double-click restores the default, and the limits live in
`studio/design/chrome.{h,cpp}` so the path that reads a size and the path that drags
it cannot disagree. Not persisted: a restart is how the defaults come back.

## TODO asks once

`update_todo(done)` archived the checklist unconditionally, so a model could file
away a half-done plan. It now refuses once while `[*]` or `[ ]` lines remain, names
them, and archives on the second call. Only those two markers count -- a bare-line
list from `init` is not treated as unfinished work.

## Tests worth naming

- `tests/unit/test_api_errors.cpp` pins the classifier: an overflow, its production
  variant, a 413 size error, and the three that must NOT be treated as overflow
  (401, 402, 429).
- `tests/unit/test_todo_tool.cpp` drives the tool through the registry: refuse, keep
  the list, archive on the second call, and question a new list again.
- `tests/unit/test_studio_chrome.cpp` pins the geometry and the drag limits with no
  ImGui in the room.
- `tests/unit/test_session_runtime.cpp` covers the argument head and the wire shape
  of the five kinds that had no producer.
- `tests/unit/test_prompt_upgrade.cpp` covers the one migration this release needs:
  an install whose `compactor.md` still has the handover scaffold gets the new one.

`proJV_tests`: 585 cases, 8443 assertions, all green. `ctest` runs it plus the studio
copy probe, and the headless end-to-end harness reports `0 failure(s)`.

## Upgrade

Nothing to migrate by hand: no config key, session schema, skill format or tool
signature changed. Drop the new binary (or package) in place; it keeps the
`projv_files` next to it. `compactor.md` is rewritten on the next load **only** if it
still carries the old "#### Blocked" scaffold -- a prompt you rewrote yourself is
left alone.
