# v0.8.7a - the daily pane gets its own instructions back

**0.8.7a is 0.8.7 plus one fix**: the scheduled assistant was running with no role
prompt at all. Its session began at the user's task message, and the three system
messages every other session starts with - the role, `[ENVIRONMENT]`, `[PROJECT]` -
were simply not there. It still behaved: it had read its own `prompt.md` once with
`read_file`, and the tool list and the capability map come from the runtime. That is
why it survived a release without anybody noticing.

## What was wrong

The day is opened by `useSessionFile()`: create the day's database, or open the one
already there. Both branches clear the session first - the previous conversation must
not leak into the new file - and neither branch put the fixed prefix back. So the first
turn of every day ran on a session whose first message was the task line.

Nothing on the caller's side could paper over it, because the daily role is not in
`prompts/`: it lives in `projv_files/daily/prompt.md`, reaches the agent through
`replaceSystemPrompt()`, and that call rewrites memory only. Rebuilding the prefix from
the prompt files would have quietly swapped in the main assistant's role instead.

## The fix

`useSessionFile()` takes the messages at the head of the session before it clears
anything, and puts them back when the new session has none:

- the bytes are the ones the session already had, so the caller's role survives and
  nothing is rebuilt or re-decided;
- the restore is written to the day's database too, so reopening that file later reads
  the prefix back instead of depending on the process that created it;
- the guard is a single `front().role == "system"` check, so a session that opened its
  database with the prefix intact is untouched.

Two private helpers on `SessionRuntime`. No public API change, no studio change, no
change to `replaceSystemPrompt`.

## Test worth naming

`tests/unit/test_session_init.cpp` - the daily pane's own sequence in one case:
`initialize()`, `replaceSystemPrompt()` with the daily text, `useSessionFile()` on a
fresh path. The first three messages must be system/role, system/`[ENVIRONMENT]`,
system/`[PROJECT]`, the role must be the caller's text, and a *second* runtime opening
the same file must read them back.

`proJV_tests`: 635 cases, all green.

---

The rest of this note is 0.8.7 and the 0.8.6 round, unchanged.

# v0.8.7 - the daily assistant deletes what it absorbed, and only that

**0.8.7 is 0.8.6b plus one change**: the scheduled assistant no longer has its
reports deleted *for* it. It writes the parent report, then removes the children
itself, through one tool whose whole boundary is that folder. Two `routine.json`
fields come with it, and one of them (`covers`) is what makes a monthly or yearly
report add up at all.

## The driver stopped deleting

Until 0.8.6 the driver removed the absorbed children by itself: the moment the
parent report existed and was non-empty, every report whose name fell in the same
period went. Three things were wrong with that, all for the same reason - it decided
on the model's behalf:

- The submission never listed the children, while the role text said "read the
  reports named in the message". The model had to go looking; the driver deleted by
  file-name window whether or not anything had been read.
- The deletion ran on the next poll, up to a minute later, with no idea whether the
  turn that wrote the report was still running.
- "Written" meant "exists and is not empty" - which a two-line placeholder also is.

Now the message carries the list (absolute paths, from the same function the driver
used), and the model calls `absorb_report` once, after writing the parent. That tool
refuses every path outside `daily/reports/`, refuses a parent that is missing or
empty, and checks every child before removing the first one. It is registered only
for the resident pane - the one session where nobody can answer an approval dialog -
and the capability is the permission: it cannot reach `routine.json`, `prompt.md`,
`db/` or the workspace at all. `"cleanup": "keep"` turns the call off and says so in
the message.

`prompt.md` is upgraded in place only while it is still the shipped text (anchored,
idempotent, a `.bak` beside it - the rule every seeded prompt already follows). A
role you rewrote is never touched, and the pane says in its transcript that it kept
the children.

## `covers`: which period the report is about

A monthly task anchored at `day: 1`, `09:00` is about the month that just ended. The
code used to think otherwise: the window **and** `{month}` / `{year}` pointed at the
month that had started hours earlier, so last month's weeklies were never summarised
and the report was named after the new month.

`"covers": "previous"` moves the moment back one period, for both the window and the
placeholders, with the day clamped to what that period has (31 March minus one month
is 28 February). Omitted it stays `current`, which is exactly the old behaviour - no
file name changes under an existing `routine.json`.

## Tests worth naming

- `tests/unit/test_absorb_tool.cpp` - the children go and the parent never does; a
  missing or empty parent; one path outside the folder refusing the whole call
  (proving the legal sibling was not removed first); a directory; the parent listed
  as its own child; an already-gone child reported instead of thrown; no folder
  configured; missing arguments.
- `tests/unit/test_daily_driver.cpp` - the submission naming every child and no
  older one, the empty window saying so and asking for nothing, `cleanup: keep`
  never naming the tool, `covers: previous` for the monthly and yearly cases, the
  month-end clamp, `current` unchanged, unknown values falling back, and
  `ensureFiles` upgrading an untouched v1 role while leaving a rewritten one alone.
- `tests/unit/test_prompt_upgrade.cpp` - the `daily.md` branch: once, idempotent,
  and never for another role file.

