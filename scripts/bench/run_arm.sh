#!/usr/bin/env bash
# Run one arm of Terminal-Bench 2.1 with proJV.
#   run_arm.sh <plain|wish> [concurrency] [job-name] [extra harbor args...]
# The key comes from $DEEPSEEK_API_KEY, or from the api_key line of
# ${PROJV_CONFIG_TOML:-/mnt/d/ws/projv_files/config.toml}; it is never echoed.
set -euo pipefail

MODE="${1:?usage: run_arm.sh plain|wish [n] [job] [extra...]}"
N="${2:-4}"
JOB="${3:-arm-$MODE-$(date +%m%d-%H%M)}"
shift 3 2>/dev/null || true

REPO="${REPO:-/mnt/d/ws/proJV}"
EVAL="${EVAL:-/opt/projv-eval}"
CFG="${PROJV_CONFIG_TOML:-/mnt/d/ws/projv_files/config.toml}"

KEY="${DEEPSEEK_API_KEY:-}"
if [ -z "$KEY" ] && [ -f "$CFG" ]; then
  KEY="$(sed -n "s/^api_key = ['\"]\(.*\)['\"]/\1/p" "$CFG" | tr -d '\r')"
fi
if [ -z "$KEY" ]; then
  echo "no API key: export DEEPSEEK_API_KEY or point PROJV_CONFIG_TOML at a config.toml" >&2
  exit 2
fi
export DEEPSEEK_API_KEY="$KEY"
export PYTHONPATH="$REPO/tests/eval${PYTHONPATH:+:$PYTHONPATH}"

cd "$EVAL"
exec "$EVAL/venv/bin/harbor" run \
  -p "$EVAL/tb2" \
  -a projv_agent:ProjvAgent \
  -m deepseek-flash \
  --ak "mode=$MODE" \
  -n "$N" -k 1 -y \
  --agent-setup-timeout-multiplier 2 \
  -o "$EVAL/jobs" \
  --job-name "$JOB" \
  "$@" 2>&1 | tee "$EVAL/run-$JOB.log"
