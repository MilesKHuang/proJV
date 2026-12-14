#!/usr/bin/env bash
# Pull every task image once, so a scoring run never waits on Docker Hub.
# Idempotent: images already present are skipped, so re-running resumes.
set -uo pipefail

LIST="${1:-/tmp/images.txt}"
LOG="${2:-/opt/projv-eval/pull.log}"
PAR="${3:-3}"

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

echo "---- summary ----" >>"$LOG"
grep -c '^OK' "$LOG" | sed 's/^/ok /' >>"$LOG"
grep -c '^SKIP' "$LOG" | sed 's/^/skipped /' >>"$LOG"
grep -c '^FAIL' "$LOG" | sed 's/^/failed /' >>"$LOG"
