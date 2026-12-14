#!/usr/bin/env bash
# Terminal-Bench run prerequisites inside WSL2 Ubuntu (root).
# - Docker Hub is unreachable here, so route pulls through public mirrors.
# - Keep everything outside the repo: /opt/projv-eval holds venv, tasks, jobs.
set -euo pipefail

mkdir -p /etc/docker
cat > /etc/docker/daemon.json <<'JSON'
{
  "registry-mirrors": [
    "https://docker.m.daocloud.io",
    "https://docker.1ms.run"
  ]
}
JSON

pkill dockerd 2>/dev/null || true
sleep 3
nohup dockerd >/tmp/dockerd.log 2>&1 &
sleep 8
docker info --format 'docker {{.ServerVersion}} cgroup {{.CgroupVersion}}'
docker pull alexgshaw/regex-log:20251031
