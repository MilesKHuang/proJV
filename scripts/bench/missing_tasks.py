"""List tasks with no verifier reward in the given job dirs.

Usage: missing_tasks.py <job-dir> [<job-dir> ...]
"""

from __future__ import annotations

import sys
from pathlib import Path


def main(argv: list[str]) -> int:
    seen: set[str] = set()
    for job in argv:
        for trial in Path(job).glob("*__*"):
            if (trial / "verifier" / "reward.txt").exists():
                seen.add(trial.name.split("__", 1)[0])
    all_tasks = sorted(
        p.name for p in Path("/opt/projv-eval/tb2").iterdir() if p.is_dir()
    )
    missing = [t for t in all_tasks if t not in seen]
    for t in missing:
        print(t)
    print(f"# missing {len(missing)} of {len(all_tasks)}", file=sys.stderr)
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
