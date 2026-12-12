# 测试地图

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
| `unit/test_agent_request.cpp` | 4 | R2 regression tests: new session must not carry over overview/TODO/user-request context（还有 3 个用例） |
| `unit/test_compactor.cpp` | 2 | proJV tests -- the compactor has no state (design "Agent 工厂化", §5.3.1)（还有 1 个用例） |
| `unit/test_persist_sink.cpp` | 2 | proJV tests -- the sink is the only door (design "Agent 工厂化", §5.3 / G5)（还有 1 个用例） |
| `unit/test_role_report.cpp` | 3 | proJV tests -- a report turn with no submit verb says so, and asks for prose（还有 2 个用例） |
| `unit/test_squad_boundary.cpp` | 1 | proJV tests -- a squad worker inherits the session's boundary (design §5.2.1) |
| `unit/test_agent_role.cpp` | 10 | role turn: a scripted submit call comes back as the report（还有 9 个用例） |
| `unit/test_agent_status.cpp` | 4 | The status path is lock-free (design 01, section 4.2.2)（还有 3 个用例） |
| `unit/test_agent_archetypes.cpp` | 12 | The declarative agent table (design 01, section 4.3)（还有 11 个用例） |
| `unit/test_readonly_tools.cpp` | 2 | readonly tools: exactly the six that write nothing（还有 1 个用例） |
| `unit/test_readonly_agent.cpp` | 2 | proJV tests -- the read-only helper's ownership probe (the factory plan, §2.2 and §5.4)（还有 1 个用例） |
| `unit/test_agents_md.cpp` | 8 | AGENTS.md loading: the workspace root file becomes one fixed system message,（还有 7 个用例） |
| `unit/test_readonly_turn.cpp` | 1 | proJV tests -- a read-only turn cannot write (design "Agent 工厂化", §5.5) |
| `unit/test_approval_policy.cpp` | 7 | proJV -- the approval policy: which commands still reach the dialog（还有 6 个用例） |
| `unit/test_absorb_tool.cpp` | 7 | absorb_report: the one report-removing operation in the binary（还有 6 个用例） |
| `unit/test_capabilities.cpp` | 9 | P3, the capability map: what the model is told it can do（还有 8 个用例） |
| `unit/test_config.cpp` | 11 | proJV -- config.toml round-trip for the keys the F2 panel edits（还有 10 个用例） |
| `unit/test_ctrlc_guard.cpp` | 2 | proJV -- Ctrl+C must be handled no matter who owns the keyboard（还有 1 个用例） |
| `unit/test_daily_driver.cpp` | 18 | P2: the daily driver's pure logic. No pane, no network, no wall clock: the（还有 17 个用例） |
| `unit/test_daily_scheduler.cpp` | 5 | The daily controller's two switches (design "SDK", 8.3), tested on the driver the（还有 4 个用例） |
| `unit/test_delete_guard.cpp` | 18 | delete_guard: the pure classifier behind the shell approval dialog（还有 17 个用例） |
| `unit/test_diff_capture.cpp` | 11 | diff_capture: the unified diff a file-writing tool reports to the TUI（还有 10 个用例） |
| `unit/test_help_text.cpp` | 5 | proJV -- the single command table (src/core/help_text.h)（还有 4 个用例） |
| `unit/test_image_input.cpp` | 19 | Tests for vision input (doc 01): "@path" parsing, base64/magic sniffing,（还有 18 个用例） |
| `unit/test_install_shim.cpp` | 9 | proJV unit tests -- install / shim management（还有 8 个用例） |
| `unit/test_log_files.cpp` | 5 | log_files: the by-day log name and the 7-day retention rule（还有 4 个用例） |
| `unit/test_mcp.cpp` | 27 | Tests for the MCP client: framing, schema pass-through, the auto-visible tool（还有 26 个用例） |
| `unit/test_memory.cpp` | 9 | P0: projv_files/memory.md -- the one cross-session memory file（还有 8 个用例） |
| `unit/test_osc7501.cpp` | 20 | proJV unit tests -- OSC 7501 "Program Status Protocol" (sender side)（还有 19 个用例） |
| `unit/test_prompt_seed.cpp` | 5 | Tests for the single universal role seed (assistant.md)（还有 4 个用例） |
| `unit/test_prompt_style.cpp` | 6 | Tests for the communication-style seed upgrade (prompts_loader.cpp)（还有 5 个用例） |
| `unit/test_prompt_upgrade.cpp` | 17 | Tests for the prompt-seed upgrades (prompts_loader.cpp)（还有 16 个用例） |
| `unit/test_reasoning_content.cpp` | 6 | Serialization contract for `reasoning_content`（还有 5 个用例） |
| `unit/test_session_init.cpp` | 6 | Engine::initialize(): the three things a "no behaviour change" commit（还有 5 个用例） |
| `unit/test_session_meta.cpp` | 5 | P1: the conversation title, stored in the session database（还有 4 个用例） |
| `unit/test_engine.cpp` | 13 | proJV -- tests for the headless event stream and (later) the session runtime（还有 12 个用例） |
| `unit/test_session_title.cpp` | 5 | P1: asking DeepSeek for a conversation title（还有 4 个用例） |
| `unit/test_session_state.cpp` | 7 | The session state row on the load side (design 02, sections 3.2-3.4)（还有 6 个用例） |
| `unit/test_sdk.cpp` | 6 | The SDK's public surface (design "SDK", E1-E3), tested where a unit test can reach（还有 5 个用例） |
| `unit/test_sdk_glue.cpp` | 5 | The SDK's glue, pinned directly (sdk/harness_impl.h)（还有 4 个用例） |
| `unit/test_sdk_tool_paths.cpp` | 1 | The two places a squad worker's tools can come from (design "SDK", 6.3) |
| `unit/test_chat_anchor.cpp` | 3 | The waterfall's invariant, pinned: loading older messages must not move what you see（还有 2 个用例） |
| `unit/test_shell.cpp` | 1 | The shell (design 02): the object every host builds on, pinned at its seams |
| `unit/test_shared_context.cpp` | 4 | proJV -- the shared-context digest handed to squad agents（还有 3 个用例） |
| `unit/test_skill_index.cpp` | 5 | skill index: the frontmatter is the contract（还有 4 个用例） |
| `unit/test_squad_budget.cpp` | 6 | Engine-level contract fixes (05 follow-up, after the first monica run):（还有 5 个用例） |
| `unit/test_squad_deliverable.cpp` | 4 | proJV -- the squad deliverable contract（还有 3 个用例） |
| `unit/test_squad_engine.cpp` | 4 | Engine capability tests: tool_mode=auto (capability tools reachable),（还有 3 个用例） |
| `unit/test_squad_monica.cpp` | 6 | monica integration test: the example skill (repo ./skills/monica) must be（还有 5 个用例） |
| `unit/test_squad_parallel.cpp` | 7 | P3a of 05_SKILL_IMPROVE.md: one reply fans out to several fixed workers in（还有 6 个用例） |
| `unit/test_squad_rounds.cpp` | 2 | proJV -- a silent round must still show up in the chat（还有 1 个用例） |
| `unit/test_squad_runner.cpp` | 6 | SquadRunner tests: byte-level parity with the original /bigbang output, plus（还有 5 个用例） |
| `unit/test_squad_sop.cpp` | 6 | SOP pipeline squads (avenger / steve / musk): the three configs must load（还有 5 个用例） |
| `unit/test_squad_swarm.cpp` | 1 | Swarm feasibility probe: a manager dispatches to two workers via the |
| `unit/test_squad_thinking.cpp` | 8 | P2 of 05_SKILL_IMPROVE.md: thinking mode, the "missed tool call" nudge, and（还有 7 个用例） |
| `unit/test_squad_trigger.cpp` | 9 | Tests for the squad trigger chain (doc 02):（还有 8 个用例） |
| `unit/test_snapshot.cpp` | 7 | snapshot: the engine behind /undo（还有 6 个用例） |
| `unit/test_storage_diff.cpp` | 8 | Storage: the display-only `diff` column on `messages`（还有 7 个用例） |
| `unit/test_task_registry.cpp` | 10 | proJV -- background tasks (src/core/task_registry.h)（还有 9 个用例） |
| `unit/test_todo_tool.cpp` | 4 | proJV tests -- the TODO checklist's soft validation (design 08.7 §5)（还有 3 个用例） |
| `unit/test_token_estimate.cpp` | 6 | Token estimation: the official DeepSeek calibration is roughly 0.3 token per（还有 5 个用例） |
| `unit/test_turn_params.cpp` | 2 | Design 12, section 3: the main agent is not a special case, it is the turn（还有 1 个用例） |
| `unit/test_turn_driver.cpp` | 2 | The turn chain's vocabulary (design "SDK", 7.0)（还有 1 个用例） |
| `unit/test_turn_end.cpp` | 5 | Tests for the run_squad turn split (the "end the turn, run the squad, resume"（还有 4 个用例） |
| `unit/test_view_image.cpp` | 8 | view_image support: the pure pieces the tool relies on -- attachment loading（还有 7 个用例） |
| `unit/test_worker_wait.cpp` | 5 | proJV tests -- how the exit path decides (src/core/worker_wait.h)（还有 4 个用例） |
| `unit/test_wish.cpp` | 11 | proJV -- /wish mode (src/core/wish.h, src/tools/wish_tool.cpp)（还有 10 个用例） |
| `unit/test_wish_close.cpp` | 3 | The rule the user asked to have pinned: a checklist that HAD work and is then archived（还有 2 个用例） |

67 个文件，458 个用例。

## `proJV_tests_tools` (tools)

覆盖：内建工具与路径矩阵。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_file_tools.cpp` | 25 | P1 of 05_SKILL_IMPROVE.md: file tools（还有 24 个用例） |
| `unit/test_shell_output.cpp` | 12 | proJV -- exec_shell output shaping (the shell tools' output helper)（还有 11 个用例） |
| `unit/test_tool_paths.cpp` | 12 | The permission matrix: which roots a session may touch, and which of them are（还有 11 个用例） |
| `unit/test_web_api.cpp` | 7 | Tests for the official DeepSeek Search / Fetch integration (doc 03)（还有 6 个用例） |
| `unit/test_workspace_paths.cpp` | 6 | Regression tests for three bugs found by running monica on this repo（还有 5 个用例） |
| `unit/test_workspace_lock.cpp)` | 0 |  |
| `unit/test_api_errors.cpp` | 4 | proJV tests -- classifying an API failure from the text the client keeps（还有 3 个用例） |
| `unit/test_cli_args.cpp` | 6 | cli_args: the two meta commands that must run before anything else in main()（还有 5 个用例） |
| `unit/test_curl_error_text.cpp` | 7 | curl_error: the text a user sees when the network or TLS layer fails（还有 6 个用例） |
| `unit/test_deepseek_sse.cpp` | 5 | SSE parsing tests -- lock the streaming delta callback behavior（还有 4 个用例） |

10 个文件，84 个用例。

## `proJV_tests_client` (client)

覆盖：DeepSeek 客户端、错误文本、命令行参数。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_api_errors.cpp` | 4 | proJV tests -- classifying an API failure from the text the client keeps（还有 3 个用例） |
| `unit/test_cli_args.cpp` | 6 | cli_args: the two meta commands that must run before anything else in main()（还有 5 个用例） |
| `unit/test_curl_error_text.cpp` | 7 | curl_error: the text a user sees when the network or TLS layer fails（还有 6 个用例） |
| `unit/test_deepseek_sse.cpp` | 5 | SSE parsing tests -- lock the streaming delta callback behavior（还有 4 个用例） |

