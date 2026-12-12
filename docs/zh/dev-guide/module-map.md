# 模块地图

> [English](../../en/dev-guide/module-map.md) | **中文**

每个模块一张路标卡片：一句话职责、入口、要一起看的文件、相关测试。文件名以代码为
准 —— 这页和代码不一致时，代码是对的。

---

## 1. 入口与 TUI 外壳

- **职责。** 独占终端，管应用状态机和事件循环。
- **入口。** `src/tui/main_tui.cpp` -> `src/tui/app_tui.cpp` 的 `setup()` 与
  `run()`。工具注册集中在 `setupTools()`，它在
  `src/core/runtime/session_runtime_tools.cpp`——`core` 里唯一允许 include `tools/`
  的文件（11 号文档 P4）。
- **数据流。** 按键 -> `TuiApp` -> agent 或编排；回调 -> 气泡 + 状态栏。
- **固定上下文注入点。** 目录树与 `AGENTS.md` 都由
  `TuiApp::injectWorkspaceContext()` 注入；启动与 `F3` 两条路径共用它
  （`/clear` 已按 02 号文档移除，新会话一律换新库）。动态的 todo/overview
  消息由 `Agent::buildChatRequest()` 插在固定 system 块之后，前缀缓存才稳定。
- **一起看。** `chat_view.*`、`view/status.*`（状态行与状态栏，11 号文档起合成一个文件）、`approval_logic.*`、
  `config_view.*`、`squad_trigger.*`、`core/turn_requests.h`。
- **斜杠补全。** `src/tui/slash_menu.{h,cpp}` 是 `/` 命令清单：一张纯表（内置命令 + 已装编排，描述读 `config.json`）加一个「前缀优先、子串其次」的过滤函数。`main_tui.cpp` 用 `InputOption::on_change` 驱动，并在现有 `CatchEvent` 里劫持 Up/Down/Enter/Escape。它只往输入框填字符串，执行路径一行不动。
- **后台任务 dock。** 右侧 dock 同时显示编排 agent 和正在跑的 `bg#N` 任务（`TaskRegistry::snapshots()`），每行是**最后**一条非空输出，不是第一条：narration 是一整段，第一行是最旧的那句话。
- **帧率，实测的。** FTXUI 只在画面失效时重画；回合在跑时 `SpinnerTicker` 每个 tick 都请求下一帧，空闲时一个都不请求。用真程序、真终端量（`--bench-frames N --bench-out FILE`，`src/tui/frame_bench.h`）：忙碌时 **56.4 fps**，周期 17.73 ms，其中**渲染 0.37 ms**。其余是 FTXUI 自己的节拍（它每 15 ms 请求下一个动画任务）加上终端写入，所以到不了它算出来的 66。
  Windows 默认定时器是 15.625 ms，那个 15 ms 的请求会被抬成两个 tick，于是循环变成 **32.1 fps**——这条也量了（`--bench-low-res`），而且用一个只链接 FTXUI、不含任何 projv 代码的探针量到 **32.2 fps**：那是工具包加操作系统，不是这个程序。所以 TUI 在自己的生命周期里把定时器提到 1 ms（`tui::HiResTimer`），这才回到 ~56 fps；`PROJV_NO_HI_RES=1` 可以退回粗定时器（笔记本省电）。spinner 字形仍是每 120 ms 换一次，所以两种帧率下"看起来在动"都是约 8 次/秒。除定时器本身外，这些对普通运行没有影响。
- **测试。** `tests/golden/*`、`test_approval_logic.cpp`、`test_squad_trigger.cpp`、
  `test_agents_md.cpp`、`test_turn_end.cpp`。

## 2. Markdown 渲染

- **职责。** 把流式文本变成带颜色、会折行的行。
- **入口。** `src/view/markdown_text.cpp`（分词/折行）、`markdown_view.cpp`
  （FTXUI 元素）、`bubble_model.cpp`（气泡）。