`proJV_tests`: 634 cases, all green. `ctest` runs it plus the studio copy probe.

---

The rest of this note is 0.8.6b and the 0.8.6 round, unchanged.

# v0.8.6b - the window no longer goes deaf while it thinks

**0.8.6b is 0.8.6a plus one fix**: the studio window could stop responding while a
turn was in flight - the title bar read "(Not Responding)" and Windows ended the
program - and it happened when you switched away from the window, dragged it, or
brought it back from the notification area. Everything else is identical, so treat
0.8.6a as superseded.

## The window that kept drawing where nobody could see it

The frame loop drew and presented a frame on every iteration, whether or not the
window could be seen. The tray made that a real path (0.8.6a is where it arrived):
closing the window hides it, the loop keeps running on purpose - the daily pane has
to keep its schedule while hidden - and it kept calling `SwapBuffers` on a surface
that would never be presented. That call can block inside the graphics driver. While
it blocks, the thread pumps no messages, and a window that does not pump for five
seconds is exactly what Windows calls "not responding". The source already knew: the
screenshot path carries the comment "a hidden window has nothing to present and
vsync could block". The tray path had no such guard.

- A window that is hidden or minimized now gets no frame at all: no new frame, no
  draw, no swap. It still **ticks** - fifty times a second, on a message wait rather
  than a spin - so a hidden pane keeps its turn, the daily schedule keeps its slots,
  and a tray click or a restore is handled on the next message.
- `--screenshot` is exempt, because it renders a hidden window on purpose.
- A finished turn is still announced while hidden: the beep and the taskbar flash
  are the turn, which is the whole reason the tray exists.

## What is left open, stated plainly

The freeze was reported, not reproducible on demand: two OS records (`AppHangB1`,
one for the previous binary and one for the current one) and a log that stopped at
the minute of the hang. The blocked swap is the only place in that loop that can stop
the message pump, so it is gone - but a fix without a reproduction is a hypothesis,
and this note says so instead of claiming more.

What turns the next occurrence into evidence rather than a guess: a watchdog thread
now watches the UI thread's heartbeat, and a frame that has not advanced for more than
two seconds writes one warning per second to `projv_files/logs/proJV-<date>.log`:

```text
[studio] the UI thread has not advanced a frame for N ms
```

There is no new unit test for this, and that is deliberate: the message loop is not
reachable headlessly, and a test asserting "the loop has an `if`" would prove nothing.
`proJV_tests` (616 cases), `ctest` and the studio copy probe are the same set as
0.8.6a, and they stay green.

---

The rest of this note is the 0.8.6 round, unchanged.

This is the personal-assistant round. The terminal agent stayed the agent it was;
what is new is that proJV now remembers you across sessions, gives its
conversations names, and - in the studio - opens on an assistant that runs on a
schedule whether or not anyone is watching. Four earlier bugs had to go first,
because each of them would have broken the new thing in a way that looks like the
model's fault.

**0.8.6a is 0.8.6 plus one fix**: the daily view is a conversation you can type into. 0.8.6 shipped it read-only - the composer was disabled and Enter was refused, which reads as a broken window however good the reason was. Everything else is identical, so treat 0.8.6 as superseded.

Nothing in your `projv_files` is migrated by hand. The new files are seeded on first
start and never overwrite what is there.

## One runner per pane, so ESC means ESC

The studio kept ONE child-process runner for the whole process and handed it to
every pane. `Cancel()` targets "the runner's current child", which is exactly right
for one session and exactly wrong for two: pressing ESC in one pane killed another
pane's shell command, and two panes could not run a command at the same time.

Every pane now owns its runner, created with it and destroyed with it. The runner's
own invariant is unchanged and still written down in `platform/iprocess_runner.h`:
one child at a time, the lock held for the whole child, `Cancel()` only ever
reaching its own child. Adding a runner means adding an owner, never a pool.

## A memory that survives the conversation

`projv_files/memory.md` is one file, cross-project, holding three sections: how you
work (`Profile`), what you are doing lately (`Doing`), and results you accepted
(`Achievement`). The model maintains it with a new tool, `update_memory`, and every
turn starts with the file injected as a `[MEMORY]` block right after the capability
map.

- Hard caps, because a memory file that grows without a bound becomes a second copy
  of the codebase: 4 KiB in total, 120 characters per item, 10 / 7 / 10 items. Over
  a cap the **oldest** entry goes, and the injected block says that it did.
- What it must not hold: architecture, directory trees, file lists, code, logs,
  config bodies. That is `AGENTS.md`'s job, and repeating it makes the file useless
  within a month.
- Empty memory injects nothing at all, so a fresh install sends exactly the bytes it
  sent before this feature existed. An unchanged file produces a byte-identical
  block, which is what keeps the KV prefix cache hitting.
- `/clear` does not clear it: it is not part of any session database.

## Session titles, without touching the file name

The first request of a conversation now asks DeepSeek for a short title
(`"title": {"enabled": true}`), stored in a new `session_meta` table. `F4` in the
terminal and Open in the window show it - through one shared rule
(`view_model::formatSessionRow`), so the two front-ends cannot disagree about what
a saved session is called.

