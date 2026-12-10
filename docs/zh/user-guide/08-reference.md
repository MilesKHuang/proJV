# 08 - 参考

> [English](../../en/user-guide/08-reference.md) | **中文**

> 快捷键、`/` 命令、`config.toml` 配置项，都在这一页。

## 快捷键

| 键 | 作用 |
|----|------|
| `F1` | 帮助：命令与键位，可滚动 |
| `F2` | 配置 |
| `F3` | 新对话 |
| `F4` | 打开历史会话（选择器） |
| `F5` | MCP server（开关 / 重启） |
| `F6` | 视觉系统：选主题（再按 `F7` 编辑它的颜色） |
| `F7` | 视觉系统 · 颜色层 |
| `F8` | 思考链展开 / 折叠 |
| `F9` | 切换 Dock（TODO + 后台任务） |
| `F10` | 切换模型（从 API 拉取） |
| `Tab` | 切换角色 |
| `↑` / `↓` | 按行滚动聊天区 |
| `PgUp` / `PgDn` | 按页滚动 |
| `Enter` | 发送 |
| `Esc` | 运行中取消 / 清空输入 / 空闲时先确认再退出 |
| `Ctrl+C` | 无动作：终端用它复制选区 |

运行中（非 Idle）时，会改动会话的键不起作用，只在聊天区留下一句
`busy -- finish the current turn first`。这些键是：`F3`（新对话）、`F4` 会话选择的
`Enter`、`F10` 模型选择的 `Enter`、`Tab`（角色），以及 `F2` 对话框的保存。
打开选择器（`F4`、`F10`）只是浏览，仍然允许，只有真正执行才拦截。`F5` 照常打开和
列表，但运行中面板里显示的就是这句话，`Enter` 和 `R` 都不会作用到服务器。
纯展示类按键（`F1`、`F6`-`F9`）始终可用。窗口版（studio）拒绝同样的动作，并把同一句话
写在状态行里。

窗口版把同一张表画在三处，每个入口都是一个线条图标：对话的四个动作（New、Sessions、
Reasoning、Dock）是对话区右侧常驻的一列圆形按钮，四个系统设置（视觉系统、MCP、Config、
Help）在标题区最右上角，Role 与 Model 是输入框上方的两个胶囊。悬停任意图标会显示它的
快捷键和当前状态。`F6` 打开视觉系统的主题卡片层，`F7` 直接进当前主题的颜色编辑层——
一个面板，两层。

## 命令

| 命令 | 作用 |
|------|------|
| `/help` | 聊天内帮助 |
| `/compress` | 摘要早期消息 |
| `/undo` | 撤销上一轮的文件改动；`/undo!` 连你手动改过的也一起丢弃 |
| `/restore N` | 把工作区回滚到第 N 轮开始前；需要 `/restore N confirm` |
| `/workspace` | 打印当前工作区 |
| `/wish <想要的成品>` | 许愿模式：要你自己定下待决问题、一直做到 TODO 清单清空。单独 `/wish` 看进度，`/wish cancel` 停下并保留清单。上限 50 轮，且模型能看到自己在第几轮，所以"轮次不够"不再是它能给的理由 |
| `/end_task <id>` / `/end_task all` | 停掉后台任务（整棵进程树一起杀） |
| `/approval` | 查看当前审批档位和"永久允许"的命令；`/approval clear` 全部忘掉 |
| `/skill list` | 列出已安装技能 |
| `/<编排> <主题>` | 运行编排，例如 `/monica D:\proj` |
| `@<路径>` | 附加图片（仅 Flash 模型） |

在输入框里打 `/`，上方会列出命令：继续打字实时过滤，`↑`/`↓` 移动，`Enter` 把命令填进输入框（**不发送**），`Esc` 只关清单。打了空格（如 `/monica `）清单自动消失，不会挡住你要打的主题。

## 内置工具

