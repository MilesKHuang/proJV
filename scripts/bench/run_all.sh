#!/usr/bin/env bash
# One command: setup -> docker -> pull images -> plain arm -> wish arm -> reports.
# Stop and resume: re-run with RESUME=1 to fill only the tasks still missing.
#
#   bash scripts/bench/run_all.sh            # from the repo root, inside WSL as root
#   N=4 TAG=1214 bash scripts/bench/run_all.sh
set -euo pipefail

B="$(cd "$(dirname "$0")" && pwd)"
REPO="${REPO:-$(cd "$B/../.." && pwd)}"
EVAL="${EVAL:-/opt/projv-eval}"
N="${N:-4}"
TAG="${TAG:-$(date +%m%d-%H%M)}"
JOB_PLAIN="plain-$TAG"
JOB_WISH="wish-$TAG"

export REPO EVAL
bash "$B/setup.sh"
bash "$B/docker_up.sh"
bash "$B/pull_images.sh"

if [ "${RESUME:-0}" = "1" ]; then
  bash "$B/resume_arm.sh" plain "$JOB_PLAIN" "$EVAL"/jobs/plain-*
  bash "$B/resume_arm.sh" wish  "$JOB_WISH"  "$EVAL"/jobs/wish-*
else
  bash "$B/run_arm.sh" plain "$N" "$JOB_PLAIN"
  bash "$B/run_arm.sh" wish  "$N" "$JOB_WISH"
fi

python3 "$B/report.py" all plain "$EVAL/jobs/$JOB_PLAIN" -- wish "$EVAL/jobs/$JOB_WISH"
python3 "$B/export_results.py" --out "$REPO/tests/eval/results" \
  "plain=$EVAL/jobs/$JOB_PLAIN" "wish=$EVAL/jobs/$JOB_WISH"
