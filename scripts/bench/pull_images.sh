#!/usr/bin/env bash
# Pull every task image once, so a scoring run does not wait on the registry.
# Usage: pull_images.sh [list-file] [log-file] [parallel]
# Idempotent: images already present are skipped, so re-running resumes.
set -uo pipefail

TASKS_DIR="${TB_TASKS:-/opt/projv-eval/tb2}"
LIST="${1:-/tmp/images.txt}"
LOG="${2:-/opt/projv-eval/pull.log}"
PAR="${3:-3}"

if [ ! -s "$LIST" ]; then
  grep -h '^docker_image' "$TASKS_DIR"/*/task.toml \
    | sed 's/.*= *"//; s/".*//' | sort -u > "$LIST"
fi

: >"$LOG"
pull_one() {
  img="$1"
  if docker image inspect "$img" >/dev/null 2>&1; then
    echo "SKIP $img" >>"$LOG"
    return 0
  fi
  if docker pull -q "$img" >>"$LOG" 2>&1; then
    echo "OK $img" >>"$LOG"
  else
    echo "FAIL $img" >>"$LOG"
  fi
}
export -f pull_one
export LOG

xargs -a "$LIST" -P "$PAR" -I{} bash -c 'pull_one "$@"' _ {}

{
  echo "---- summary ----"
  echo "ok $(grep -c '^OK' "$LOG") skipped $(grep -c '^SKIP' "$LOG") failed $(grep -c '^FAIL' "$LOG")"
} | tee -a "$LOG"
