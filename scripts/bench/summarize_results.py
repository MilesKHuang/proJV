"""Summarize Harbor job results into a Markdown table.

Usage: summarize_results.py jobs/full-plain [jobs/full-wish ...]
Reads <job>/result.json and the per-trial result.json files, prints one row
per arm plus the tasks that failed, so a score can be checked task by task.
"""

from __future__ import annotations

import json
import sys
from pathlib import Path


def load(path: Path) -> dict:
    with path.open(encoding="utf-8") as fh:
        return json.load(fh)


def main(argv: list[str]) -> int:
    if not argv:
        print(__doc__)
        return 2
    print("| arm | trials | passed | failed | errors | pass@1 |")
    print("|---|---:|---:|---:|---:|---:|")
    for job in argv:
        root = Path(job)
        result = load(root / "result.json")
        stats = result.get("stats", {})
        for name, ev in stats.get("evals", {}).items():
            rewards = ev.get("reward_stats", {}).get("reward", {})
            passed = len(rewards.get("1.0", []))
            failed = len(rewards.get("0.0", []))
            errors = ev.get("n_errors", 0)
            total = passed + failed + errors
            rate = (passed / (passed + failed)) if (passed + failed) else 0.0
            print(
                f"| {name} | {total} | {passed} | {failed} | {errors} | {rate:.1%} |"
            )
        print()
        for name, ev in stats.get("evals", {}).items():
            rewards = ev.get("reward_stats", {}).get("reward", {})
            if rewards.get("0.0"):
                print(f"failed in {name}:")
                for trial in rewards["0.0"]:
                    print(f"- {trial}")
                print()
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
