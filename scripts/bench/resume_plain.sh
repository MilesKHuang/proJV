#!/usr/bin/env bash
# Re-run only the tasks the interrupted full-plain2 job never finished.
# Self-contained: the missing list is recomputed from the job directory.
set -euo pipefail

JOBS=/opt/projv-eval/jobs
SRC="$JOBS/full-plain2"
OUT_JOB="${1:-full-plain2b}"

ARGS=()
count=0
for d in "$SRC"/*/; do
  [ -d "$d" ] || continue
  name="$(basename "$d")"
  task="${name%%__*}"
  if [ ! -f "$d/verifier/reward.txt" ]; then
    ARGS+=(-i "$task")
    count=$((count + 1))
  fi
done

echo "resuming $count tasks into $OUT_JOB"
exec bash /mnt/d/ws/proJV/scripts/bench/run_arm.sh plain 4 "$OUT_JOB" "${ARGS[@]}"
