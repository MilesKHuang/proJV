# 首次运行：解压 → key → 开始用

承诺是四步，两个前端都成立。

1. 解压。可执行文件和 `projv_files/` 放在同一个文件夹 —— 这一对**就是**安装；除了一个日志文件，
   什么都不写到外面。
2. 启动：终端里 `proJV_tui`，或双击 `proJV_studio`。
3. 把 DeepSeek 的 API key 贴进迎接你的那个对话框。两个前端在没有 key 时都会问
   （`proJV_studio` 是 "Welcome to proJV"，`proJV_tui` 是欢迎浮层），存进 `projv_files/config.toml`。
4. 问点什么。

这就是完整安装：key 对话框是唯一的设置步骤，默认角色、五个 squad、九个主题、python 工具都已在包里。

## 包里有什么，什么在首次运行时出现

| 包里 | 首次运行时生成 |
|---|---|
| `proJV_tui`、`proJV_studio` | `projv_files/config.toml`（你保存 key 的那一刻） |
| `projv_files/squads/` —— 五个 squad + 编写指南 | `projv_files/prompts/assistant.md` + `compactor.md`（只在缺失时生成，不覆盖） |
| `projv_files/theme/` —— 九个主题 | `projv_files/mcp.json` —— `{"servers": []}`，手工加服务器 |
| `projv_files/pytool/` —— 画图工具 | `projv_files/memory.md` —— 模型自己维护的跨会话记忆 |
| `README.md`、`README_zh.md`、`LICENSE` | `projv_files/sessions/*.db`、`projv_files/logs/` |

**故意不放进包**：key、会话、日志、`prompts/`（用户手改过的提示词不能被升级覆盖）。

## 确认它能用

输入「你好」。应该看到文字流式出现；问一个用工具的问题（「列出这里的文件」）还会看到工具行。
如果第一个请求就失败，几乎总是这三件事之一：

| 现象 | 原因 |
|---|---|
| "Authentication fails" / 401 | key 粘贴时带了尾空格，或根本不是 DeepSeek 的 |
| 窗口里什么都没有、也没有对话框 | `projv_files/` 没和可执行文件放一起 |
| Windows 把它隔离了 | 没签名：「更多信息」→「仍要运行」，或加排除项 |

## 头五件值得知道的事

- **`/` 是命令菜单。** 打一个斜杠然后读；完整清单见 [reference](06_reference.md)。
- **TUI 里 F2 打开设置表单**（模型、key、审批模式、工具链路径）；窗口里是同一个表单，在齿轮后面。
- **`/wish <目标>`** 是「自己拿主意、一直干到清单为空」的模式 —— 「给我答案」和「把这事做完」的区别。
- **`/<squad> <主题>`** 把活交给一个多角色流程（自己加见 [customize](03_customize.md)）。
- **它所有能被改变的行为都是 `projv_files/` 下的文件** —— 下一页就是那份文件清单。
