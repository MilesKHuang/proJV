# 把 proJV 当库：SDK（`projv::sdk`）

> 读完这一页，你可以把 proJV 的引擎放进另一个程序：一句话拿到答案、跑的时候看到
> 过程、塞进自己的工具、指定自己的目录、让它按日程跑。全部只要
> `#include <projv/sdk.h>`，别的都不用。

## 这是什么

引擎只有一份。proJV 的终端界面、proJV 的窗口、以及任何链接 `projv::sdk` 的宿主，
跑的都是它；三者区别只在"装配了什么"，不在"谁在跑一个回合"。公开头文件是
`include/projv/sdk.h`，它不 include `src/` 里的任何东西——宿主只对这一个文件编译。

`SessionRuntime` 是引擎的装配（工厂、回合、事件、取消、持久化、工具、资源）。
`projv::Harness` 是同一套东西的 SDK 装配：把 `HarnessConfig` 翻成引擎吃的
`AppConfig`，每个实例自己一条回合队列，并把引擎的事件映射出来。

## 最短能跑的样子

就这么点东西。四行，而且这四行就是 `examples/ask.cpp` 的原文（编译它，不带 key 直接跑）：

```cpp
#include <projv/sdk.h>
int main(int argc, char** argv) {
    projv::Harness h({.apiKey = argv[1], .workspace = "."});
    std::printf("%s\n", h.ask("Hello proJV").c_str());
}
```

这一页剩下的全是可选的：事件、审批回调、你自己的工具、你自己的目录。不需要的人
一个字都不用提。

下面这个是同一件事加上进程内假回复——没有 API key 时（CI、示例、测试）靠它跑：

```cpp
projv::HarnessConfig cfg;
cfg.workspace = ".";
cfg.testResponder = [](const std::vector<projv::TestMessage>&) {
    return projv::TestReply("hi from proJV");
};
projv::Harness h(cfg);
const std::string answer = h.ask("Hello proJV");
```

`ask()` 就是一次对话回合，**不**经过斜杠命令层：所以
`h.ask("/usr/bin 没了，为什么？")` 是一个问题。命令语言走 `activate()`（见下），
它拿引擎自己列出来的对象拼出一条规范串，交给唯一的解析点。

## 三个入口

| 调用 | 干什么 | 什么时候返回 |
|---|---|---|
| `ask(text)` | 一个回合，阻塞，不解析 | 回合结束，返回助手的文字 |
| `submitAsync(text)` | 把一行排进队列 | 立刻；`pendingCount()` 看还剩几条 |
| `appendImage(path, prompt)` | 给下一次回合带上图片 | 那次回合结束 |

三个都走每个 harness 自己的队列，一次一个回合——引擎本来就是一个会话一个回合。
`waitIdle()` 等队列清空；`cancel()` 就是 Esc。

```cpp
h.submitAsync("写 a.txt");            // 现在开跑
h.submitAsync("检查它被删了没有");     // 排在后面
h.submitAsync("现在删掉 a.txt");      // 再排在后面
h.waitIdle();
```

## 命令：`activate()`

```cpp
for (const projv::SquadInfo& s : h.listSquads())
    h.activate(projv::Func::Squad, s, "调研竞品");        // "/<name> 调研竞品"
for (const projv::SkillInfo& s : h.listSkills())
    h.activate(projv::Func::Skill, s, "改写这段");        // "/skill <name> 改写这段"
h.activate(projv::Func::Wish, "重构整个模块");            // "/wish ..."
h.activate(projv::Func::Compress);                        // "/compress"
```

身份（`s.name`）取自引擎扫描到的真值，所以不可能打错；payload 会转义，永远不会
变成第二条命令。`submit()` 仍是唯一的解析点：`activate()` 是装配器，不是第二套语法。

## 事件与审批

```cpp
h.onEvent = [](const projv::Event& e) {
    if (e.kind == projv::EventKind::TextDelta) fputs(e.text.c_str(), stdout);
    if (e.kind == projv::EventKind::ToolCall)  printf("\n[tool] %s\n", e.name.c_str());
};
h.onApproval = [](const projv::ApprovalRequest& r) {
    return ask_the_user(r.command);   // 在回合线程里同步调用，回合会等
};
```

两个刻度，故意分开：

| 刻度 | 回答什么 | 在哪 |
|---|---|---|
| `HarnessConfig::approvalMode` | 判多严（`Strict`/`Balanced`/`Loose`） | 配置 |
| `onApproval` | 策略要问时，谁来答 | 回调 |

不设 `onApproval` 就用策略自己的答案（是）。回调在本回合的线程上触发——`ask()`
是你的线程，`submitAsync()` 是 harness 的工作线程。别在回调里直接碰 UI，投递出去再返回。

## 目录、持久化、工具

每个路径都是可选的，**空字段 = 这个子系统是关的**，而不是"回落到 exe 旁边那个
目录"——那个回落正是库偷偷写进加载它的程序的来路。

