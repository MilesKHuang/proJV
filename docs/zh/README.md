# proJV 文档

人真正会来这里做的五件事，一事一页，没有前置阅读。

| 你想 | 看 |
|---|---|
| **编译它** —— clone → 构建 → 打包；Windows/Linux、应用或 SDK | [build](01_build.md) |
| **马上用它** —— 解压、贴 key、开始干活 | [first-run](02_first_run.md) |
| **改它的行为** —— 提示词、skill、squad、主题、MCP、每日例行 | [customize](03_customize.md) |
| **改 TUI 或窗口** —— 改哪里、怎么立刻看到 | [front-end](04_front_end.md) |
| **改引擎** —— 回合、会话、工具、SDK 界面 | [engine](05_engine.md) |
| 查某个斜杠命令、快捷键、配置项 | [reference](06_reference.md) |
| 一次改动必须守的规矩 | [decisions](07_decisions.md) |
| 哪条测试覆盖哪一块 | [测试地图](08_test_map.md)（生成） |

两条这一套要守住的规矩（上一套没守住）：

- **一页一个读者。** 首次运行不是编译，编译也不是重构。
- **事实写在能被核对的地方。** 这里的路径、命令、默认值取自写下它的那个提交；东西挪了，这页跟着挪。

英文树与本树一一对应。

## 一句话说清 proJV 是什么

一个 C++20 写的 DeepSeek 原生 agent。引擎只有一份（`projv_harness/`），三个前端：终端
（`proJV_tui`）、窗口（`proJV_studio`）、以及给脚本用的 headless `run`。同一份引擎也是库
（`projv::sdk`），别的程序可以嵌进去，`example/` 里有十一个可跑的范例。所有可扩展的东西都是
`projv_files/` 下的文件，程序不从磁盘加载任何代码。
