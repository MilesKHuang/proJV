"""Merge one arm's trials across job directories and compute pass@1.

Usage: merge_arms.py <arm-label> <job-dir> [<job-dir> ...]
A trial directory is named <task>__<session>; the verifier writes
verifier/reward.txt with 0 or 1. Later jobs win for the same task, so an
interrupted job plus its continuation counts once per task.
"""

from __future__ import annotations

import sys
from pathlib import Path


def main(argv: list[str]) -> int:
    if len(argv) < 2:
        print(__doc__)
        return 2
    arm, jobs = argv[0], argv[1:]
    scores: dict[str, float] = {}
    for job in jobs:
        for trial in sorted(Path(job).glob("*__*")):
            reward = trial / "verifier" / "reward.txt"
            if not reward.exists():
                continue
            task = trial.name.split("__", 1)[0]
            try:
                scores[task] = float(reward.read_text().strip() or 0)
            except ValueError:
                scores[task] = 0.0
    total = len(scores)
    passed = sum(1 for v in scores.values() if v >= 1.0)
    print(f"| {arm} | {passed} | {total} | {passed / total:.1%} |" if total else f"| {arm} | 0 | 0 | n/a |")
    fails = sorted(t for t, v in scores.items() if v < 1.0)
    print("failed:", ", ".join(fails) if fails else "(none)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