- **diff 气泡。** `src/tui/diff_view.cpp` 把存下来的 unified diff 重新投影成两栏
  （左旧行号 | 右新行号，改动行左右同排）；聊天栏宽度不够 `kSplitMinWidth` 时退回
  单栏块。只有解析和渲染：库里只存 unified diff，所以老会话直接用新布局回放。
- **一起看。** `theme_colors.*`（颜色全部来自主题）；`chat_view.cpp` 负责把量到的
  聊天栏宽度传进来。
- **测试。** `test_markdown_text.cpp`、`test_bubble_model.cpp`、
  `test_diff_parse.cpp`、`golden/test_markdown_render.cpp`、
  `golden/test_chat_render.cpp`。

## 3. 主题

- **职责。** 读写主题 JSON、把语义角色映射到颜色、驱动发言人配色。
- **入口。** `theme_manager.cpp`、`theme_map.cpp`、`theme_colors.cpp`、
  `speaker_colors.cpp`，编辑器在 `theme_editor_view.cpp`。
- **测试。** `test_theme_*`、`test_speaker_colors.cpp`、`golden/test_theme_editor.cpp`。

## 4. Agent 核心

- **职责。** 回合循环：构造请求、流式接收、审批并执行工具、持久化、上下文紧张时压缩。
- **入口。** `src/core/agent/agent.cpp`（`submitUserMessage`、工具阶段、回合结束）、
  `session.cpp`（上下文窗口 + 数据库）、`prompts_loader.cpp`（角色）、
  `context_assembler.{h,cpp}`（P1 环境块、P3 能力地图）、
  `project_context.cpp`（P2：目录树 + AGENTS.md 合成一条消息）。
- **消息布局。** 固定前缀 `[P0]` 角色、`[P1]` 环境、`[P2]` 项目 —— 三条落库的 system
  消息，而且永远是三条：P1/P2 空了也写占位，所以条数不会漂。`[P3]` 能力地图每轮由
  TUI 在 `McpManager::syncTools()` 之后重建，作为不透明文本交给 Agent，因此地图里列的
  就是这次请求真正带的工具。每轮动态块（用户请求、TODO、overview）插在前缀之后，
  `Session::applyCompaction()` 的摘要插在同一位置。
- **P3 为什么不落库。** MCP server 在轮边界才注册，squad 随时可能被写出来，存一份必然
  过期。同样的输入产生同样的字节（工具名、server 名、squad 名都排序），所以只要工具表
  不变，KV 前缀缓存就一直命中。
- **数据流。** `AppConfig` + `Session` -> `ChatRequest` -> 回调 ->
  `Storage`（SQLite）+ UI。
- **一起看。** `client/models.h`、`tools/registry.h`、`config.*`。
- **测试。** `test_agent_request.cpp`、`test_turn_end.cpp`、
  `test_reasoning_content.cpp`、`test_prompt_*`。

- **许愿模式。** `src/core/agent/wish.h` 就是全部状态（目标、pass 数、空转轮数、已记录决定、是否被 block）。`wish_decide` / `wish_block`（`src/core/agent/wish_tool.cpp`）始终注册，由 `Agent::getFilteredToolDefinitions()` 在没开 wish 时从请求里过滤掉——运行时注册/注销会在第二个线程写 `ToolRegistry` 的裸 map。`TuiApp::runAgentTurnLoop` 在 wish 激活且 TODO 未清空时继续循环，停止条件：TODO 清空（前提是曾经见过清单）、连续两轮空转、模型调 `wish_block`、50 个 pass、或 `/wish cancel`。

### 谁拥有什么（工厂，以及哪些东西是合法共享的）

一个 Agent 类型、一条回合循环，工厂是唯一入口（`agent_archetype::create`，
`src/core/agent/agent_factory.cpp`）。`Spec` 说明一个 agent 是什么——种类、文件边界
（`workspace/extraRoots/writeFiles`）、工具白名单、以及它展示给模型的 schema。
`create` 返回 `AgentHandle`：它拥有这个 agent，并在没有"借用"时拥有它自己的
`ToolRegistry`；agent 自己的状态工具（`update_todo`、`wish_decide`、`wish_block`）由
工厂一次性装进那张表，**构造函数不再注册任何东西**。

