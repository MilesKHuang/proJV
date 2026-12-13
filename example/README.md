# The SDK examples, in reading order

Eleven programs, each under twenty lines, each standing for one thing the SDK owns. They need
no API key: without one, `projv::demoConfig()` answers from a canned model. Read them in this
order; the number on the file is the chapter.

```bash
cmake --build build --config Release --target projv_demos
build/examples/Release/01_ask            # one turn, one answer
build/examples/Release/01_ask sk-...     # the same program over real HTTP
```

| # | File | What it shows | The one call it turns on |
|---|---|---|---|
| 01 | `01_ask.cpp` | One conversation turn, blocking, no command parsing | `Harness::ask` |
| 02 | `02_stream.cpp` | The event stream: deltas, tool calls, phases, usage | `Harness::onEvent` |
| 03 | `03_tool.cpp` | Giving the model one of *your* functions | `Harness::use(CustomTool)` |
| 04 | `04_approve.cpp` | Who may run a command: deny / once / always | `Harness::onApprovalAnswer` |
| 05 | `05_state.cpp` | The session as one value, for a status line | `Harness::state` + `onState` |
| 06 | `06_context.cpp` | The role prompt and fixed blocks are the host's words | `HarnessConfig::role` / `blocks` |
| 07 | `07_sessions.cpp` | Conversations that outlive the process | `sessions` / `openSession` |
| 08 | `08_tasks.cpp` | A background task reports itself, with no new message | `onTask` + the pump |
| 09 | `09_cancel.cpp` | One call stops the turn, the tool and every sub-agent | `Harness::cancel` |
| 10 | `10_squad.cpp` | A squad of roles as one blocking call | `activate(Func::Squad, ...)` |
| 11 | `11_daily.cpp` | A resident assistant that wakes on a schedule | `DailyScheduler` |

Two rules the files follow, and why:

- **No assertions.** These are for a reader. The acceptance lives in `tests/sdk/*_goal.cpp`
  (`ctest -L sdk`): same capabilities, assertions, non-zero exit on failure, no key needed.
- **No fixtures.** No temp directories, no counters, no `support.h`: a demo that needs them is
  a test wearing the wrong name.
