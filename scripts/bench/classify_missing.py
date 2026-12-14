"""For the tasks that still have no reward, print the error of their latest trial."""

from __future__ import annotations

import re
from pathlib import Path

ROOT = Path("/opt/projv-eval/jobs")
ARMS = {
    "plain": ["full-plain2", "full-plain2b", "full-plain2c", "full-plain2d",
              "full-plain2e", "plain-flips"],
    "wish": ["full-wish", "full-wish2"],
}
TASKS = sorted(p.name for p in Path("/opt/projv-eval/tb2").iterdir() if p.is_dir())

for arm, jobs in ARMS.items():
    scored = set()
    trials_by_task: dict[str, list[Path]] = {}
    for job in jobs:
        for t in (ROOT / job).glob("*__*"):
            task = t.name.split("__", 1)[0]
            trials_by_task.setdefault(task, []).append(t)
            if (t / "verifier" / "reward.txt").exists():
                scored.add(task)
    print(f"=== {arm}: {len(scored)} scored, missing {len(TASKS) - len(scored)}")
    for task in TASKS:
        if task in scored:
            continue
        trials = sorted(trials_by_task.get(task, []), key=lambda p: p.stat().st_mtime)
        if not trials:
            print(f"{task:28} never started")
            continue
        t = trials[-1]
        exc = t / "exception.txt"
        text = exc.read_text(errors="ignore") if exc.exists() else ""
        classes = re.findall(r"harbor[\w.]*\.(\w+Error)", text)
        lines = [ln.strip() for ln in text.strip().splitlines() if ln.strip()]
        msg = lines[-1][:120] if lines else "(no exception)"
        print(f"{task:28} {t.name:42} {','.join(sorted(set(classes)))[:28]:28} {msg}")
