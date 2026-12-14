#!/usr/bin/env bash
# Re-run only the tasks that have no verifier reward in ANY of the given jobs.
# Usage: resume_arm.sh <plain|wish> <new-job> <job-dir> [<job-dir> ...]
set -euo pipefail

MODE="${1:?mode}"
OUT_JOB="${2:?job name}"
shift 2

EVAL="${EVAL:-/opt/projv-eval}"
TASKS_DIR="${TB_TASKS:-$EVAL/tb2}"
B="$(cd "$(dirname "$0")" && pwd)"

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
for task_dir in "$TASKS_DIR"/*/; do
  task="$(basename "$task_dir")"
  if [ -z "${DONE[$task]:-}" ]; then
    ARGS+=(-i "$task")
    count=$((count + 1))
  fi
done

echo "resuming $count tasks into $OUT_JOB"
bash "$B/run_arm.sh" "$MODE" 4 "$OUT_JOB" "${ARGS[@]}"