- Asked **once**: only while the session has no title and nothing has been answered
  in it yet. Reopening an old session tomorrow never asks again.
- The file name is the identity and never changes: `session_<timestamp>.db`. A title
  is a label.
- No title came back (the first answer was a tool call, or the server refused)? The
  first user message is used, cut to 24 characters.
- The cost is stated rather than hidden: on that one request the provider picks the
  sampling parameters itself (it ignores `temperature` and parallel tool calls) and
  may wait up to five seconds for the title. The title itself is not billed.

## The daily pane: it is there before you ask for it

The studio now opens on a **Daily** card, with `Sessions (0/5)` below it. No session
is created at start-up; `+ New` starts the first one. The assistant behind that card
has its own runtime, its own runner, its own database per day and its own folder:

```text
projv_files/daily/
  prompt.md          its role (no shell: nobody is there to approve one)
  routine.json       what runs, when, and what it writes
  routine/*.md       optional longer instructions per period
  state.json         the last submission per task (written by proJV)
  db/YYYY-MM-DD.db   one conversation per day, the last 7 kept
  reports/           daily/ weekly/ monthly/ yearly/
```

- `routine.json` is a list of tasks: `period` (daily/weekly/monthly/yearly), `at`
  (`HH:MM`), an anchor (`weekday`, `day`, `month`), a `prompt`, optional
  `instructions`, an `output` template with `{date}` / `{week}` / `{month}` /
  `{year}`, a `format`, and `absorb`.
- Only the current period's slot fires. A slot you slept through is history, not a
  backlog.
- `absorb` deletes the child reports **of the period this report covers** - a weekly
  brief eats its own week's dailies, not every daily ever written - and only after
  its own report exists and is non-empty. A name the code does not recognise is left
  alone.
- The pane cannot be closed and has no shell: it runs unattended, so it is given the
  tools that cannot block on a dialog. You can still talk to it - a line typed in
  the daily view goes into the same conversation, next to the scheduled ones.
- `projv_files/daily/` is invisible to your normal conversations: refused both ways,
  and its path is not even named in the environment block.
- Crossing into a new day is `newChat()` and then the day's database, in that order
  and with nothing submitted in between.

## Tray, notifications, login start-up

- Closing the studio window hides it to the notification area; the daily pane keeps
  running and the tray icon brings the window back. `Exit` in the tray menu (or Quit
  in the app) really quits.
- A desktop without a tray icon keeps the old rule: closing the window quits. That is
  the Linux case today - see "Known limits".
- A turn that ends while the window is not focused sends a desktop notification
  (Windows: a flashing taskbar button plus the system sound) instead of only beeping.
- Two new `config.toml` keys, both default `true`, both in `F2`: `desktop_notify` and
  `desktop_autostart`. Turning autostart off **removes** the login entry rather than
  leaving a stale one.

## Tests worth naming

- `tests/unit/test_memory.cpp` - append/replace, the three sections staying separate,
  the oldest-item trim, the 120-code-point cut landing between characters, and a
  block that is byte-identical for an unchanged file.
- `tests/unit/test_session_title.cpp` - the request rule (no title yet AND nothing
  answered), the JSON the client sends, and `delta.title` read from the same chunk
  that carries `finish_reason` - the early return that used to drop it.
- `tests/unit/test_session_meta.cpp` - title round trip through a close/reopen, a
  pre-title database still opening (and listing) unchanged, and the file name never
  moving.
- `tests/unit/test_daily_driver.cpp` - slots for all four periods including the last
  minute of a month, ISO week placeholders across a year boundary, the submitted text
  carrying an absolute output path, and `absorb` taking only its own period.
- `tests/unit/test_tool_paths.cpp` - `projv_files/daily` refused both ways and left
  out of `describe()` for every session except the resident pane.

`proJV_tests`: 616 cases, all green. `ctest` runs it plus the studio copy probe, and
the headless end-to-end harness reports `0 failure(s)` across 49 checks.

## Known limits

- **Linux has no tray and no desktop notification.** The autostart half is
  implemented (the freedesktop `~/.config/autostart` entry); the tray and the
  notification need an AppIndicator client and libnotify, and a tray that half-works
  is worse than none. `platform/desktop_linux.cpp` says where to plug them in, so on
  Linux closing the window quits.
- **The daily pane has no shell.** Its lines arrive from `routine.json`, and a line
  you type goes into the same conversation; nothing it does can raise an approval
  dialog nobody is there to answer.
- **A missed daily brief is not retried.** If the machine is off at 08:30, that day
  simply has no brief.

## Upgrade

No config key, session schema, skill format or tool signature changed in a way that
needs a hand edit:

- `memory.md`, `daily/prompt.md`, `daily/routine.json` and `daily/routine/*.md` are
  created on first start if missing, and never overwrite an existing file.
- Old sessions still open, still list, and show their file name where a title does
  not exist yet. `session_meta` is added to a database the first time a title is
  written.
- `absorb` used to delete every report under the absorbed folder; it now only touches
  the period being summarised, so an older report that survived is kept.
