#!/usr/bin/env python3
"""Terminal-Bench 2.1 result reports for proJV runs (plain vs wish).

Usage:
  report.py arm LABEL JOB...
  report.py missing JOB...
  report.py compare LABEL_A JOB... -- LABEL_B JOB...
  report.py common  LABEL_A JOB... -- LABEL_B JOB...
  report.py all     LABEL_A JOB... -- LABEL_B JOB...

A trial directory is <task>__<session>; the verifier writes verifier/reward.txt.
When a task appears in several jobs (resumed runs), the newest trial wins.
"""
from __future__ import annotations

import os
import re
import sys
from pathlib import Path

TOOLS_DIR = Path(os.environ.get("TB_TASKS", "/opt/projv-eval/tb2"))
ERROR_RE = re.compile(r"harbor[\w.]*\.(\w+Error)")


def collect(jobs: list[str]) -> dict[str, tuple[float, Path]]:
    """task -> (reward, trial dir), newest trial wins."""
    best: dict[str, tuple[float, float, Path]] = {}
    for job in jobs:
        for trial in Path(job).glob("*__*"):
            reward_file = trial / "verifier" / "reward.txt"
            if not reward_file.exists():
                continue
            try:
                reward = float(reward_file.read_text().strip() or 0)
            except ValueError:
                reward = 0.0
            task = trial.name.split("__", 1)[0]
            mtime = reward_file.stat().st_mtime
            if task not in best or mtime > best[task][0]:
                best[task] = (mtime, reward, trial)
    return {task: (value[1], value[2]) for task, value in best.items()}


def all_tasks() -> list[str]:
    return sorted(p.name for p in TOOLS_DIR.iterdir() if p.is_dir())


def trial_error(trial: Path | None) -> str:
    if trial is None:
        return "never started"
    exc = trial / "exception.txt"
    text = exc.read_text(errors="ignore") if exc.exists() else ""
    classes = sorted(set(ERROR_RE.findall(text)))
    if classes:
        return classes[0]
    if (trial / "verifier" / "reward.txt").exists():
        return ""
    return "no reward"


def split_arms(argv: list[str]) -> tuple[str, list[str], str, list[str]]:
    if "--" not in argv:
        raise SystemExit("missing '--' between the two arms")
    i = argv.index("--")
    a_label, a_jobs = argv[0], argv[1:i]
    b_label, b_jobs = argv[i + 1], argv[i + 2 :]
    if not a_jobs or not b_jobs:
        raise SystemExit("each arm needs at least one job directory")
    return a_label, a_jobs, b_label, b_jobs


def cmd_arm(label: str, jobs: list[str]) -> None:
    scores = collect(jobs)
    total = len(all_tasks())
    passed = sum(1 for r, _ in scores.values() if r >= 1)
    scored = len(scores)
    print(f"{label}: {passed}/{scored} scored = {passed / scored:.1%}" if scored else f"{label}: 0 scored")
    print(f"{label} of {total}: {passed}/{total} = {passed / total:.1%}" if total else "")


def cmd_missing(jobs: list[str]) -> None:
    scores = collect(jobs)
    last_trial: dict[str, Path] = {}
    for job in jobs:
        for trial in Path(job).glob("*__*"):
            task = trial.name.split("__", 1)[0]
            if task not in last_trial or trial.stat().st_mtime > last_trial[task].stat().st_mtime:
                last_trial[task] = trial
    missing = [t for t in all_tasks() if t not in scores]
    print(f"| task | error |")
    print("|---|---|")
    for task in missing:
        print(f"| {task} | {trial_error(last_trial.get(task))} |")
    print(f"missing {len(missing)} of {len(all_tasks())}")


def cmd_compare(a_label: str, a_jobs: list[str], b_label: str, b_jobs: list[str]) -> None:
    a = {k: v[0] for k, v in collect(a_jobs).items()}
    b = {k: v[0] for k, v in collect(b_jobs).items()}
    print(f"| task | {a_label} | {b_label} |")
    print("|---|---:|---:|")
    for task in sorted(set(a) | set(b)):
        av, bv = a.get(task), b.get(task)
        if av == bv:
            continue
        mark = lambda v: "pass" if v == 1 else ("fail" if v is not None else "-")
        print(f"| {task} | {mark(av)} | {mark(bv)} |")


def cmd_common(a_label: str, a_jobs: list[str], b_label: str, b_jobs: list[str]) -> None:
    a = {k: v[0] for k, v in collect(a_jobs).items()}
    b = {k: v[0] for k, v in collect(b_jobs).items()}
    common = sorted(set(a) & set(b))
    ap = sum(1 for t in common if a[t] >= 1)
    bp = sum(1 for t in common if b[t] >= 1)
    print(f"common scored tasks: {len(common)}")
    print(f"{a_label}: {ap}/{len(common)} = {ap / len(common):.1%}")
    print(f"{b_label}: {bp}/{len(common)} = {bp / len(common):.1%}")
    print("disagree:", ", ".join(t for t in common if a[t] != b[t]))


def main(argv: list[str]) -> int:
    if not argv:
        print(__doc__)
        return 2
    cmd, rest = argv[0], argv[1:]
    if cmd == "arm":
        cmd_arm(rest[0], rest[1:])
    elif cmd == "missing":
        cmd_missing(rest)
    elif cmd in ("compare", "common"):
        a_label, a_jobs, b_label, b_jobs = split_arms(rest)
        (cmd_compare if cmd == "compare" else cmd_common)(a_label, a_jobs, b_label, b_jobs)
    elif cmd == "all":
        a_label, a_jobs, b_label, b_jobs = split_arms(rest)
        cmd_arm(a_label, a_jobs)
        cmd_arm(b_label, b_jobs)
        cmd_common(a_label, a_jobs, b_label, b_jobs)
        cmd_compare(a_label, a_jobs, b_label, b_jobs)
    else:
        print(__doc__)
        return 2
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
