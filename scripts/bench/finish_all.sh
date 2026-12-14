#!/usr/bin/env bash
# Fill the gaps left by the interrupted full runs, one arm after the other.
set -euo pipefail
B=/mnt/d/ws/proJV/scripts/bench

bash "$B/resume_arm.sh" plain full-plain2e \
  /opt/projv-eval/jobs/full-plain2 \
  /opt/projv-eval/jobs/full-plain2b \
  /opt/projv-eval/jobs/full-plain2c \
  /opt/projv-eval/jobs/full-plain2d

bash "$B/resume_arm.sh" wish full-wish2 \
  /opt/projv-eval/jobs/full-wish