4 个文件，22 个用例。

## `proJV_tests_view` (view)

覆盖：视图模型、共享推导、golden 渲染。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_approval_logic.cpp` | 6 | Approval dialog logic tests（还有 5 个用例） |
| `unit/test_bubble_model.cpp` | 14 | Bubble derivation unit tests -- lock the 1:1 rules from legacy render_chat.cpp（还有 13 个用例） |
| `unit/test_diff_parse.cpp` | 9 | diff_view: turning the stored unified diff into a two-column layout（还有 8 个用例） |
| `unit/test_markdown_text.cpp` | 14 | Markdown parsing unit tests -- lock the 1:1 rules from legacy markdown_render（还有 13 个用例） |
| `unit/test_paste_flatten.cpp` | 4 | proJV -- paste burst detection (src/tui/paste_flatten.h)（还有 3 个用例） |
| `unit/test_slash_menu.cpp` | 10 | proJV -- the "/" completion menu (src/tui/slash_menu.h)（还有 9 个用例） |
| `unit/test_speaker_colors.cpp` | 4 | speaker_colors unit tests -- lock the deterministic, theme-driven mapping（还有 3 个用例） |
| `unit/test_status_line.cpp` | 8 | Status line / status bar text tests（还有 7 个用例） |
| `unit/test_theme_colors.cpp` | 6 | ThemeColors model tests -- verify the 74-field list is complete and JSON round-trips（还有 5 个用例） |
| `unit/test_theme_map.cpp` | 3 | theme_map tests（还有 2 个用例） |
| `unit/test_view_model.cpp` | 30 | view_model: the whole-screen contract (design 08.5, D4)（还有 29 个用例） |
| `golden/test_chat_render.cpp` | 10 | chat_view golden tests: render chat history (plain colored text) to Screen（还有 9 个用例） |
| `golden/test_markdown_render.cpp` | 9 | Markdown render golden test (table rendering check)（还有 8 个用例） |
| `golden/test_theme_editor.cpp` | 3 | Theme editor render + event regression test: opening F7 must not crash（还有 2 个用例） |
| `golden/test_todo_render.cpp` | 2 | TODO panel golden test（还有 1 个用例） |
| `golden/test_tui_smoke.cpp` | 1 | FTXUI integration smoke test: render DOM to an in-memory Screen (no TTY needed) |

16 个文件，133 个用例。

## `proJV_tests_studio` (studio)

覆盖：studio 设计系统与文字层。

| 文件 | 用例 | 钉住什么 |
|---|---|---|
| `unit/test_modal_focus.cpp` | 3 | proJV -- the Modal focus trap that broke the F1 help panel（还有 2 个用例） |
| `unit/test_png_writer.cpp` | 4 | png_writer: the studio's --screenshot encoder (design 08.6)（还有 3 个用例） |
| `unit/test_studio_chrome.cpp` | 5 | proJV tests -- the three draggable sizes of the studio chrome (design 08.7 §4)（还有 4 个用例） |
| `unit/test_studio_copy.cpp` | 8 | proJV tests -- selection arithmetic on RENDERED lines（还有 7 个用例） |
| `unit/test_studio_design.cpp` | 40 | proJV tests -- the studio's design system (design tokens, layout, text fitting)（还有 39 个用例） |
| `unit/test_studio_select.cpp` | 7 | proJV tests -- what a text selection covers（还有 6 个用例） |

6 个文件，67 个用例。