**每个 agent 都有自己的表与自己的边界。** 这一条消掉的是一整类 bug：一个在会话表上
构造的 helper，会把上面那三个工具从原本拥有它们的 agent 手里拿走。
`test_readonly_agent.cpp` 同时钉住两半——安全默认，以及调用方主动选择共享表时的旧危险。

**只有三样东西是刻意共享的：**

| 共享物 | 为什么必须唯一 | agent 拿到什么 |
|---|---|---|
| `mcp::Manager` | 每个 server 一条连接；第二个 manager 会把 server fork 两遍 | 句柄 |
| `TaskRegistry` | 后台任务是会话的进程，dock 列的就是它们 | 句柄 |
| `Storage` | 一个数据库文件一个写者，否则审计流会交错 | 句柄（main/daily 连工具表也是借会话的） |

其余全部属于实例：client、进程 runner、工具表、会话、todo/wish 状态。
`writeScope` 与 `diff_capture` 刻意是 thread_local——角色并发跑，彼此不共享任何东西。

**一个 workspace 有三层保护，顺序固定：**

1. **绑定**——`create(spec)` 按 spec 造这个 agent 的 `ToolPaths`，它手里的工具因此执行
   的是**这个 agent 的**根，不是会话的；
2. **隔离**——不同 workspace 的 agent 根本看不到对方的文件；pane 与派发的 helper 都是
   这种情况；
3. **串行**——当真共用同一个 workspace 时，破坏性与 build/test 类 shell 命令按 workspace
   取一把锁（`core/tool/workspace_lock`）。只读命令从不取锁，所以并行不受影响，而派发器
   完全不需要知道这件事。

一个回合也可以是只读的（`TurnParams::mayWrite = false`）：该回合内边界拒绝任何写入，
`exec_shell` 直接拒绝运行。派发还能再收窄：`request_agent{files: [...]}` 会变成这个批次的
写范围，模型因此被告知"你可以动这几个文件"，而不是被信任为"可以动整个 workspace"。

## 5. API 客户端

- **职责。** 序列化请求、SSE 流式、重试、取消，以及官方 Search / Fetch 结果的格式化。
- **入口。** `src/client/deepseek.cpp`（`buildRequestBody`、`streamBlocking`、
  `parseSSEChunk`），类型在 `models.h` / `models.cpp`。
- **坑位。** 带 `tools` 时每条 assistant 消息都必须回传 `reasoning_content`；
  强制 `tool_choice` 与思考模式互斥（proJV 此时会关掉思考）。
- **测试。** `test_deepseek_sse.cpp`、`test_reasoning_content.cpp`、`test_image_input.cpp`。

## 6. 工具

- **职责。** 一个能力一个函数，通过注册表以 JSON schema 暴露。
- **入口。** `src/core/tool/registry.cpp`；`file_tool.cpp`（读/写/列目录/grep）、
  `edit_file_tool.cpp`、`md_file_tool.cpp`、`file_search_tool.cpp`、
  `format_tool.cpp`、`shell_tool.cpp`、`web_tools.cpp`、`todo_tool.cpp`、
  `python_tool_manager.cpp`。
- **规矩。** 所有路径都过 `validateToolPath`（`file_tool.h`），它转调
  `ToolPaths::resolve`（`tool_paths.h`）。根有三类：workspace（可读可写）、
  `projv_files`（可读可写）、`projv_files/sessions` 与 `projv_files/logs`（只读）。
  命中**最深**的根说了算，所以两个只读子根能嵌在可写根里面。`forWrite` 是参数不是约定：
  只读根会拒掉 `write_file` / `edit_file` / `md_file` / `format_file`，用的是
  `Agent::run()` 匹配的 `__WORKSPACE_VIOLATION__:` 标记，并且错误文案会列出全部 root，
  这样模型重试才会换个合法路径。
