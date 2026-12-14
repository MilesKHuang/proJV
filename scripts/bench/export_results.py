#!/usr/bin/env python3
"""Export Terminal-Bench 2.1 trial results into tests/eval/results/.

Usage:
  export_results.py [--out DIR] [--tb-tasks DIR] PLAIN_LABEL=JOB... WISH_LABEL=JOB...

Writes, per arm, one JSONL line per task (89 lines) and copies the verifier
stdout of the chosen trial under verifier/<arm>/<task>.txt. The chosen trial is
the newest one with a reward; tasks without a reward keep the newest attempt
and status "no_score".
"""
from __future__ import annotations

import argparse
import json
import re
import shutil
from pathlib import Path

ERROR_RE = re.compile(r"harbor[\w.]*\.(\w+Error)")

# Judgements known to be invalid for a reason outside the task itself.
NOTES = {
    ("plain", "large-scale-text-editing"): (
        "verifier could not reach pypi.org (tunnel was off): tls handshake eof; "
        "recorded 0 by the verifier, but the judgement is invalid"
    ),
}


def pick_trials(jobs: list[str]) -> dict[str, tuple[Path, float | None]]:
    """task -> (trial dir, reward or None). Reward wins over no-reward, then newest."""
    chosen: dict[str, tuple[Path, float | None, float]] = {}
    for job in jobs:
        for trial in Path(job).glob("*__*"):
            task = trial.name.split("__", 1)[0]
            reward_file = trial / "verifier" / "reward.txt"
            reward: float | None = None
            if reward_file.exists():
                try:
                    reward = float(reward_file.read_text().strip() or 0)
                except ValueError:
                    reward = 0.0
                mtime = reward_file.stat().st_mtime
            else:
                mtime = trial.stat().st_mtime
            prev = chosen.get(task)
            better = prev is None
            if prev is not None:
                prev_reward, prev_mtime = prev[1], prev[2]
                better = (reward is not None and prev_reward is None) or (
                    (reward is None) == (prev_reward is None) and mtime > prev_mtime
                )
            if better:
                chosen[task] = (trial, reward, mtime)
    return {task: (trial, reward) for task, (trial, reward, _) in chosen.items()}


def error_class(trial: Path) -> str:
    exc = trial / "exception.txt"
    if not exc.exists():
        return ""
    classes = sorted(set(ERROR_RE.findall(exc.read_text(errors="ignore"))))
    return classes[0] if classes else ""


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--out", default="tests/eval/results")
    ap.add_argument("--tb-tasks", default="/opt/projv-eval/tb2")
    ap.add_argument("arms", nargs="+", help="LABEL=JOB[,JOB...]")
    args = ap.parse_args()

    out = Path(args.out)
    tasks = sorted(p.name for p in Path(args.tb_tasks).iterdir() if p.is_dir())
    (out / "verifier").mkdir(parents=True, exist_ok=True)

    arms: dict[str, list[str]] = {}
    for spec in args.arms:
        label, jobs = spec.split("=", 1)
        arms[label] = jobs.split(",")

    for label, jobs in arms.items():
        picked = pick_trials(jobs)
        ver_dir = out / "verifier" / label
        ver_dir.mkdir(parents=True, exist_ok=True)
        lines = []
        for task in tasks:
            if task not in picked:
                lines.append({
                    "task": task, "arm": label, "status": "no_score",
                    "reward": None, "trial": None, "error": "never started",
                })
                continue
            trial, reward = picked[task]
            note = NOTES.get((label, task), "")
            verifier_src = trial / "verifier" / "test-stdout.txt"
            verifier_rel = ""
            if verifier_src.exists():
                dst = ver_dir / f"{task}.txt"
                shutil.copyfile(verifier_src, dst)
                verifier_rel = dst.relative_to(out).as_posix()
            if reward is None:
                status = "no_score"
                error = error_class(trial)
            else:
                status = "pass" if reward >= 1 else "fail"
                error = ""
            lines.append({
                "task": task, "arm": label, "status": status,
                "reward": reward, "trial": trial.name,
                "job": trial.parent.name, "error": error,
                "verifier_log": verifier_rel, "note": note,
            })
        with (out / f"tb2_1_{label}.jsonl").open("w", encoding="utf-8") as fh:
            for line in lines:
                fh.write(json.dumps(line, ensure_ascii=False) + "\n")
        passed = sum(1 for l in lines if l["status"] == "pass")
        scored = sum(1 for l in lines if l["status"] in ("pass", "fail"))
        print(f"{label}: {passed}/{scored} scored, {len(tasks) - scored} without a score")

    return 0


if __name__ == "__main__":
    raise SystemExit(main())
