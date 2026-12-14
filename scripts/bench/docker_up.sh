#!/usr/bin/env bash
# Start dockerd inside WSL2 without systemd, detached so it survives the
# invoking shell. Idempotent: prints the server version either way.
set -euo pipefail

if docker info >/dev/null 2>&1; then
  docker info --format 'docker {{.ServerVersion}} already up'
  exit 0
fi

setsid nohup dockerd >/tmp/dockerd.log 2>&1 < /dev/null &
for i in $(seq 1 30); do
  if docker info >/dev/null 2>&1; then
    docker info --format 'docker {{.ServerVersion}} started'
    exit 0
  fi
  sleep 1
done
echo "dockerd failed to start; last log lines:" >&2
tail -20 /tmp/dockerd.log >&2
exit 1