- **接法。** `SessionRuntime::setupTools()`（design 08 从 TUI 搬来）用一次
  `ToolPaths::forSession(workspace, projv_files)` 建好，交给六个带路径的注册函数。
  测试里写 `ToolPaths(root)`（隐式单可写根）。
- **diff 捕获。** 四个写文件的工具在自己的写入前后各拍一次快照，交给
  `diff_capture::record`（`diff_capture.{h,cpp}`）。这个槽是 `thread_local` 而不是
  注册表成员——编排 worker 会并行共享同一个注册表。`Agent::executeTool` 在调用前
  `reset`、调用后 `take`，再挂到 tool 消息上。只用于显示：随消息行进库，永不序列化。
- **测试。** `test_file_tools.cpp`、`test_diff_capture.cpp`、`test_web_api.cpp`。

- **输出整形。** `src/tools/shell_output.{h,cpp}` 是唯一截断命令输出的地方，而且保留**尾部**：编译器和测试框架把结论放在最后。两层都用它——平台 runner 保留 4 MB（内存护栏，丢掉中段），`exec_shell` 保留最后 400 行，`full_output` 时最多 200 KB；切点总是回退到合法 UTF-8 边界。
- **后台任务。** `src/core/task_registry.{h,cpp}` 起独立子进程，输出直接写进每个任务自己的临时文件——管道没人读会在 OS 缓冲区满时把子进程卡死。每个 registry 一个监视线程（不是每个任务一个），在 `shutdown()` 里 join；Windows 额外用带 `KILL_ON_JOB_CLOSE` 的 Job Object，proJV 崩溃也会带走子进程。`exec_shell(background:true)` 起任务，`task_output` 读输出，`/end_task` 杀任务。
- **结束的任务自己上报。** 监视线程调 registry 的结束回调（`setOnFinished`），运行时把 id 记进一个槽，醒着的一方把槽取空：回合还在跑就在轮次边界取，已经空闲就自己起一轮（`SessionRuntime::wakeForFinishedTasks()`，和 `drainPendingQueue` 一样由前端每帧调用）。攒在一起的 id 是**一条**消息，所以三个任务同时结束只花一次模型调用，不是三次。被杀也算结束——否则模型会一直等着一个再也不会说话的任务。报告文本是 `bg_task::finishedReportText`，纯函数，有单元测试。

## 7. 编排引擎

- **职责。** 按 JSON 描述跑一个多 Agent 程序：固定角色、轮次、并行动作、槽位/投票、
  收敛、事件输出。
- **入口。** `src/core/agent/squad_runner.cpp`（`run`、`executeSteps`、`mergeAction`、
  `handleRequestAgent`）、`sub_agent.cpp`（每个角色一个 LLM 循环 + 工具分发）、
  `squad_config.h`（DSL 与校验）。没有任何编排编在二进制里：编排就是用户（或 agent）
  写出来的一组文件。
- **并发。** 一条回复里可以有多个 `request_agent`：按目标分组，组间并发
  （受 `max_parallel` 限制），同一目标串行，结果按调用顺序回填。派活只有一层：
  只有 `round_steps` / `on_converge` 里的角色能拿到这个工具。
- **一起看。** `tools/registry.h`、`client/deepseek.h`、`squads/*/config.json`、
  `projv_files/squads/_authoring/squad-authoring.md`（随包写作指南；没有 `config.json`，所以
  `listSquads()` 永远不会把它当成可运行编排）。
- **测试。** `test_squad_runner.cpp`、`test_squad_engine.cpp`、
  `test_squad_swarm.cpp`、`test_squad_parallel.cpp`、`test_squad_thinking.cpp`、
  `test_squad_monica.cpp`。

## 8. 存储与配置

- **职责。** `config.toml` 往返读写、SQLite 会话持久化。
- **入口。** `src/core/store/config.cpp`（TOML 读写与默认值）、`src/core/store/storage.cpp`
  （建库/开库、追加消息、checkpoint）。