```cpp
projv::HarnessConfig cfg;
cfg.workspace = "D:/proj/a";                       // 实例身份，固定
cfg.dirs      = projv::projvFilesExample("D:/proj/a/projv_files"); // 应用那套布局
cfg.persistToDisk = true;                          // false = 完全不落盘
cfg.snapshots     = false;                         // /undo，默认关
cfg.builtin       = projv::BuiltinTools::ReadOnly;  // All | ReadOnly | None
cfg.customTools.push_back({
    "get_local_time", "返回当前本地时间", {},
    [](const std::string&) { return now_string(); }});
```

- `BuiltinTools` 决定 proJV 自己的工具：`All`、`ReadOnly`（读 + 网 + 只读并发）、
  `None`（一个都没有）。`customTools` 不受这个刻度影响——它们是宿主的工具。
- `persistToDisk = false` 给 agent 一个空 sink，也不建 sessions 目录；
  `loadSession()` 需要 `true`。
- `cfg.loadFromFile("config.toml")` 先读文件，代码里之后赋的字段赢。
- `Logging{Logging::Kind::None}`（默认）什么都不写；`File` 加一个日志文件，进程级、幂等。
- 两个不同 workspace 的 harness 什么都不共享：自己的工具表、自己的进程 runner、
  自己的数据库。`workspace` 在实例生命周期内固定——要换就换实例。

### squad 的 worker 工具从哪来

| 路径 | 配置 | worker 的工具表 |
|---|---|---|
| A（默认） | `shareCustomToolsWithChildren = false` | 按 worker 边界现场重建，**不继承** `customTools` |
| B | `shareCustomToolsWithChildren = true` | 转发 harness 那张表，所以继承 |

A 是应用要的（一条泳道的工具就属于那条泳道）；B 是想只提供一套工具表的宿主。
两条都由 `tests/unit/test_sdk_tool_paths.cpp` 钉住。

## 不接 Harness 也能编排多个 agent

```cpp
projv::ToolTable tools;
tools.registerTool({"report_numbers", "report a range", {}, fn});
projv::SquadRunner sr(cfg, &tools, "共享上下文");
sr.onEvent = [](const projv::SquadRoleEvent& e) { /* role | kind | text */ };
sr.run("counting", "count 1..10");
```

没有会话、没有数据库、没有宿主自己的回合循环：`ToolTable` + `SquadRunner` 就是
把编排器当库用（这就是 `tests/sdk/e6_squad.cpp`，它断言三个 worker 的区间正好铺满
1..10、主管的求和是 55）。

## 日程：`DailyScheduler`

daily 是**控制器**，不是配置字段、也不是第二种 runtime。它拥有 daily 根目录
（`routine.json`、`state.json`、`reports/`、每日数据库），决定哪个任务到点，然后把
那一行交给一个根本不知道 daily 存在的 harness。

```cpp
projv::DailyRoutine routine =
    projv::parseRoutine(projv::readFileText("routine.json"));
projv::DailyScheduler daily(h, routine, "D:/proj/daily");
daily.onDue = [](const projv::DueTask& t) { h.submitAsync(t.submission); }; // 可选
daily.start();   // 每 5 秒问一次；pollOnce(ms) 是确定性的形式
```

`Routine.dbDays` 有两个意思：`> 0` 每天一个库、保留最近 N 个；`== 0` 只保留一个
（`db/daily.db`），永不切日。不设 `onDue` 时，调度器直接提交它自己拼好的那一行。

daily 是**外层**驱动（什么时候起一个回合），引擎的 turn chain 是**内层**（这个回合
要不要继续）。`onDue` 里 `activate(Func::Wish, ...)` 正是两者的组合。

## 与设计的差异，以及原因

设计文档（`docs/archive/01_SDK_FRAMEWORK.md`）是规格。落地时有六处按别的方式定了，
每一处都是评审可以质疑的选择，所以理由跟着代码一起走。

| 设计 | 这里 | 为什么 |
|---|---|---|
| `HarnessDirectories` 有 `logs_dir`、`snapshots_dir` | 去掉；加了 `root`；`snapshots` 变成配置布尔 | 日志是 `Logging{File(path)}`；/undo 的库以 workspace 为键，再给一个目录字段就是第二个真值来源。`root` 是工具边界和 `[ENVIRONMENT]` 都要按名字引用的可写安装根 |
| `testResponder` 是 `[]{ return "text"; }` | 接收对话，返回文字**和**工具调用 | E2 存在的意义就是打通一个工具和它的审批；只回文字的缝永远走不到那条路 |
| 回合链是 `SessionRuntime&` 上的虚函数子类 | 私有成员函数 + 一张定序表 | 每个 driver 都读私有会话状态，而设计本身也拒绝把这条链暴露给用户 |
| `DailyTask` 一个类型 | `DailyTaskDef`（文件格式）与 `DueTask`（`onDue` 收到的） | 一个是配置，一个是事件；合成一个会让钩子问“哪个字段才是真的” |
| E5 示例用 `activate(Wish, t.prompt)` 提交 | `DueTask::submission` 带着调度器拼好的那一行 | 拼好的行里有输出路径和格式，原始 prompt 两样都丢，报告就落到没有地方 |
| `model = "deepseek-pro"` | 空 = 引擎默认 | 那个 id 不存在；没人能解析的默认值比没有默认值更糟 |

