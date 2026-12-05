# v0.8.7b - a window that closes when you close it

**0.8.7b takes two things back to 0.8.4**: the notification-area icon and the
per-session resource reader. Everything 0.8.6 and 0.8.7 added stays - the daily pane,
memory across sessions, named sessions, one runner per pane - but the window no longer
hides itself, and the CPU / memory / GPU figures are read the way they were before that
rewrite. And the frame loop now runs at a fixed 30 frames per second.

## What the trail said

The report was "it goes unresponsive, and the resource numbers are wrong", with the
suspicion on the GPU query and the rendering. Two facts settled it:

- `src/platform/system_stats_win.cpp` did not change a single byte between 0.8.0 and
  0.8.7a (`git log` has one commit for that file). A version boundary that puts the
  hang after 0.8.4 cannot be explained by code that never moved.
- Measured on the machine this was written on, with both readers driven exactly the way
  the studio drives them (every 16 ms: publish the pids, take a snapshot): the sampler
  costs **0.7 % of one core** in the 0.8.x version and 0.0 % in the rewrite, and the
  worst snapshot on the UI thread is **3.9 ms**. The GPU counters are enumerated once
  (190 ms, 266 instances) and then read for 0.3 ms - on the sampler's own thread, never
  on the frame path.

What 0.8.6 added was the tray. `WM_CLOSE` stopped quitting and started hiding the
window, so "this window exists but cannot be presented" became a state a user reaches
on purpose - and the loop kept presenting into it every frame. A swap on such a surface
can block inside the graphics driver, and while it blocks the thread pumps no messages.
That is what Windows reports as "not responding" and then ends the program (the event
log holds the records). 0.8.6b stopped drawing while hidden, which turned a permanent
hang into a freeze on the first frame after a restore. Neither is worth keeping to save
a tray icon.

## What changed

- **Closing the window quits, on every desktop.** `WM_CLOSE` posts `WM_QUIT` again and
  `SDL_WINDOWEVENT_CLOSE` ends the loop. `ISystemTray`, `CreateSystemTray`, the Win32
  tray window and its menu are gone (`src/platform/idesktop.h`, `desktop_win.cpp` -155
  lines, `desktop_linux.cpp`); the desktop notifier and the login item stay.
- **The hidden-window branch and the heartbeat watchdog are gone** with them: the loop
  is pump, tick, draw, swap, in one straight line again. A surface that is presented
  continuously never goes stale, so it never has a stale surface to come back from.
- **Resource sampling is the 0.8.4 reader**: `Toolhelp32` for the process tree,
  `GetProcessTimes` / `GetProcessMemoryInfo` for CPU and memory, and
  `\GPU Engine(*)\Utilization Percentage` plus `\GPU Process Memory(*)\Dedicated
  Usage` every 3 s for the GPU. Every tracked session gets its descendants counted, so
  a `cmd -> python` child is inside its own session's figure.
- **A fixed 30 fps.** `swapInterval` is 0 and each frame is scheduled against a
  deadline (`nextFrame += 1000 / 30`) instead of "sleep 8 ms after whatever this frame
  cost". The deadline absorbs Windows' ~15.6 ms timer granularity - a late frame is
  followed by a shorter sleep, so the rate does not drift - and a frame that overruns
  resyncs instead of bursting. The SDL half paces itself the same way.
- **Docs, both languages**: `05-daily.md` and `studio-gui.md` now say "closing the
  window quits" and describe the 30 fps deadline instead of the hidden-window guard.

## What this costs

- **The daily pane is no longer resident.** It runs while the window is open; a task
  that came due while proJV was closed is picked up on the next launch, when the driver
  sees the day (or the week) moved on and switches to the fresh database. Nothing is
  lost, but nothing is written at 09:00 either if nobody opened the window.
- **The wildcard GPU query is the old cost.** On the machine this was measured on it is
  0.7 % of one core with the window idle. The comment that used to sit in the file said
  29.5 % - that was measured on a different machine, and anyone building on hardware
  like that one gets that number back. The trade is deliberate: a figure that is right,
  every three seconds, over a figure that is cheap and up to a minute stale.

## Tests

`proJV_tests` - 635 cases, all green. `ctest`: 2/2 (`proJV_tests`, `studio_copy_probe`).
Clean Release build from an empty tree, Windows, MSVC 2019.

## One more thing

I don't like NVIDIA.