- **表结构。** `messages` 有三列只用于显示：`diff TEXT`（写文件的工具产出的
  unified diff）、`duration_ms`（这次调用花了多久）、`squad_run_id`（这条角色消息
  属于哪一次编排运行，重放时会话按同样方式折叠）。三者都绝不能进 `to_json`。老库靠
  与 `reasoning_content` / `image_paths` / `synthetic` 同一段 try-`ALTER TABLE` 迁移，
  两个新列读回 `0` / 空串——表示"未知"，而不是"瞬时完成"。
- **测试。** `test_storage_diff.cpp` 覆盖 `diff` 的存取往返，以及从无 `diff` 列的
  旧库迁移；其余由编排与 agent 套件间接覆盖。

## 9. 平台抽象

- **职责。** 屏蔽 Windows 与 POSIX 的差异。
- **入口。** `src/platform/process/iprocess_runner.h` + `process_runner_win.cpp` /
  `process_runner_linux.cpp`、`system_util_*`、`isystem_util.h`。
- **规矩。** runner 串行是刻意的（见头文件注释）。TUI 和 headless 各持一个；studio
  每个 pane 各持一个（`Pane::runner`），所以一个 pane 的 ESC 只停自己的子进程。

## 10. MCP 客户端

- **职责。** 用 stdio JSON-RPC 与外部 MCP server 对话，把它的工具交给模型。
- **入口。** `src/core/mcp/mcp_manager.cpp`（`start` / `stop` / `syncTools` /
  `callTool`）、`src/core/mcp/mcp_protocol.cpp`（换行分帧、`_meta`、`resultType`）、
  `src/core/mcp/mcp_process.cpp`（三根管道、Job Object / `killpg`）、
  `src/core/mcp/mcp_config.cpp`（`projv_files/mcp.json`）、`src/tui/mcp_view.cpp`（F5）。
- **规矩。** 每个 server 一个 `worker_` 线程，由 `start` / `stop` / `shutdownAll`
  负责 join，**永不 detach**。`syncTools()` 是 `ToolRegistry` 与
  `Agent::autoToolNames_` 的唯一写入方，只在回合边界的 agent 线程上跑。
  `mcp__<server>__<tool>` 只进 `autoToolNames_`，绝不进提示词白名单——空白名单必须
  继续表示"全放行"。
- **测试。** `test_mcp.cpp` 加上 `tests/fakes/` 里的 `fake_mcp_server` 可执行夹具
  （作为真正的子进程被拉起）。`--mcp-check` / `--mcp-call` 可以不开 TUI 直接对着
  真 server 验证。

---

## 11. 无头运行时、事件流与 `run`

- **职责。** 不挂任何界面跑完一轮用户请求，并把过程描述成一串事件。GUI、CI、
  盒子都只跟这一个接口说话，没有第二套。
- **入口。** `src/core/session_runtime.{h,cpp}`。三个入口 —— `submit(text)`
  （所有斜杠命令、`@图片` 标记、编排触发的解析都在这里；返回"有回合待跑"）、
  `run()`（阻塞）或 `startAsync()`、`cancel()`。一个出口 ——
  `std::function<void(const events::Event&)> onEvent`。
- **事件契约。** `src/core/runtime/events.h` 是 header-only 且逐字节确定的：一行一个 JSON
  对象，`t` 是事件名，空字段不写，`toLine(e, withTimestamp=false)` 去掉时间戳，
  所以两次运行可以直接比对。schema 版本只写在 `turn_start` 里，`run --schema`
  打印整张表。
- **生产点。** 有五类事件来自 Agent 自己的回调，而不是运行时轮询：
  `text_delta` / `thinking_delta` 来自 `Agent::onDelta`（原始流式增量，从不落库），
  `tool_call` / `tool_result` / `diff` 来自 `executeTool` 前后调用的
  `Agent::onToolCallStart` / `onToolResultDone`。进程内的前端一个都不订阅——它们读
  `AgentStatus` 和数据库——所以这些回调在那里是空的，只值一次空指针判断。
