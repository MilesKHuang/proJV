"""Scores on the tasks both arms actually scored (same task set, same denominator)."""

from __future__ import annotations

from pathlib import Path

ROOT = Path("/opt/projv-eval/jobs")
PLAIN = ["full-plain2", "full-plain2b", "full-plain2c", "full-plain2d",
         "full-plain2e", "plain-flips"]
WISH = ["full-wish", "full-wish2"]


def collect(jobs):
    out = {}
    for job in jobs:
        for t in (ROOT / job).glob("*__*"):
            r = t / "verifier" / "reward.txt"
            if r.exists():
                out[t.name.split("__", 1)[0]] = r.read_text().strip()
    return out


p = collect(PLAIN)
w = collect(WISH)
common = sorted(set(p) & set(w))
pp = sum(1 for t in common if p[t] == "1")
wp = sum(1 for t in common if w[t] == "1")
print(f"common scored tasks: {len(common)}")
print(f"plain pass: {pp}/{len(common)} = {pp/len(common):.1%}")
print(f"wish  pass: {wp}/{len(common)} = {wp/len(common):.1%}")
print("disagree:", [t for t in common if p[t] != w[t]])
print("plain only scored:", sorted(set(p) - set(w)))
print("wish only scored:", sorted(set(w) - set(p)))
