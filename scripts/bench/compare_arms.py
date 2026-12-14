"""Task-by-task comparison of two arms (plain vs wish).

Usage: compare_arms.py <label-a> <job-dir...> -- <label-b> <job-dir...>
Prints totals and the tasks where the arms disagree.
"""

from __future__ import annotations

import sys
from pathlib import Path


def collect(jobs: list[str]) -> dict[str, float]:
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
    return scores


def main(argv: list[str]) -> int:
    if "--" not in argv:
        print(__doc__)
        return 2
    split = argv.index("--")
    a_label, a_jobs = argv[0], argv[1:split]
    b_label, b_jobs = argv[split + 1], argv[split + 2 :]
    a = collect(a_jobs)
    b = collect(b_jobs)

    def rate(d: dict[str, float]) -> str:
        p = sum(1 for v in d.values() if v >= 1)
        return f"{p}/{len(d)} ({p / len(d):.1%})" if d else "0/0"

    print(f"{a_label}: {rate(a)}")
    print(f"{b_label}: {rate(b)}")
    print()
    print(f"| task | {a_label} | {b_label} |")
    print("|---|---:|---:|")
    for task in sorted(set(a) | set(b)):
        av = a.get(task)
        bv = b.get(task)
        if av == bv:
            continue
        mark = lambda v: "pass" if v == 1 else ("fail" if v is not None else "-")
        print(f"| {task} | {mark(av)} | {mark(bv)} |")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
