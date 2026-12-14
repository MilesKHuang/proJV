# 09 · 基准测试

proJV 在 Terminal-Bench 2.1 上拿到多少分、这个分能说明什么、哪些题没能判分。

## 跑了什么

- **基准**：Terminal-Bench 2.1，89 道题（`laude-institute/terminal-bench-2`），
  每题一个样本（`-k 1`），任务超时按 `task.toml` 原样。
- **模型**：`deepseek-flash`（DeepSeek-V4.1-Flash），`reasoning_effort = "high"`，
  `max_turns = 400`。
- **Agent**：proJV 0.9.0，Linux 构建，由 `tests/eval/projv_agent.py` 通过 Harbor 适配器
  以 `projv run -p <题面> --approve always --jsonl` 无头驱动。
- **两臂**：`plain` 原样发送题面；`wish` 在题面前加 `/wish`（proJV 的目标循环：
  TODO 清单，连续两轮空转才停）。
- **运行器**：Harbor 0.28.0，WSL2 Ubuntu 22.04 里的 Docker 29，每个 trial 一个容器，
  agent 退出后在同一容器里跑判分。

## 结果

| 臂 | 通过 | 已判分 | 无分 | pass@1（已判分） | pass@1（按 89） |
|---|---:|---:|---:|---:|---:|
| plain | 59 | 86 | 3 | 68.6% | 66.3% |
| wish | 58 | 81 | 8 | 71.6% | 65.2% |

两臂在统计上无法区分：59 对 58，89 题的标准误约 5 个百分点。

**没判分的题怎么算**：没有拿到 verifier reward 的题永远不算通过；撞到题目自带的
时间/墙钟上限算失败（0 分），这是基准自己的定义。“按 89”一列把无分题一律记 0。

## 没有分数的题

89 题里有 8 题至少一个臂没有 verifier reward。没有一题是 proJV 的 agent 循环失败，
全是这次运行的环境限制：

| 题 | 哪些臂 | 原因 | 能不能修 |
|---|---|---|---|
| `qemu-alpine-ssh`、`qemu-startup` | 两臂 | 题目镜像实际是 Debian 11（glibc 2.31），proJV 需要 GLIBC_2.34，且缺 `libcurl4` | 用 Debian 11 重编或打包加载器 |
| `mteb-leaderboard` | 两臂 | 镜像约 20 GB，环境启动超过 600 秒上限 | 预拉镜像 |
| `mteb-retrieve`、`pytorch-model-cli`、`pytorch-model-recovery`、`torch-pipeline-parallelism` | wish | verifier 超时（900/1800 秒）；`task.toml` 写着 `gpus = 0` | 不改题目就修不了 |
| `torch-tensor-parallelism` | wish | agent 超时 900 秒 | 不改题目就修不了 |

只在 wish 缺的这 5 题在 plain 里同样是 0 分，所以把它们按 0 分计入 wish 后，两臂仍停在
58 与 59 次通过。

## 一个无效的判定

`large-scale-text-editing` 在 plain 记为 0，但失败原因不在 agent：它的判分脚本要跑
`uv`，当时机器没开代理，`pypi.org` 不通（`tls handshake eof`）。它在
`tests/eval/results/tb2_1_plain.jsonl` 里状态是 `fail`，`note` 写明了这一点。因此 plain
的通过数读作 58–59。

## 这次结果不能证明什么

- **单样本。** 每题每臂只跑一次；89 题的标准误约 5 个百分点，10 分以内的差距不要当真。
- **两臂的运行条件不相同。** plain 第一次跑的时候镜像还在拉、还碰上过宿主机内存压力；
  其中有 27 个失败在一台空闲机器上复跑，18 个翻成正分。上面的数字已经包含这次复核。
  wish 臂是一次安静环境下跑完的。
- **没有保存 agent 轨迹。** 每个 trial 留了判分输出（`verifier/<arm>/<task>.txt`）、
  reward 和 config，但没留 proJV 的 JSONL 轨迹和会话库：容器跑完即删，当时没有写
  `/logs/artifacts`。适配器现在已经会写；旧的 trial 找不回来。
- **成本。** 约 290 个 trial 花了约 500 元（含续跑）。最初估的“每臂 2–5 美元”错了约 10 倍。

## 数据在哪

- `tests/eval/results/tb2_1_plain.jsonl`、`tb2_1_wish.jsonl` —— 每题一行：
  `status`（`pass` / `fail` / `no_score`）、`reward`、`trial`、`job`、`error`、
  `verifier_log`、`note`。
- `tests/eval/results/verifier/<arm>/<task>.txt` —— 被记录那次 trial 的判分 stdout。
- `tests/eval/results/README.md` —— 字段说明。

## 复现

`scripts/bench/README.md` 有完整步骤和一键入口（`scripts/bench/run_all.sh`）。
适配器是 `tests/eval/projv_agent.py`。
