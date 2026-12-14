#!/usr/bin/env bash
# Re-run, with the plain arm, every task that plain failed and wish passed.
# The plain arm ran while images were still being pulled and once hit host
# memory pressure, so a second clean pass tells contention apart from the
# wish loop actually helping.
set -euo pipefail

cd /opt/projv-eval

python3 - <<'PY' > /tmp/flips.txt
from pathlib import Path

def collect(jobs):
    scores = {}
    for job in jobs:
        for t in Path(job).glob("*__*"):
            r = t / "verifier" / "reward.txt"
            if r.exists():
                scores[t.name.split("__", 1)[0]] = r.read_text().strip()
    return scores

plain = collect([
    "jobs/full-plain2", "jobs/full-plain2b", "jobs/full-plain2c",
    "jobs/full-plain2d", "jobs/full-plain2e",
])
wish = collect(["jobs/full-wish", "jobs/full-wish2"])
flips = sorted(t for t, v in plain.items() if v == "0" and wish.get(t) == "1")
print("\n".join(flips))
PY

ARGS=()
while read -r t; do
  [ -n "$t" ] && ARGS+=(-i "$t")
done < /tmp/flips.txt

echo "re-running $(wc -l < /tmp/flips.txt) flipped tasks on plain"
bash /mnt/d/ws/proJV/scripts/bench/run_arm.sh plain 4 plain-flips "${ARGS[@]}"