- **所有权。** 运行时持有唯一一份 `AppConfig`、`Agent`、工具注册表、`ToolPaths`、
  MCP 进程池、存储、后台任务注册表、编排引擎、待处理队列与能力图。`TuiApp` 只是
  视图：气泡、滚动位置、主题与弹窗，其余全部转发。
- **线程。** `run()` 与 `startAsync()` 用同一个 `busy_` latch，永远不会重叠。回调在
  跑回合的线程上触发；前端只能排队重绘，不能在回调里碰控件。`TuiApp::onNotice` 把
  系统消息压进一把互斥量保护的队列，由每帧的 sync 在 TUI 线程上排空。
- **`run` 子命令。** `src/platform/cli_args.{h,cpp}` 解析，`src/tui/main_tui.cpp`
  的 `runHeadless` 在 `initTerminal()` **之前**执行，所以不会进备用屏幕，也不会把
  OSC 字节混进被重定向的 stdout。退出码：0 正常、1 出错、2 被取消、3 需要审批但
  `--approve never` 拒绝了。没有对话框时由一条监督线程替人回答每一次审批
  （默认拒绝，`--approve always` 时放行）。
- **测试。** `tests/unit/test_session_runtime.cpp`（事件契约）与
  `tests/e2e/run_e2e.ps1`（真实 `TuiApp` 跑在运行时之上，对接假 API）。

  假 API（`tests/e2e/fake_server.py`）必须同时建模客户端发的**两种**请求形状：
  流式（`stream: true`，回 SSE）与非流式（`stream: false`，回
  `choices[0].message.content`）。压实走的是非流式那条（`agent_request.cpp` 给摘要请求
  设 `stream = false`），所以只会说 SSE 的假服务器会让每次压实都返回 `Failed`；而闸门
  对这种失败的处理是正确的——把这一回合按住并说明原因。症状看起来像产品缺陷
  （"压实从来不救长跑"），实际全在测试设施里：修之前实测 220 回合有 99 次拒发，修之后
  只有 1 次。

## 12. studio 前端

- **职责。** 把同一个会话画进窗口。它拥有布局、输入，以及窗口有而终端没有的两份
  视图状态：哪些行是展开的，以及对话是否跟随末尾。
- **入口。** `src/studio/main_studio.cpp`（Win32 + WGL，IME 完整的那一半）与
  `src/studio/main_studio_sdl.cpp`（Linux，SDL2）。两者都构造 `studio::App`
  （`studio/studio_app.{h,cpp}`）并调用 `studio::drawFrame`。
- **屏幕上的东西来自 `src/view/view_model.h`。** `App::fillSource()` 用活动 pane
  填一份 `view_model::Source`，`build()` 推导出 `Screen`，`studio_ui.cpp` 只负责摆放。
  在 `studio_ui.cpp` 里新增一个标签、一个颜色引用、一个顺序或一句派生文案，正是
  `view_model` 存在的意义所要阻止的分叉：写进推导，让 TUI 选择忽略。
- **聊天区。** `view_model::ChatRow` 携带折叠字段（`key`、`collapsible`、
  `collapsed`、`summary`、`status`、`durationText`、`diffSummary`、`diffText`、
  `extraFull`、`lines`），squad run 的角色块用 `children`。折叠是**推导**出来的
  （`deriveChat`），状态是**输入**（`Source::toolsCollapsed` / `skillsCollapsed` /
  `expandedKeys`），行身份来自 `Source::bubbleKeys`——在 `studio_app.cpp` 追加气泡
  处生成，永远不是行号。新增一种可折叠的行：在 `deriveChat` 填这些字段，再在
  `drawFoldedTool`（`src/studio/studio_ui.cpp`）里画。
- **跟随末尾。** `App::followEnabled()` 是读者自己的闩锁：滚轮或拖动滚动条改它，
  开着的时候每帧调用 `ui::scrollToBottom()`。内容到达永远不碰它——那三次失败的
  设计见 studio 指南里的逐帧追踪。
