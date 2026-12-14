# scripts/bench — Terminal-Bench 2.1 for proJV

One-command entry point and the pieces behind it. Everything is installed
under `/opt/projv-eval`; the repository only carries these scripts and the
adapter (`tests/eval/projv_agent.py`).

## Prerequisites

- WSL2 Ubuntu 22.04, run as root (or any Linux with Docker + compose v2 and
  Python 3.12).
- The network tunnel **on** for the whole run: Docker Hub is reached through
  mirrors (set by `setup.sh`), but 82 of 89 task verifiers download `uv` from
  `astral.sh` / GitHub at scoring time and fail without it.
- A DeepSeek API key in `$DEEPSEEK_API_KEY`, or in the `api_key` line of
  `/mnt/d/ws/projv_files/config.toml` (override with `PROJV_CONFIG_TOML`).
- About 50 GB of disk for the 89 task images, and roughly 4 RMB per trial
  (measured: ~290 trials ≈ 500 RMB, resumes included).

## One command

```bash
# from the repo root, inside the WSL2 Ubuntu shell as root
bash scripts/bench/run_all.sh
```

It runs `setup.sh` (idempotent), starts Docker, pulls all task images, runs
the plain arm, runs the wish arm, prints the report, and rewrites
`tests/eval/results/`.

Interrupted? Re-run with `RESUME=1`; only tasks without a verifier reward are
run again:

```bash
RESUME=1 bash scripts/bench/run_all.sh
```

## Pieces

| script | what it does |
|---|---|
| `setup.sh` | apt packages, Docker registry mirrors, Python 3.12 + Harbor 0.28 in `/opt/projv-eval/venv`, the 89 tasks in `/opt/projv-eval/tb2`, `build_projv.sh` |
| `build_projv.sh` | Release build (`PROJV_BUILD_STUDIO=OFF`) and the tarball the adapter uploads (`/opt/projv-eval/projv-linux.tar.gz`) |
| `docker_up.sh` | starts `dockerd` when systemd is not used; prints the version |
| `pull_images.sh` | pulls the task images (idempotent, parallel 3) |
| `run_arm.sh` | `run_arm.sh <plain\|wish> [n] [job] [extra harbor args...]` |
| `resume_arm.sh` | `resume_arm.sh <plain\|wish> <new-job> <job-dir>...` — only tasks without a reward |
| `report.py` | `report.py all plain JOB... -- wish JOB...` — per-arm totals, missing tasks, head-to-head |
| `export_results.py` | rewrites `tests/eval/results/` from the job dirs |

Useful knobs: `N=4` concurrency (default 4; 6–8 only on a machine with more
than 16 GB for WSL), `TAG=` job-name suffix, `TB_TASKS=` tasks directory.

## What the runner does per trial

Harbor creates a container from the task image, `projv_agent.py` uploads the
tarball, installs `libcurl4` when the image lacks `libcurl.so.4`, writes
`projv_files/config.toml` (key included, never on a command line), then runs

```
proJV_tui run -p '<instruction>' --jsonl --no-ts --approve always --max-turns 400 \
  --session /logs/artifacts/session.db | tee /logs/artifacts/transcript.jsonl
```

`/logs/artifacts` is Harbor's per-trial bind mount, so the session database and
transcript reach the host even when the trial is killed by a timeout.
`--approve always` is required: without it headless `run` denies every approval
and exits 3.

## Known environment limits

- Task images older than glibc 2.34 (the `qemu-*` tasks are Debian 11, 2.31)
  cannot run the Ubuntu 22.04 build.
- `mteb-leaderboard` ships a ~20 GB image; a cold pull does not finish inside
  Harbor's 600 s environment-start limit. `pull_images.sh` avoids that.
- Five torch/mteb tasks time out on a CPU-only machine (`gpus = 0` in their
  `task.toml`).
- No GPU is attached: Docker here has no NVIDIA runtime and the tasks ask for
  zero GPUs.

The numbers and the counting rules are in `docs/en/09_benchmark.md` and
`docs/zh/09_benchmark.md`; the raw per-task data is in `tests/eval/results/`.
