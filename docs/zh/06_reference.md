# 06 · 参考

## 斜杠命令（在输入框里打的）

| 命令 | 干什么 |
|---|---|
| `/` | 命令菜单，按你当前装了什么生成 |
| `/<squad> <主题>` | 跑一个已装的 squad；只打 `/<squad>` 会告诉你用法 |
| `/squad list` | 装了哪些 squad |
| `/skill` · `/skill <名字> [文字]` | 列出 skill · 把某个 skill 注入下一回合 |
| `/wish <目标>` · `/wish` · `/wish cancel` | 开一个 wish · 看状态 · 停（清单会保留） |
| `/compress` | 立刻压缩历史 |
| `/approval` · `/approval clear` | 看审批策略和记住的命令 · 全部忘掉 |
| `/end_task <id>` · `/end_task all` | 停掉后台任务 |
| `/help` | 快捷键和命令清单 |
| `/workspace` | 工具被限制在哪个目录 |

squad 和 skill 都是文件：`/squad list` 和 `/skill` 是去读文件夹的，所以你看到的就是装着的。

## 快捷键（TUI）

| 键 | 作用 |
|---|---|
| Enter | 发送；Shift+Enter 换行 |
| Esc | 停掉当前回合（会话本身没事） |
| F2 | 设置：模型、key、审批模式、工具链路径 |
| F3 | 新会话（顺便列角色） |
| F4 | 打开以前保存的会话 |
| F5 | MCP 服务器：开关、重启 |
| F6 | 主题菜单 |
| F7 面板 · F8 TODO · F9 dock · F10 模型 | 其余几个面板 |
| Ctrl+D | 退出（有回合在跑会先问一句） |

窗口里这些动作放在自己的按键和按钮上，输入区会给提示。

## `config.toml`

只有设置表单会写它。值得知道的字段：

| 键 | 意思 |
|---|---|
| `api_key`、`base_url`、`model` | 请求发到哪、用哪个模型 |
| `max_tokens`、`temperature`、`reasoning_effort` | 采样；effort 是 none/low/high/max |
| `context_window` | 0 = 按模型自己推 |
| `approval_mode` | `strict` / `balanced` / `loose` —— 危险命令问得多严 |
| `approval_grants` | 你说过"总是允许"的那些命令原文 |
| `cpp_compiler_path`、`python_path`、`clang_format_path` | 工具用的工具链路径 |
| `theme` | 启动时用哪套主题，填显示名（`"proJV"`、`"Monochrome Dark"`）或文件名（`"projv.json"`）都行 |
| `osc_status` | 往宿主终端上报 working/blocked/done（OSC 7501） |
| `subagent_fanout`、`subagent_max_parallel` | 只读助手的扇出开关和上限 |
| `snapshots_max_workspace_gb`、`snapshots_keep_days` | `/undo` 的容量和保留天数 |

## 命令行

```bash
proJV_tui                       # 终端界面
proJV_tui run -p "…" [--jsonl] [--max-turns N] [--session PATH] [--approve always|never]
proJV_tui --help | --version
proJV_studio                    # 窗口
proJV_studio --demo-chat --screenshot shot.png     # 固定对话，不用 key
proJV_studio --dump-view-model out.json            # 把推导结果导成 JSON
proJV_studio --demo-chat --frame-stats --screenshot s.png   # 写出 s.png.frame.txt：每帧毫秒
proJV_tui --bench-frames 300 --bench-out f.json    # 跑一段帧算 fps
```

## 程序读写的文件

| 路径 | 什么时候读 | 谁写 |
|---|---|---|
| `projv_files/config.toml` | 每次启动 | 设置表单（F2） |
| `projv_files/prompts/*.md` | F3 / 新会话 | 你；第一次运行会生成种子 |
| `projv_files/skills/<名字>/SKILL.md` | `/skill` 或匹配时 | 你 |
| `projv_files/squads/<名字>/` | 跑的时候 | 你 |
| `projv_files/mcp.json` | 每回合之前 | 你 |
| `projv_files/memory.md` | 每回合 | 模型，通过 `update_memory` |
| `projv_files/sessions/*.db` | 打开时 | 运行时 |
| `projv_files/logs/*.log` | — | 运行时（保留 7 天） |

## 内建工具

文件类：`read_file`、`write_file`、`edit_file`、`md_file`、`format_file`、`list_dir`、`file_search`、
`grep_files`。运行类：`exec_shell`、`task_output`。网络类：`web_search`、`fetch_url`。Agent 类：
`dispatch_agents`、`run_squad`、`view_image`、`update_todo`、`update_memory`、`wish_decide`、
`wish_block`。再加上 `pytool/` 里的每个工具，和你启用的每个 MCP 服务器。

一个请求带哪些工具是**每回合**定的，模型看到的能力清单就是那一份 —— 不在表里的工具，模型看不到描述。

## 环境变量

| 变量 | 作用 |
|---|---|
| `PROJV_NO_OSC=1` | 永不发 OSC 7501，哪怕 `osc_status` 是开的 |
| `PROJV_LOG_LEVEL` | 文件日志的 loguru 级别（Release 默认 WARNING） |
