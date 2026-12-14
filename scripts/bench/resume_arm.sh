#!/usr/bin/env bash
# Run only the tasks that have no verifier reward in ANY of the given job dirs.
# Usage: resume_arm.sh <plain|wish> <new-job> <job-dir> [<job-dir> ...]
set -euo pipefail

MODE="${1:?mode}"
OUT_JOB="${2:?job name}"
shift 2

declare -A DONE=()
for job in "$@"; do
  for d in "$job"/*/; do
    [ -d "$d" ] || continue
    if [ -f "$d/verifier/reward.txt" ]; then
      base="$(basename "$d")"
      DONE["${base%%__*}"]=1
    fi
  done
done

ARGS=()
count=0
for task_dir in /opt/projv-eval/tb2/*/; do
  task="$(basename "$task_dir")"
  [ "$task" = "LICENSE" ] && continue
  [ "$task" = "README.md" ] && continue
  if [ -z "${DONE[$task]:-}" ]; then
    ARGS+=(-i "$task")
    count=$((count + 1))
  fi
done

echo "resuming $count tasks into $OUT_JOB"
bash /mnt/d/ws/proJV/scripts/bench/run_arm.sh "$MODE" 4 "$OUT_JOB" "${ARGS[@]}"