| 工具 | 作用 |
|------|------|
| `read_file` | 读文件；大文件用 `start_line`/`end_line`（单次 1000 行 / 100KB） |
| `write_file` | 写小文件（8KB 上限，`mode="append"` 追加） |
| `edit_file` | 精确替换一段文本 —— 改代码的正道 |
| `md_file` | 写 / 改 `.md`（模板、按节替换） |
| `grep_files` | 按正则搜工作区；`max_results` 最大 500 |
| `file_search` | 按文件名找文件 |
| `list_dir` | 目录树，支持 `depth` 与 `exclude` |
| `format_file` | clang-format，或纯空白清理兜底 |
| `exec_shell` | 执行命令（需要审批，最长 30 分钟）。长输出保留**最后** 400 行（`tail_lines` 10-2000，或 `full_output` 最多 200 KB）。`background: true` 会作为 `bg#N` 转到后台；它结束时模型会被告知并自己接着干，窗口空闲也一样 |
| `web_search` | DeepSeek 搜索 API |
| `fetch_url` | DeepSeek 抓取 API（返回 Markdown） |
| `update_todo` | TODO 面板：`init` / `update` / `done` |
| `wish_decide` | 只在许愿模式下：记录一个替你做的决定 |
| `wish_block` | 只在许愿模式下：放弃并说明缺什么 |
| `task_output` | 读后台任务的输出（与 `exec_shell` 同样的尾部截断） |
| `run_squad` | 在对话中启动一个编排 |
| `view_image` | 看磁盘上的图片；图片在下一轮以 user 消息送达（仅 Flash 模型） |

`diagram_tool` 不是内置的，它是示例 pytool（`projv_files/pytool/diagram_tool/`，
需要 Graphviz）。

## config.toml

| 键 | 含义 |
|----|------|
| `api_key` | DeepSeek Key |
| `model` | `deepseek-flash`（默认）或 `deepseek-v4-pro` |
| `base_url` | 接口地址，默认 `https://api.deepseek.com` |
| `max_tokens` | 回复预算（默认 65536）。超出 [1024, 65536] 的值在加载时被钳制并告警；撞到 `finish_reason=length` 后的重试不会降低它 |
| `temperature` | 默认 0.0（思考模式下官方不生效） |
| `reasoning_effort` | 思考强度：`none` / `low` / `high` / `max`，默认 `max`；`none` 表示关闭思考（官方默认强度为 `high`） |
| `context_window` | 0 = 自动 |
| `theme` | 当前主题名 |
| `subagent_fanout` | 默认 `true`。注册 `dispatch_agents` 工具：agent 可以把一批自足的问题交给只读助手（只能读、列目录、搜索、抓网页，永远不能写、不能执行，也不能再往下派）。一个问题就是一批里的一条任务。关掉时工具真的不存在，能力图和请求前缀随之失去它。它取代已退役的 `readonly_dispatch`：旧键读一次作兼容，下次保存即擦除 |
| `subagent_max_parallel` | 默认 `16`。全局上限 N：限制一次 `dispatch_agents` 同时跑几个只读助手，同时把每个 squad 的 `max_parallel` 钳到它以下。squad 的值超过 N 时被调小、不报错——不能因为动了一个旋钮就让五个自带 squad 加载失败 |
| `osc_status` | `true`（默认）：用 OSC 7501 把 `working` / `blocked` / `done` / `error` 上报给宿主终端；不认识的终端会直接忽略，输出被重定向时不多写一个字节。正常退出留 `clear`；中断退出（关窗口）留 `error`，让这次运行在宿主列表里仍然可见。`PROJV_NO_OSC=1` 强制关闭 |
| `cpp_compiler_path` | 可选，编译类任务用 |
| `python_path` | pytool 解释器；留空 = `python` |
| `clang_format_path` | `format_file` 用的二进制；留空 = 走 PATH |
| `[model_prices]` | 模型前缀 -> 每百万 token 的输入/输出价，用于费用估算 |
| `snapshots_max_workspace_gb` | 默认 2。工作区超过这个大小就关闭 `/undo`（门槛的意义是别把一棵巨树每轮复制一遍）；`0` 表示关掉门槛 |
| `snapshots_keep_days` | 默认 7。超过这个天数的快照在启动时清理 |
| `approval_mode` | `strict` / `balanced`（默认）/ `loose`。**strict**：删除、覆盖、重定向、`git commit`/`push` 全部要审批，且**没有 ALWAYS**；**balanced**：破坏性命令要审批，`build > log.txt` 这种功能性重定向直接跑；**loose**：只有格式化和分区会被拒绝。旧键 `auto_approve` 已退役，仍按 `true` -> balanced、`false` -> strict 解读 |
| `approval_grants` | 用 ALWAYS 允许过的命令（精确原文）。由对话框写入，`/approval` 查看、`/approval clear` 清空，跨重启、跨新会话都不丢 |
| `desktop_notify` | 仅 studio，默认 `true`。回合结束时若窗口**不在前台**，发一条桌面通知（Windows 上是任务栏闪烁＋系统提示音）；在前台只响那一声 |
| `desktop_autostart` | 仅 studio，默认 `true`。开机自启。关掉时**移除**自启项（Windows 写 `HKCU\...\Run`，Linux 写 `~/.config/autostart/projv-studio.desktop`），不留脏项；写失败在 F2 里提示，绝不崩 |

