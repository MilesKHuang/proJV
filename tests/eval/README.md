# tests/eval — Terminal-Bench adapter

Not part of the ctest suite: these files drive proJV through Harbor, the
runner behind Terminal-Bench 2.x. Nothing here runs on a normal build.

| File | What it is |
|---|---|
| `projv_agent.py` | `ProjvAgent(BaseInstalledAgent)`: unpacks the release into the task container and runs `proJV_tui run -p ... --approve always --jsonl` |

Usage, from a machine with Harbor installed:

```bash
PYTHONPATH=tests/eval harbor run -p <tasks-dir> -a projv_agent:ProjvAgent \
    -m deepseek-flash --ak mode=plain -n 4 -k 1
```

`--ak mode=wish` prefixes the instruction with `/wish`. The DeepSeek key is read
from `DEEPSEEK_API_KEY` and written only into the container's
`projv_files/config.toml`, never onto a command line.

Two things the adapter must set, or the run scores zero for the wrong reason:

- `--approve always`: headless `run` otherwise denies every approval request and
  exits 3.
- `--max-turns 400`: proJV's own loop stops at the ceiling; the task's wall
  clock is Harbor's.

The helper scripts under `scripts/bench/` own the environment-specific parts
(Docker mirrors, image pre-pull, arm runner, result merge); see
`doc/review/benchmark_run.md`.