- **布局。** `studio/design/layout.{h,cpp}` 是一个极小的行列求解器；`computeFrame`
  （`studio_ui.cpp`）把整窗写成嵌套节点，挪一条带子只改这一个函数。
  `studio/design/tokens.{h,cpp}` 是字号/间距/圆角阶梯——在绘制调用里写死的像素值是 bug。
- **不属于视图模型的界面部件。** `studio/design/work_clock.{h,cpp}`（回合时长与吞吐，
  时间戳由外部注入，视图模型不读时钟；一轮结束时把时长冻结进 `finalElapsedMs`，状态栏
  一直显示到下一轮开始）、`studio/design/text_select.{h,cpp}`（一次拖选覆盖了什么：顺序、
  行区间、列区间——不含 ImGui，所以可单测）与 `studio/png_writer.{h,cpp}`
  （`--screenshot`：stored-deflate 写 PNG，不引入图像库）。`studio/ui/ui.{h,cpp}`
  是控件套件：一个圆角、一种内边距。
- **截图。** `proJV_studio --screenshot out.png [--frames N] [--demo-chat]
  [--expand KEY] [--scroll-up N] [--demo-stream N]` 走真实绘制路径并写出 PNG。
  `--demo-chat` / `--demo-stream` 提供固定对话，验收图因此不需要模型或 key。
- **测试。** `tests/unit/test_studio_design.cpp`（字号阶梯、布局、适配、头部按钮表、
  `work_clock`）与 `tests/unit/test_png_writer.cpp`。它们都不包含 ImGui，所以不需要
  GPU 或窗口就能跑。

## 13. 记忆、daily 助手与桌面集成

- **`update_memory` / `[MEMORY]`。** `src/tools/agent/memory_tool.cpp` 管文件格式、上限和工具本身；`SessionRuntime::refreshMemoryBlock()` 每轮读一次，`Agent::buildChatRequest()` 把它插在能力清单之后。文件没变时这个块字节稳定——每轮都变的块会打破 KV 前缀缓存。测试：`test_memory.cpp`。
- **daily 助手。** `src/core/runtime/daily_routine.cpp` 把 `projv_files/daily/routine.json` 变成「现在该跑什么」（纯日期逻辑：班次、`{date}`/`{week}` 占位符、`absorb`、`cleanup`、`covers`、保留策略），外加 studio 每分钟 tick 一次的 `Driver`。面板本身就是一个普通的 `SessionRuntime`，只是 `setResident(true)` 且有自己的库目录。studio 在 `App::ensureDaily()` / `tickDaily()` 里接上它，左栏一打开就停在它的 Daily 卡片上。测试：`test_daily_driver.cpp`、`test_absorb_tool.cpp`。
- **删除权归模型。** 驱动器以前自己删被吸收的子报告，现在一个都不碰：提交消息里列出这一轮的子报告（绝对路径，来自 `reportsToAbsorb()`），模型写完父报告后调一次 `absorb_report`（`src/tools/agent/absorb_tool.cpp`）。这个工具只在常驻面板注册，只碰 `daily/reports/` 之下的文件，父报告不存在或为空就拒绝——能力本身就是权限，所以不需要一个没人能点的审批框。`routine.json` 里的 `cleanup: "keep"` 关掉删除，并在消息里说明。种子 `prompt.md` 仍是出厂原文时会就地升级（`upgradeSeededPrompt("daily.md", ...)`）；你自己改过的角色不动，面板会在对话里报告缺工具。
- **隐根。** `ToolPaths::forSession(..., resident)` 给每个会话一个 `projv_files/daily` 根：读写都拒、且从 `describe()` 里剔除，路径永远不会被模型看到；只有常驻面板拿到可写的那一份。测试：`test_tool_paths.cpp`。
- **桌面集成。** `src/platform/desktop/idesktop.h`（通知、自启）；`desktop_win.cpp` 与 `desktop_linux.cpp` 都实现这两项。这一版没有托盘图标：关窗在所有桌面上都退出（Win32 走 `WM_CLOSE` 投递 `WM_QUIT`，SDL 版收到 `SDL_WINDOWEVENT_CLOSE` 结束循环），所以窗口不会把自己藏成一个帧循环不再回答的状态。studio 在 `main_studio*.cpp` 里创建通知器，并把 `App::takeNotify()` 只在窗口不在前台时变成一条通知。