`F2` 改的就是这个文件：对话框顶部会写出文件路径，按 `Save` 立即生效（不用重启，主题也算在内）。上面除了 `[model_prices]` 之外的每个键都有一行；`approval_grants` 是清空按钮，价格表显示为条数。两个前端读同一个文件，studio 的 `F2` 另有 `desktop_notify` / `desktop_autostart` 两个开关（自启项属于 GUI）；终端版 `F2` 用一行说明指向它们，而不是假装能改。填进去的值按载入时同一套范围钳制，所以对话框永远写不出载入会拒绝的值。

已经不起作用的键（`auto_approve`、`workspace_path`、`tool_strict`、`web_tools`）仍然会被读——`auto_approve` 会映射到新键，其余只写日志——这四个键在下一次保存时被删除，文件里不会留一个没有效果的开关。

## 限制

| 限制 | 值 |
|------|-----|
| Shell / pytool 超时 | 30 分钟，一次一个进程 |
| 后台任务超时 | 60 分钟，到点杀掉并标记 `timed out` |
| 后台输出保留 | 每个任务最后 100 KB（临时文件，退出时删除） |
| `write_file` 单片 | 8 KB |
| `read_file` 整文件 | 100 KB（更大请用行区间） |
| `grep_files` 命中 | 默认 100，最多 500 |
| 每条消息图片数 | 8 |

## 常见问题

| 现象 | 原因 |
|------|------|
| `outside the workspace` | 路径不在启动目录（即工作区）下 |
| 编排里工具报 "not allowed" | 该编排的 `tools` 列表没包含它 |
| `cannot dispatch to a driver agent` | 派活只有一层，这是设计如此 |
| `[squad] config: unknown key 'x'` | `config.json` 里写错了键名，值被忽略 |
| `format_file` 说没找到 | 装 `clang-format`，或配 `clang_format_path`。Visual Studio 自带一个：`...\VC\Tools\Llvm\x64\bin\clang-format.exe` |
| 「TLS certificate verification failed」 | proJV 会校验证书，且**没有关闭校验的开关**。若公司代理或网关重签 TLS，把该代理的根证书装进系统信任存储（Windows：受信任的根证书颁发机构；Linux：`/usr/local/share/ca-certificates` + `update-ca-certificates`）。另外检查系统时间：日期不对也是同样的报错。 |
| 执行 shell 命令前弹了窗 | 这条命令会删除或覆盖真实数据（`rm`/`del`、`mv`/`cp` 覆盖已存在的文件、`git clean`/`reset --hard`/`commit`/`push`、内联 `python -c`/`node -e` 里删文件或写文件的调用）。`approval_mode = balanced` 下重定向（`> log.txt`）和只读的一行式脚本（`py -3 -c "import sqlite3; ..."`）不弹。「执行一次」= 现在跑；「总是」= 现在跑，**并把这条原文记进 `config.toml`**，以后不再问；「否」= 整批工具调用作废并告诉模型。`strict` 档没有「总是」。 |
| `blocked by policy: ... cannot be undone` | 格式化或分区类命令（`format`、`diskpart`、`mkfs`、`fdisk`、`parted`、`dd of=/dev/...`）。不弹窗、不可放行：真要做请自己在终端里执行。 |
| 日志在哪？ | `projv_files/logs/proJV-YYYY-MM-DD.log`，一天一个文件，保留 7 天。崩溃会额外在同目录写 `crash-<时间戳>.log` 与 `.dmp`。Release 版只写 WARNING 及以上，Debug 版全量。 |