有两条只以更窄的形式成立，都是有意为之：TUI 保留 `approveTool()`（它的弹窗提供“总是允许”，
是/否回调表达不了——回调是那道缝，而 `awaitApproval` 一条路服务两边），
以及 `SessionRuntime` 没有被拆成“核 + 应用”：引擎本来就只有一份，设计自己的判据——
*HarnessCore 是唯一引擎*——字面成立，四个前端与 SDK 都是它的装配。

## SDK 不做什么

- **不带主题。** 主题是前端的渲染概念，引擎不用颜色。
- **没有插件。** 一切可注册的东西都是文件（skills、squads、prompts、pytool、
  `mcp.json`）。`customTools` 是宿主自己进程里的能力，沙箱归宿主。
- **回合链不可配。** 一个回合在工具轮、图片、squad、排队消息之后要不要继续，是引擎
  状态，不是用户意见。它是内部的定序链（`core/runtime/turn_driver.h`），没有公开开关。
- **没有 ABI 承诺。** v1 是源码集成：`add_subdirectory(projv)` 然后链接 `projv::sdk`。

## 范例与验收

两个目录，两种读者——分开写，范例才可能这么短。

**`examples/` 是给人看的。** 一个能力一个文件，五到二十行，没有断言：`ask`、`stream`、
`tool`、`approve`、`squad`、`daily`。每个跑起来只打印发生了什么。不带 key 时
`demoConfig()` 用内置的假回复，所以每个范例在哪都能跑；给它一个 key，同一个文件就走真实 API。

```bash
cmake --build build --config Release --target projv_demos
build/examples/Release/ask              # 内置假回复
build/examples/Release/ask sk-...       # 同一个程序，走真实 HTTP
```

**`tests/sdk/` 是给 CI 的。** 六个 goal 文件——`e1_hello`、`e2_stream`、`e3_tools`、
`e3_squad_chain`、`e5_daily`、`e6_squad`——每个都带断言，每条检查打印一行 PASS/FAIL，
失败退出非零，而且都不需要 API key。

```bash
ctest --test-dir build -C Release -L sdk --output-on-failure
build/tests/Release/e1_hello            # 单独跑一个
build/tests/Release/e1_hello sk-...     # 同一个 goal，走真实 HTTP
```

## 这些数字是怎么来的（2026-12-11，本机实测）

全部实测，不是估算。需要模型的几项用 `projv_files/config.toml` 里已有的 key（只作 argv
传入，从未回显）。

| 检查 | 结果 |
|---|---|
| `cmake --build build --config Release --parallel` | exit 0 |
| `ctest` | **20/20**——5 个模块可执行、studio 的 copy probe、14 个 SDK goal |
| 引擎 doctest | 740 用例全绿 |
| `check_deps` / `check_includes` / `check_tests` | 0 违规 / 0 未解析 / 0 新增未测 |
| `gen_test_map.py --check` | 最新（5 个目标 101 个文件，外加 SDK goal） |
| 基线 | `event_stream.jsonl`、`view_model.json`、`request_shape.jsonl` 逐字节不变；`counts.txt` 只因 ctest 从 12 变 20 而变 |
| e2e（`tests/e2e/run_e2e.ps1`） | ALL CHECKS PASSED，0 failure，224 个请求体 |
| 真 key：`e1_hello` | 5/5 PASS，含"以 `/` 开头的问题是问题、不是命令" |
| 真 key：`ask` demo | 返回针对本工作区的真实回答，不是假回复 |
| 真 key：`tool` demo | 模型真的调了宿主的 `local_time` 并报出 `2026-12-11 23:16:15` |
| headless（`projv run -p ... --jsonl`） | 一个回合输出 `turn_start` / `text_delta` / `usage` |
| 已部署 | `D:\ws\projv_tui.exe`、`projv_studio_new.exe`，两者都带这次构建 |

新 goal 抓出两个真 bug，都已修：`BuiltinTools::None` 仍然注册了文件类工具（那个挡位只是
对"已经组装好的表"做过滤）；`sessions()` 会把别人的库列给一个不落盘的 harness。

## 参见

- `include/projv/sdk.h` —— 公开面，每个字段都写了为什么。
- `src/sdk/` —— 装配、队列、映射、两个控制器。
- `docs/zh/dev-guide/decisions.md` —— 改动必须守住的规则。
- `tests/unit/test_sdk*.cpp` —— 这些缝被钉在哪里。

