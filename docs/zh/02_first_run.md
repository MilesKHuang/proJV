# 02 · 首次运行：解压 → 贴 key → 开始用

说好是四步，两个前端都算数。

1. 解压。可执行文件和 `projv_files/` 放同一个文件夹 —— 这一对**就是**安装；除了一个日志文件，别的
   什么都不往外面写。
2. 启动：终端里敲 `proJV_tui`，或者双击 `proJV_studio`。
3. 把 DeepSeek 的 API key 贴进迎接你的那个对话框。两个前端在没有 key 的时候都会问
   （`proJV_studio` 弹 "Welcome to proJV"，`proJV_tui` 是一个欢迎浮层），贴完存进
   `projv_files/config.toml`。
4. 问点什么。

这样一个完整安装就好了：key 对话框是唯一的设置步骤，默认角色、五个 squad、九个主题、python 工具都已
在包里。

## 包里有什么，什么要等第一次运行

| 包里就有 | 第一次运行时才出现 |
|---|---|
| `proJV_tui`、`proJV_studio` | `projv_files/config.toml`（你保存 key 的那一刻） |
| `projv_files/squads/` —— 五个 squad 加一份编写指南 | `projv_files/prompts/assistant.md` + `compactor.md`（只在缺的时候生成，不覆盖） |
| `projv_files/theme/` —— 九个主题 | `projv_files/mcp.json` —— 内容是 `{"servers": []}`，想加服务器自己写 |
| `projv_files/pytool/` —— 画图那个工具 | `projv_files/memory.md` —— 模型自己维护的跨会话记忆 |
| `README.md`、`README_zh.md`、`LICENSE` | `projv_files/sessions/*.db`、`projv_files/logs/` |

**故意不放进包的**：key、会话、日志，以及 `prompts/` —— 你手改过的提示词不该被一次升级盖掉。

## 确认它真的能用

打一句「你好」。应该能看到文字一点点冒出来；问个要用工具的问题（「列出这里的文件」），还会多出一行
工具调用。要是第一个请求就失败，基本就是这三件事之一：

| 什么现象 | 大概率原因 |
|---|---|
| "Authentication fails" / 401 | key 粘贴时带了尾空格，或者根本不是 DeepSeek 的 |
| 窗口里空空如也、连对话框都没有 | `projv_files/` 没跟可执行文件放一起 |
| Windows 把它隔离了 | 二进制没签名：「更多信息」→「仍要运行」，或者加个排除项 |

## 头五件值得知道的事

- **`/` 是命令菜单。** 打一个斜杠然后读；完整清单在 [06 参考](06_reference.md)。
- **TUI 里 F2 打开设置表单**（模型、key、审批模式、工具链路径）；窗口里是同一个表单，在齿轮后面。
- **`/wish <目标>`** 是「自己拿主意、一直干到清单为空」那个模式 —— 「给我个答案」和「把这事做完」的区别。一个 pass 只有工作工具成功了才算进展（改清单、改记忆文件不算干活）；清单清空之后连续两个没有真实进展的 pass 会收尾（清单没空时不会被 idle 停），50 轮上限和 `/wish cancel` 同样收尾。
- **`/<squad> <主题>`** 把活交给一个多角色流程（想自己加，看 [03 定制](03_customize.md)）。
- **它所有能被改变的行为都是 `projv_files/` 下的文件** —— 下一页就是那份文件清单。
