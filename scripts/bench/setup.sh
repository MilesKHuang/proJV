#!/usr/bin/env bash
# One-time setup for a Terminal-Bench 2.1 run of proJV.
# Designed for Ubuntu 22.04 in WSL2, run as root. Idempotent: re-running only
# fills what is missing. Everything lands in /opt/projv-eval, never in the repo.
#
# Requirements:
#   - the tunnel on (task images come from Docker Hub mirrors, but the task
#     verifiers download uv from GitHub at scoring time)
#   - ~50 GB free for the task images
set -euo pipefail

REPO="${REPO:-/mnt/d/ws/proJV}"
EVAL="${EVAL:-/opt/projv-eval}"
PIP_INDEX="${PIP_INDEX:-https://pypi.tuna.tsinghua.edu.cn/simple}"
mkdir -p "$EVAL"

echo "[1/5] packages"
need=()
for t in docker cmake g++ make; do command -v "$t" >/dev/null 2>&1 || need+=(1); done
if [ "${#need[@]}" -gt 0 ] || ! dpkg -s libcurl4-openssl-dev >/dev/null 2>&1; then
  apt-get update -qq
  DEBIAN_FRONTEND=noninteractive apt-get install -y -qq \
    docker.io docker-compose-v2 python3-pip python3-venv \
    build-essential cmake libcurl4-openssl-dev
fi

echo "[2/5] docker registry mirrors"
mkdir -p /etc/docker
cat >/etc/docker/daemon.json <<'JSON'
{
  "registry-mirrors": [
    "https://docker.m.daocloud.io",
    "https://docker.1ms.run"
  ]
}
JSON

echo "[3/5] python 3.12 + Harbor"
if [ ! -x "$EVAL/venv/bin/harbor" ]; then
  python3 -m pip install -q -i "$PIP_INDEX" uv || python3 -m pip install -q uv
  uv python install 3.12
  uv venv "$EVAL/venv" --python 3.12
  uv pip install --python "$EVAL/venv/bin/python" --index-url "$PIP_INDEX" harbor
fi
"$EVAL/venv/bin/harbor" --version

echo "[4/5] Terminal-Bench 2.1 tasks"
if [ ! -d "$EVAL/tb2" ] || [ "$(ls -d "$EVAL"/tb2/*/ 2>/dev/null | wc -l)" -ne 89 ]; then
  curl -sL -o "$EVAL/tb2.tar.gz" \
    https://codeload.github.com/laude-institute/terminal-bench-2/tar.gz/refs/heads/main
  tar xzf "$EVAL/tb2.tar.gz" -C "$EVAL"
  rm -rf "$EVAL/tb2"
  mv "$EVAL"/terminal-bench-2-* "$EVAL/tb2"
fi
echo "tasks: $(ls -d "$EVAL"/tb2/*/ | wc -l)"

echo "[5/5] build proJV for Linux"
bash "$REPO/scripts/bench/build_projv.sh"

echo "done. next: scripts/bench/run_all.sh"