## 14. SDK 装配（`src/sdk/`、`include/projv/`）

- **职责。** 让另一个程序用上这个引擎，同时也给 proJV 自己的宿主同一扇门。三层，一个引擎：
  `Engine`（core/runtime）跑回合；`Harness` 是它唯一的公开门，拥有那条回合队列；
  `SessionRuntime`（壳，也在 core/runtime）是应用建在上面的东西——角色提示、
  config.toml、F3/F4、常驻 daily 面板——并持有一个 Harness。TUI、studio、`run` 是这层壳
  的三个宿主，所以壳本身就是那个可照着写的最佳实践。
- **入口。** `include/projv/sdk.h` 是唯一的公开头，且不 include `src/` 里任何东西：宿主
  只对这一个文件编译。`src/sdk/harness_session.cpp` 负责装 runtime（目录、持久化、工具
  挡位、无 key 响应缝），`harness_api.cpp` 是三个入口（`ask`/`submitAsync`/`appendImage`）
  加 `activate()`，`squad_sdk.cpp` 与 `daily_scheduler.cpp` 是两个控制器。
- **队列。** 每个 harness 一条工作线程，一次一个回合。引擎本来就拒绝两个并发的回合
  （`run()` 被一个原子量挡住），所以等待只在这里发生一次，而不是每个宿主各写一遍。
  `ask()` = 一个队列项 + 等它自己的结果；`submitAsync()` = 同一个项但不等。
- **它不能做什么。** 不带主题（那是前端概念）、没有插件注册表（扩展即文件）、回合链不可配
  （`core/runtime/turn_driver.h` 是私有的）、也没有第二个命令解析器：`activate()` 拼一行，
  `submit()` 解析它——`session_runtime_ask.cpp` 是绕过两者的那道门。
- **边界。** `check_deps.py` 认识一个 `sdk` 模块：可以 include `core`、`client`、
  `platform`、`common`，**不**能 include `tools/` 或 `view/`（工具由 `SessionRuntime`
  内部的组装点注册，SDK 不许绕过去）。
- **验收。** `tests/sdk/`——六个 goal 文件，`ctest -L sdk`，不需要 API key；给人抄的范例在 `examples/`。见
  [sdk](sdk.md)。

---

返回 -> [开发指南](README.md) | 改动配方 -> [recipes](recipes.md)

## 仍然既是甲又是乙的文件

11 号文档把 `agent.cpp` 拆成四个 TU、`session_runtime.cpp` 拆成四个（其中
`session_runtime_tools.cpp` 是工具组装点）、`view_model.cpp` 拆成两个（派生与
序列化）。有三个文件是**有意**保持完整的，因为机械拆分还缺一个前置步骤：

- `src/client/deepseek.cpp`：SSE 那一半和请求体那一半共用 `ctx` 结构体和三张
  marker 表。这四样得先搬进 `deepseek_internal.h`，拆分才站得住。
- `src/core/agent/squad_runner.cpp`：八个文件内 helper（`strArr`、`toLower`、
  `checkEnum`、`editDistance`、`warnUnknownKeys`、`appendSquadMetric`、
  `isTrivialDeliverableImpl`、`firstLineImpl`）被"加载"和"执行"两半同时使用。
- `src/studio/studio_app.cpp`：107 个定义，几乎每个都碰 ImGui 状态，拆分需要一个
  能开窗测试的环境，光有编译器不够。

`scripts/dev/split_tu.py` 就是拆成的那三个用的工具：按定义逐块搬移、字节不变，
原文件用删除法重建，并且拒绝猜测哪些顶层语句是常量。

