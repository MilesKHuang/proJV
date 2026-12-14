"""Print each task's reward in both arms (for the unscored ones)."""

from __future__ import annotations

from pathlib import Path

ROOT = Path("/opt/projv-eval/jobs")
PLAIN = ["full-plain2", "full-plain2b", "full-plain2c", "full-plain2d",
         "full-plain2e", "plain-flips"]
WISH = ["full-wish", "full-wish2"]


def collect(jobs: list[str]) -> dict[str, str]:
    out: dict[str, str] = {}
    for job in jobs:
        for t in (ROOT / job).glob("*__*"):
            r = t / "verifier" / "reward.txt"
            if r.exists():
                out[t.name.split("__", 1)[0]] = r.read_text().strip()
    return out


p = collect(PLAIN)
w = collect(WISH)
for task in [
    "mteb-leaderboard", "mteb-retrieve", "pytorch-model-cli", "pytorch-model-recovery",
    "qemu-alpine-ssh", "qemu-startup", "torch-pipeline-parallelism", "torch-tensor-parallelism",
]:
    print(f"{task:28} plain={p.get(task, '-')} wish={w.get(task, '-')}")
