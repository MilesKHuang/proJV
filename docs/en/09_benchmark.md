# 09 · Benchmark

How proJV scores on Terminal-Bench 2.1, what the number is worth, and which
tasks could not be scored.

## What was run

- **Benchmark**: Terminal-Bench 2.1, 89 tasks (`laude-institute/terminal-bench-2`),
  one sample per task (`-k 1`), task timeouts as shipped (`task.toml`).
- **Model**: `deepseek-flash` (DeepSeek-V4.1-Flash), `reasoning_effort = "high"`,
  `max_turns = 400`.
- **Agent**: proJV 0.9.0, Linux build, driven headless through
  `projv run -p <task> --approve always --jsonl` by the Harbor adapter in
  `tests/eval/projv_agent.py`.
- **Two arms**: `plain` sends the task instruction as-is; `wish` prefixes it
  with `/wish` (proJV's goal loop: TODO checklist, stop after two idle rounds once the list
  is clear).
- **Runner**: Harbor 0.28.0, Docker 29 inside WSL2 Ubuntu 22.04, one container
  per trial, verifier run in the same container after the agent exits.

## Results

| arm | passed | scored | no score | pass@1 (scored) | pass@1 (of 89) |
|---|---:|---:|---:|---:|---:|
| plain | 59 | 86 | 3 | 68.6% | 66.3% |
| wish | 58 | 81 | 8 | 71.6% | 65.2% |

The two arms are statistically indistinguishable: 59 against 58 passes, with a
standard error of about 5 points on 89 tasks.

**How the missing tasks are counted**: a task with no verifier reward is never
a pass. A task that hits its own time or wall-clock limit is a failure (0), which
is how the benchmark defines it. The "of 89" column counts every no-score task
as 0.

## Tasks without a score

Eight of 89 tasks have no verifier reward in at least one arm. None of them is
a proJV failure of the agent loop; each is an environment limit of this run:

| task | arms | cause | fixable here |
|---|---|---|---|
| `qemu-alpine-ssh`, `qemu-startup` | both | task image is Debian 11 (glibc 2.31); proJV needs GLIBC_2.34, and `libcurl4` is absent | rebuild on Debian 11 or bundle the loader |
| `mteb-leaderboard` | both | image ~20 GB, environment start exceeds the 600 s limit | pre-pull the image |
| `mteb-retrieve`, `pytorch-model-cli`, `pytorch-model-recovery`, `torch-pipeline-parallelism` | wish | verifier timeout (900/1800 s); `task.toml` declares `gpus = 0` | not without changing the task |
| `torch-tensor-parallelism` | wish | agent timeout 900 s | not without changing the task |

The five wish-only tasks scored 0 on plain as well, so counting them as 0 for
wish leaves the two arms at 58 and 59 passes.

## One invalid judgement

`large-scale-text-editing` is recorded as 0 on plain although the failure was
not the agent's: its verifier runs `uv`, which tried to reach `pypi.org` while
the machine had no tunnel (`tls handshake eof`). It is marked `fail` with a
`note` in `tests/eval/results/tb2_1_plain.jsonl`. Plain's pass count is
therefore read as 58–59.

## What this run does not prove

- **Single sample.** One trial per task per arm; the standard error on 89 tasks
  is about 5 points. Do not read a difference under ~10 points as real.
- **Run conditions were not identical.** The first plain pass ran while images
  were still being pulled and once under host memory pressure; 27 of its
  failures were re-run on a quiet machine and 18 flipped to pass. The numbers
  above include that re-check. The wish arm ran once, quiet.
- **No agent transcripts were kept.** Each trial kept its verifier output
  (`verifier/<arm>/<task>.txt`), reward and config, but not proJV's JSONL
  transcript or session database: the container is deleted after the trial and
  the run did not write them to `/logs/artifacts`. The adapter now does; older
  trials cannot be recovered.
- **Cost.** About 500 RMB for ~290 trials (resumes included). The initial
  estimate (2–5 USD per arm) was wrong by roughly 10x.

## Where the data lives

- `tests/eval/results/tb2_1_plain.jsonl`, `tb2_1_wish.jsonl` — one line per
  task: `status` (`pass` / `fail` / `no_score`), `reward`, `trial`, `job`,
  `error`, `verifier_log`, `note`.
- `tests/eval/results/verifier/<arm>/<task>.txt` — the verifier's stdout for
  the recorded trial.
- `tests/eval/results/README.md` — field reference.

## Reproduce

`scripts/bench/README.md` has the full procedure and the one-command entry
point (`scripts/bench/run_all.sh`). The adapter is `tests/eval/projv_agent.py`.
