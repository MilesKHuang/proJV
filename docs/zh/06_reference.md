# 参考

## 斜杠命令（在输入框里打）

| 命令 | 作用 |
|---|---|
| `/` | 命令菜单，按当前安装的内容生成 |
| `/<squad> <主题>` | 运行一个已安装 squad；只打 `/<squad>` 看用法 |
| `/squad list` | 已安装的 squad |
| `/skill` · `/skill <名> [文字]` | 列出 skill · 把某个 skill 注入下一回合 |
| `/wish <目标>` · `/wish` · `/wish cancel` | 开始 wish · 看状态 · 停（清单保留） |
| `/compress` | 立刻压缩历史 |
| `/approval` · `/approval clear` | 看策略与记住的命令 · 全部忘记 |
| `/end_task <id>` · `/end_task all` | 停掉后台任务 |
| `/help` | 快捷键与命令清单 |
| `/workspace` | 工具被限制在哪个目录 |

squad 和 skill 都是文件：`/squad list` 和 `/skill` 读文件夹，所以看到的即已安装的。

## 快捷键（TUI）

| 键 | 作用 |
|---|---|
| Enter | 发送；Shift+Enter 换行 |
| Esc | 停止当前回合（会话完好） |
| F2 | 设置：模型、key、审批模式、工具链路径 |
| F3 | 新会话（同时列角色） |
| F4 | 打开已保存的会话 |
| F5 | MCP 服务器：开关、重启 |
| F6 | 主题菜单 |
| F7 面板 · F8 TODO · F9 dock · F10 模型 | 其余面板 |
| Ctrl+D | 退出（有回合在跑时会先问） |

窗口把这些动作放在自己的按键和按钮上，输入区会有提示。

## `config.toml`

只由设置表单写。值得知道的字段：

| 键 | 含义 |
|---|---|
| `api_key`、`base_url`、`model` | 请求发往哪里 |
| `max_tokens`、`temperature`、`reasoning_effort` | 采样；effort 是 none/low/high/max |
| `context_window` | 0 = 按模型推导 |
| `approval_mode` | `strict` / `balanced` / `loose` —— 危险命令问得多严 |
| `approval_grants` | 你说过"总是允许"的那些原文命令 |
| `cpp_compiler_path`、`python_path`、`clang_format_path` | 工具用的工具链路径 |
| `theme_name` | 启动主题 |
| `osc_status` | 向宿主终端汇报 working/blocked/done（OSC 7501） |
| `subagent_fanout`、`subagent_max_parallel` | 只读助手扇出与其上限 |
| `snapshots_max_workspace_gb`、`snapshots_keep_days` | `/undo` 容量与保留 |

## 命令行

```bash
proJV_tui                       # 终端界面
proJV_tui run -p "…" [--jsonl] [--max-turns N] [--session PATH] [--approve always|never]
proJV_tui --help | --version
proJV_studio                    # 窗口
proJV_studio --demo-chat --screenshot shot.png     # 固定对话，不用 key
proJV_studio --dump-view-model out.json            # 把推导导出成 JSON
proJV_studio --frame-stats                         # 每帧毫秒，输出到 stdout
proJV_tui --bench-frames 300 --bench-out f.json    # 一段帧的 fps
```

## 程序读写的文件

| 路径 | 何时读 | 谁写 |
|---|---|---|
| `projv_files/config.toml` | 每次启动 | 设置表单（F2） |
| `projv_files/prompts/*.md` | F3 / 新会话 | 你；首次运行生成种子 |
| `projv_files/skills/<名>/SKILL.md` | `/skill` 或匹配时 | 你 |
| `projv_files/squads/<名>/` | 运行时 | 你 |
| `projv_files/mcp.json` | 每回合前 | 你 |
| `projv_files/memory.md` | 每回合 | 模型，通过 `update_memory` |
| `projv_files/sessions/*.db` | 打开时 | 运行时 |
| `projv_files/logs/*.log` | — | 运行时（保留 7 天） |

## 内建工具

文件：`read_file`、`write_file`、`edit_file`、`md_file`、`format_file`、`list_dir`、`file_search`、
`grep_files`。运行：`exec_shell`、`task_output`。网络：`web_search`、`fetch_url`。Agent：
`dispatch_agents`、`run_squad`、`view_image`、`update_todo`、`update_memory`、`wish_decide`、
`wish_block`。外加 `pytool/` 里的每个工具与你启用的每个 MCP 服务器。

一个请求携带哪些工具是**每回合**决定的，模型看到的能力清单就是那一份 —— 不在表里的工具不会被描述。

## 环境变量

| 变量 | 作用 |
|---|---|
| `PROJV_NO_OSC=1` | 永不发送 OSC 7501，即使 `osc_status` 开着 |
| `PROJV_LOG_LEVEL` | 文件日志的 loguru 级别（Release 默认 WARNING） |
