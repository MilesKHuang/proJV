# 测试地图

**这是一份快照，不是生成页。** 它描述 `b10f179` 时的树；之后新增的测试不会出现在这里。
当前清单看 `tests/CMakeLists.txt`，当前目标看 `ctest -N`。

哪个可执行覆盖哪一块，以及跑它的命令。由 `scripts/dev/gen_test_map.py` 从
`tests/CMakeLists.txt` 生成——不要手改。

每个可执行都链接 `proJV_lib`，所以归在某个模块下的测试到处都能跑；标签说的是
"改这里预期会弄坏哪一块"。

| 跑法 | 命令 |
|---|---|
| 单个模块 | `ctest --test-dir build -C Release -L engine` |
| 全部 | `ctest --test-dir build -C Release` |
| 单个用例 | `build/tests/Release/proJV_tests_engine.exe -tc="<name>"` |

「用例」是这个文件里 `TEST_CASE` 的数量；「钉住什么」引用的是测试文件自己的首行注释
（源码里是英文），没有注释时取第一个用例标题——所以这一列是代码的原话，不是译文。


## `proJV_tests_engine` (engine)

覆盖：agent、skill、上下文、会话、运行时、MCP、每日例行。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_agent_request.cpp` | 4 | 请求体构造：三个系统块的位置与数量、工具白名单、标题只在首轮请求（还有 3 个用例） |
| `unit/test_compactor.cpp` | 2 | 压缩器无状态：Done/Skipped/Failed 三态，只有 Done 才丢弃原文（还有 1 个用例） |
| `unit/test_persist_sink.cpp` | 2 | 持久化只走 Sink 一道门：NullSink 丢弃写入，StorageSink 落库（还有 1 个用例） |
| `unit/test_role_report.cpp` | 3 | 角色回合的报告契约：有 submit 就调用，没有就要求散文，不沉默（还有 2 个用例） |
| `unit/test_squad_boundary.cpp` | 1 | squad worker 继承会话的文件边界，越界写入被拒 |
| `unit/test_agent_role.cpp` | 10 | 角色回合：脚本化的 submit 调用作为报告返回，迭代上限生效（还有 9 个用例） |
| `unit/test_agent_status.cpp` | 4 | 状态快照无锁：写者发布不可变副本，读者拿到的永远是完整结构（还有 3 个用例） |
| `unit/test_agent_archetypes.cpp` | 12 | 声明式 agent 表：main/daily/supervisor/worker 四种 kind 的权限矩阵（还有 11 个用例） |
| `unit/test_readonly_tools.cpp` | 2 | 只读工具集合恰好是那六个不写任何东西的工具（还有 1 个用例） |
| `unit/test_readonly_agent.cpp` | 2 | 只读助手：深度 1、不能写、不能派发，报告前缀正确（还有 1 个用例） |
| `unit/test_agents_md.cpp` | 8 | [PROJECT] 块：读取工作区 AGENTS.md，缺失时为空且不报错（还有 7 个用例） |
| `unit/test_readonly_turn.cpp` | 1 | 只读回合：写工具即使被持有也在边界处被拒 |
| `unit/test_approval_policy.cpp` | 7 | 审批三档：Strict 每次都问、Balanced 只问破坏性、Loose 只拦红线（还有 6 个用例） |
| `unit/test_absorb_tool.cpp` | 7 | absorb_report：只删 daily 根下的报告，路径越界被拒（还有 6 个用例） |
| `unit/test_capabilities.cpp` | 9 | 能力清单描述的工具集与请求实际携带的一致（还有 8 个用例） |
| `unit/test_config.cpp` | 11 | config.toml 解析与回写：可编辑字段一个都不能丢（还有 10 个用例） |
| `unit/test_ctrlc_guard.cpp` | 2 | Ctrl-C 守卫：前台有子进程时先结束它，不留孤儿（还有 1 个用例） |
| `unit/test_daily_driver.cpp` | 18 | 每日驱动：isDue 判定、{date}/{week} 展开、报告吸收（还有 17 个用例） |
| `unit/test_daily_scheduler.cpp` | 5 | DailyScheduler：dbDays>0 每天换库、==0 单库不换，onDue 只触发一次（还有 4 个用例） |
| `unit/test_delete_guard.cpp` | 18 | 危险命令判定：删除/覆盖/重定向/设备写入分别落在 Ask 还是 Deny（还有 17 个用例） |
| `unit/test_diff_capture.cpp` | 11 | diff 捕获：写文件后生成统一 diff，且不进模型可见的正文（还有 10 个用例） |
| `unit/test_help_text.cpp` | 5 | 帮助文本与斜杠菜单同源，命令名不重复不遗漏（还有 4 个用例） |
| `unit/test_image_input.cpp` | 19 | 图片附件：@ 路径解析、数量与体积上限、mime 推断（还有 18 个用例） |
| `unit/test_install_shim.cpp` | 9 | 安装后的 `projv` 命令 shim：幂等，失败不影响安装（还有 8 个用例） |
| `unit/test_log_files.cpp` | 5 | 日志按日期命名，只清理匹配该模式的文件（还有 4 个用例） |
| `unit/test_mcp.cpp` | 27 | MCP：JSON-RPC 握手、工具前缀注册、超时、配置读写（还有 26 个用例） |
| `unit/test_memory.cpp` | 9 | memory.md：三节上限裁剪、去重、字节稳定的块输出（还有 8 个用例） |
| `unit/test_osc7501.cpp` | 20 | OSC 7501 状态上报的转义与关闭开关（还有 19 个用例） |
| `unit/test_prompt_seed.cpp` | 5 | 首次运行生成的角色种子，已存在则不覆盖（还有 4 个用例） |
| `unit/test_prompt_style.cpp` | 6 | 角色提示词里的 `tools available:` 行是唯一白名单来源（还有 5 个用例） |
| `unit/test_prompt_upgrade.cpp` | 17 | 锚定式升级：只改未手改过的种子提示词（还有 16 个用例） |
| `unit/test_reasoning_content.cpp` | 6 | thinking 内容：累积、不落库、不进下一轮请求（还有 5 个用例） |
| `unit/test_session_init.cpp` | 6 | 会话初始化：目录、懒建库、固定的三条前缀消息（还有 5 个用例） |
| `unit/test_session_meta.cpp` | 5 | 会话元数据：标题、用量、更新时间的读写与排序（还有 4 个用例） |
| `unit/test_engine.cpp` | 13 | 引擎的门（Harness）：配置装配、队列、一次一个回合（还有 12 个用例） |
| `unit/test_session_title.cpp` | 5 | 标题只在首轮请求里索取，之后不再问（还有 4 个用例） |
| `unit/test_session_state.cpp` | 7 | 状态行：压实游标、TODO、wish 的读写与重启后恢复（还有 6 个用例） |
| `unit/test_sdk.cpp` | 6 | SDK 契约：ask 不解析命令、activate 拼规范串、None 挡位、日志全关（还有 5 个用例） |
| `unit/test_sdk_glue.cpp` | 5 | SDK 映射：事件类型、工具 schema、错误文本的单向转换（还有 4 个用例） |
| `unit/test_sdk_tool_paths.cpp` | 1 | worker 工具来源 A（重建，不继承）与 B（共享表） |
| `unit/test_chat_anchor.cpp` | 3 | 滚动算术：上方插入一页，视口顶部那行屏幕位置不变（还有 2 个用例） |
| `unit/test_shell.cpp` | 1 | 壳（SessionRuntime）：从 Options 装配、转发值、落盘目录由壳决定 |
| `unit/test_shared_context.cpp` | 4 | 给 squad 的会话摘要是有界摘要，不是整份对话（还有 3 个用例） |
| `unit/test_skill_index.cpp` | 5 | SKILL.md 解析：frontmatter 必需字段，缺描述的不算 skill（还有 4 个用例） |
| `unit/test_squad_budget.cpp` | 6 | squad 预算：max_tool_iters、submit_reserve 与轮次上限（还有 5 个用例） |
| `unit/test_squad_deliverable.cpp` | 4 | 收敛步骤必须给交付物，只说 DONE 会重试一次（还有 3 个用例） |
| `unit/test_squad_engine.cpp` | 4 | squad 引擎：tool_mode=auto、能力工具可达、stop_when 提前结束（还有 3 个用例） |
| `unit/test_squad_monica.cpp` | 6 | monica：多角色派发、并行峰值、单人超时不影响整体（还有 5 个用例） |
| `unit/test_squad_parallel.cpp` | 7 | 并行边界：request_agent 并发受 max_parallel 限制（还有 6 个用例） |
| `unit/test_squad_rounds.cpp` | 2 | 回合语义：when 条件、投票汇总、轮次停止规则（还有 1 个用例） |
| `unit/test_squad_runner.cpp` | 6 | squad 基本跑通：角色加载、事件顺序、文档落盘（还有 5 个用例） |
| `unit/test_squad_sop.cpp` | 6 | squad 配置解析：未知键只警告，不拖垮整份配置（还有 5 个用例） |
| `unit/test_squad_swarm.cpp` | 1 | 蜂群模式：多 worker 同时汇报，汇总不丢条目 |
| `unit/test_squad_thinking.cpp` | 8 | 思考开关：squad 级与角色级覆盖关系（还有 7 个用例） |
| `unit/test_squad_trigger.cpp` | 9 | /<squad> 触发解析：路径、注释、自然语言不被误判（还有 8 个用例） |
| `unit/test_snapshot.cpp` | 7 | 快照与 /undo：一轮一快照，只还原本会话产出的文件（还有 6 个用例） |
| `unit/test_storage_diff.cpp` | 8 | 会话库里存 diff 而不存正文：气泡与库一致（还有 7 个用例） |
| `unit/test_task_registry.cpp` | 10 | 后台任务表：状态流转、结束回调只发一次、结束后仍可读输出（还有 9 个用例） |
| `unit/test_todo_tool.cpp` | 4 | update_todo：四种标记、overview 归档、未确认的 done 不归档（还有 3 个用例） |
| `unit/test_token_estimate.cpp` | 6 | token 估算把工具 schema 算进去，与发送闸门同一口径（还有 5 个用例） |
| `unit/test_turn_params.cpp` | 2 | 一副回合参数：submit 工具、迭代上限、写权限、深度（还有 1 个用例） |
| `unit/test_turn_driver.cpp` | 2 | 回合链定序：Image→Squad→Task→Queue→Wish，顺序来自枚举（还有 1 个用例） |
| `unit/test_turn_end.cpp` | 5 | 回合结束原因：停止 / 迭代耗尽 / 取消 / 失败（还有 4 个用例） |
| `unit/test_view_image.cpp` | 8 | view_image：注册一轮、合成用户消息、非视觉模型直接报错（还有 7 个用例） |
| `unit/test_worker_wait.cpp` | 5 | 等待工作线程：有界等待，不 join 活着的线程（还有 4 个用例） |
| `unit/test_wish.cpp` | 11 | wish 状态机：两类上限、wish_block、decide 计数、工具过滤（还有 10 个用例） |
| `unit/test_wish_close.cpp` | 3 | wish 收尾：清单曾有活儿且已归档才算完成；同回合建清不算（还有 2 个用例） |

67 个文件，458 个用例。

## `proJV_tests_tools` (tools)

覆盖：内建工具与路径矩阵。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_file_tools.cpp` | 25 | 文件工具：读写改、md_file、format_file 的边界与返回文本（还有 24 个用例） |
| `unit/test_shell_output.cpp` | 12 | shell 输出裁剪：保留尾部、行数上限、超时说明（还有 11 个用例） |
| `unit/test_tool_paths.cpp` | 12 | 路径矩阵：工作区可写、sessions/logs 只读、越界文本带标记（还有 11 个用例） |
| `unit/test_web_api.cpp` | 7 | web 工具：search/fetch 的参数校验与错误文本（还有 6 个用例） |
| `unit/test_workspace_paths.cpp` | 6 | 工具按注入的 ToolPaths 解析相对路径（还有 5 个用例） |
| `unit/test_workspace_lock.cpp)` | 0 |  |
| `unit/test_api_errors.cpp` | 4 | HTTP 错误分类：401/402/429 与 400/413，窗口从错误体采纳（还有 3 个用例） |
| `unit/test_cli_args.cpp` | 6 | 命令行解析：run 子命令、--jsonl、--session、--approve（还有 5 个用例） |
| `unit/test_curl_error_text.cpp` | 7 | curl 错误码到人话的映射，含 TLS 与 DNS（还有 6 个用例） |
| `unit/test_deepseek_sse.cpp` | 5 | SSE 解析：文本增量、工具调用增量、结束原因、坏帧跳过（还有 4 个用例） |

