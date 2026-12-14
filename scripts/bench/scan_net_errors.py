"""Scan verifier stdout of a job for network-failure signatures."""

from __future__ import annotations

import re
import sys
from pathlib import Path

job = Path(sys.argv[1]) if len(sys.argv) > 1 else Path("/opt/projv-eval/jobs/plain-flips")
pat = re.compile(
    r"Could not resolve|Failure when receiving|Connection refused|Connection reset|"
    r"Temporary failure|Network is unreachable|Failed to connect|timed out|Timeout|"
    r"Could not connect|SSL|proxy",
    re.I,
)

rows = []
for trial in sorted(job.glob("*__*")):
    reward_file = trial / "verifier" / "reward.txt"
    reward = reward_file.read_text().strip() if reward_file.exists() else "-"
    stdout = trial / "verifier" / "test-stdout.txt"
    text = stdout.read_text(errors="ignore") if stdout.exists() else ""
    hits = sorted({m.group(0) for m in pat.finditer(text)})
    rows.append((trial.name.split("__", 1)[0], reward, hits, len(text)))

for task, reward, hits, n in rows:
    print(f"{task:28} reward={reward:2} bytes={n:6} net_hits={hits}")
print("total", len(rows))