---

## 无头模式：`projv run`

一句话、不开 TUI、一行一个事件。跑的是同一个 agent，脚本拿到的就是你本该看到的。

```
projv run -p "say hi" [--jsonl] [--no-ts] [--max-turns N]
                       [--session PATH] [--approve ask|never|always]
                       [--dump-request] [--schema]
```

| 参数 | 含义 |
|---|---|
| `-p, --prompt` | 要发送的那一行（`--schema` 时不需要） |
| `--jsonl` | 输出事件流（一行一个 JSON 对象）而不是纯文本 |
| `--no-ts` | 不写时间戳，同一 prompt 两次运行逐字节相同 |
| `--max-turns` | 允许几次用户提交（默认 1） |
| `--session` | 打开已有会话库，而不是新建 |
| `--approve` | `ask`（默认；这里没有对话框，等同拒绝）、`never`、`always` |
| `--dump-request` | 把第一条请求体打到 stderr，用于比对 |
| `--schema` | 打印事件表并退出 |

退出码：`0` 正常、`1` 出错、`2` 被取消、`3` 需要审批但 `--approve never` 拒绝了。
`projv run --schema` 列出全部事件与字段；CI 解析的是 `projv run -p "..." --jsonl`。

不加 `--jsonl` 时，转录按种类打标：`[thinking]` 是模型的思考，`[answer]` 是它
真正在说的话，`[tool] 名字 参数` 是一次调用，`[ok]` / `[error]` 是它的结果，写了
文件的话后面紧跟 diff。每种标只在种类切换时打一次，不会逐字重复。工具参数只留开头
和大小，所以 `write_file` 显示的是一行、不是整个文件；正文留在会话库里。

## 窗口：`proJV_studio`

```
proJV_studio [--dump-view-model [file]] [--screenshot out.png]
             [--frames N] [--expand KEY] [--scroll-up N]
             [--demo-chat [--demo-stream N]]
```

| 参数 | 含义 |
|---|---|
| `--dump-view-model [file]` | 输出一帧的视图模型 JSON 后退出（一致性比对的依据） |
| `--screenshot out.png` | 渲染、读回帧缓冲、写成 PNG 后退出 |
| `--frames N` | 截图前先渲染多少帧（默认 4） |
| `--demo-chat` | 灌一份固定对话，不需要模型或 API key |
| `--demo-stream N` | 每 N 帧追加一条演示气泡（像真实回合那样跟随末尾） |
| `--expand KEY` | 截图前按 key 展开某一行（例如 `m10:0`） |
| `--scroll-up N` | 截图前往回滚 N 行 |

`--dump-view-model` 与 `--screenshot` 是两个验收钩子：前者说明"推导出了什么"，后者说明"读者实际看到什么"。两者都不弹窗，`--demo-chat` 让它们在没配 key 的机器上也能跑。窗口自身的行为（折叠、跟随、布局）见[studio 指南](../dev-guide/studio-gui.md)。

窗口里用鼠标划选、再按 `Ctrl+C`，复制出来的就是高亮下面那几个字，中文也一样：命中判定、色带和剪贴板读的是同一串"字体实测的逐字像素偏移"，不再有"列数 × 一个字符宽"这种会漂的猜测。两个需要注意的后果：表格是整块选中、整块复制的（格子之间用 tab 分隔）；折叠起来的工具行不在屏幕上，跨过它的选区不会包含它的正文。

---

下一篇 -> 回到[目录](README.md) | 想改它 -> [开发指南](../dev-guide/README.md)