10 个文件，84 个用例。

## `proJV_tests_client` (client)

覆盖：DeepSeek 客户端、错误文本、命令行参数。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_api_errors.cpp` | 4 | HTTP 错误分类：401/402/429 与 400/413，窗口从错误体采纳（还有 3 个用例） |
| `unit/test_cli_args.cpp` | 6 | 命令行解析：run 子命令、--jsonl、--session、--approve（还有 5 个用例） |
| `unit/test_curl_error_text.cpp` | 7 | curl 错误码到人话的映射，含 TLS 与 DNS（还有 6 个用例） |
| `unit/test_deepseek_sse.cpp` | 5 | SSE 解析：文本增量、工具调用增量、结束原因、坏帧跳过（还有 4 个用例） |

4 个文件，22 个用例。

## `proJV_tests_view` (view)

覆盖：视图模型、共享推导、golden 渲染。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_approval_logic.cpp` | 6 | 审批对话框：从参数里取出要显示的命令与目标（还有 5 个用例） |
| `unit/test_bubble_model.cpp` | 14 | 气泡推导：一条消息变成哪些气泡，工具行如何合并（还有 13 个用例） |
| `unit/test_diff_parse.cpp` | 9 | diff 解析：hunk 头、增删行、上下文行（还有 8 个用例） |
| `unit/test_markdown_text.cpp` | 14 | markdown 的标记化与换行计算（还有 13 个用例） |
| `unit/test_paste_flatten.cpp` | 4 | 粘贴展平：多行文本进输入框时保留语义（还有 3 个用例） |
| `unit/test_slash_menu.cpp` | 10 | 斜杠菜单：命令来自安装内容，描述截断按词边界（还有 9 个用例） |
| `unit/test_speaker_colors.cpp` | 4 | 说话人颜色：同一角色恒定，不同角色可区分（还有 3 个用例） |
| `unit/test_status_line.cpp` | 8 | 状态行文本：阶段、用量、模型、会话（还有 7 个用例） |
| `unit/test_theme_colors.cpp` | 6 | 主题颜色字段完整：每套主题都填满每个字段（还有 5 个用例） |
| `unit/test_theme_map.cpp` | 3 | 主题到 FTXUI 颜色的映射，不改语义只改表示（还有 2 个用例） |
| `unit/test_view_model.cpp` | 30 | 视图模型：行序、折叠、dock、模态框的整份推导（还有 29 个用例） |
| `golden/test_chat_render.cpp` | 10 | golden：一段对话的文字帧渲染逐行比对（还有 9 个用例） |
| `golden/test_markdown_render.cpp` | 9 | golden：markdown 渲染的换行与缩进（还有 8 个用例） |
| `golden/test_theme_editor.cpp` | 3 | golden：主题编辑器界面（还有 2 个用例） |
| `golden/test_todo_render.cpp` | 2 | golden：TODO 面板四种标记的渲染（还有 1 个用例） |
| `golden/test_tui_smoke.cpp` | 1 | 冒烟：TUI 能建起来并渲染一帧不崩 |

16 个文件，133 个用例。

## `proJV_tests_studio` (studio)

覆盖：studio 设计系统与文字层。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_modal_focus.cpp` | 3 | 模态框焦点：打开/关闭时键盘焦点归属正确（还有 2 个用例） |
| `unit/test_png_writer.cpp` | 4 | PNG 写出：文件头、尺寸、行序（还有 3 个用例） |
| `unit/test_studio_chrome.cpp` | 5 | 窗口外框尺寸：可拖拽的三段边界（还有 4 个用例） |
| `unit/test_studio_copy.cpp` | 8 | 选中复制：只复制选中文本，含行内换行（还有 7 个用例） |
| `unit/test_studio_design.cpp` | 40 | 设计系统：间距、圆角、字号取自 tokens（还有 39 个用例） |
| `unit/test_studio_select.cpp` | 7 | 对话框列表选择：上下移动、环绕、Enter 生效（还有 6 个用例） |

6 个文件，67 个用例。
