#!/usr/bin/env bash
# Run one arm of the Terminal-Bench 2.1 suite with proJV.
#   run_arm.sh <plain|wish> [concurrency] [job-name] [extra harbor args...]
# The DeepSeek key is read from the user's config.toml, never echoed.
set -euo pipefail

MODE="${1:?usage: run_arm.sh plain|wish [n] [job] [extra...]}"
N="${2:-4}"
JOB="${3:-arm-$MODE-$(date +%m%d-%H%M)}"
shift 3 2>/dev/null || true

KEY="$(sed -n "s/^api_key = '\(.*\)'/\1/p" /mnt/d/ws/projv_files/config.toml | tr -d '\r')"
if [ -z "$KEY" ]; then
  echo "no api_key found in /mnt/d/ws/projv_files/config.toml" >&2
  exit 2
fi
export DEEPSEEK_API_KEY="$KEY"
export PYTHONPATH=/mnt/d/ws/proJV/tests/eval

cd /opt/projv-eval
exec /opt/projv-eval/venv/bin/harbor run \
  -p /opt/projv-eval/tb2 \
  -a projv_agent:ProjvAgent \
  -m deepseek-flash \
  --ak "mode=$MODE" \
  -n "$N" -k 1 -y \
  --agent-setup-timeout-multiplier 2 \
  -o /opt/projv-eval/jobs \
  --job-name "$JOB" \
  "$@" 2>&1 | tee "/opt/projv-eval/run-$JOB.log"
