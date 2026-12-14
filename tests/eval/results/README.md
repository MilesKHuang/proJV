# Terminal-Bench 2.1 results

Snapshot of the Terminal-Bench 2.1 run described in `docs/en/09_benchmark.md`
(`docs/zh/09_benchmark.md`). Data as of 2026-12-14.

| file | what it is |
|---|---|
| `tb2_1_plain.jsonl` | 89 lines, one per task, plain arm |
| `tb2_1_wish.jsonl` | 89 lines, one per task, wish arm |
| `verifier/plain/*.txt`, `verifier/wish/*.txt` | verifier stdout of the recorded trial |

Each JSONL line:

| field | meaning |
|---|---|
| `task` | Terminal-Bench task name |
| `arm` | `plain` (instruction as-is) or `wish` (`/wish` goal loop) |
| `status` | `pass` (reward 1), `fail` (reward 0), `no_score` (no verifier reward) |
| `reward` | verifier reward, `null` when there is no score |
| `trial` | Harbor trial directory name (`<task>__<session>`) |
| `job` | Harbor job directory the recorded trial came from |
| `error` | exception class when `no_score`, else empty |
| `verifier_log` | path under `verifier/` of the trial's stdout, empty if none |
| `note` | human annotation, e.g. an invalid judgement |

## Headline

| arm | passed | scored | no score | pass@1 (scored) | pass@1 (of 89) |
|---|---:|---:|---:|---:|---:|
| plain | 59 | 86 | 3 | 68.6% | 66.3% |
| wish | 58 | 81 | 8 | 71.6% | 65.2% |

## What `no_score` means

A task with no verifier reward is never counted as a pass. In the "of 89"
figures it counts as 0. Reasons for
the 8 tasks without a score are listed in `docs/en/09_benchmark.md`; in short:
two qemu tasks (Debian 11 glibc too old for the binary), `mteb-leaderboard`
(20 GB image, 600 s environment start limit), and five wish-only timeouts
(CPU-only torch/mteb tasks with `gpus = 0` in `task.toml`).

## Known invalid judgement

`large-scale-text-editing`, plain: `status` is `fail` and `note` explains that
the verifier could not reach `pypi.org` while the tunnel was off. Plain's pass
count is therefore read as 58–59.

## Not included

proJV's JSONL transcripts and session SQLite databases: they lived inside the
task container, which Harbor deletes after the trial. The adapter now writes
both to `/logs/artifacts` (`tests/eval/projv_agent.py`), so a re-run keeps them.
