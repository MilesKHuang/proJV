#!/usr/bin/env bash
# The baseline gate, from a POSIX shell. The implementation is scripts/dev/baselines.py,
# which is why the same command works on the Linux CI and on a Windows checkout.
#
#   scripts/dev/baselines.sh --check
#   scripts/dev/baselines.sh --record
set -euo pipefail
here="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
exec python3 "${here}/baselines.py" "$@"
