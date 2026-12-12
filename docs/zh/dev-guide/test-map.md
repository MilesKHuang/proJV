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


## `proJV_tests_engine` (engine)

覆盖: agent, skills, context, session, runtime, mcp, daily routine.

67 files.

- `unit/test_agent_request.cpp`
- `unit/test_compactor.cpp`
- `unit/test_persist_sink.cpp`
- `unit/test_role_report.cpp`
- `unit/test_squad_boundary.cpp`
- `unit/test_agent_role.cpp`
- `unit/test_agent_status.cpp`
- `unit/test_agent_archetypes.cpp`
- `unit/test_readonly_tools.cpp`
- `unit/test_readonly_agent.cpp`
- `unit/test_agents_md.cpp`
- `unit/test_readonly_turn.cpp`
- `unit/test_approval_policy.cpp`
- `unit/test_absorb_tool.cpp`
- `unit/test_capabilities.cpp`
- `unit/test_config.cpp`
- `unit/test_ctrlc_guard.cpp`
- `unit/test_daily_driver.cpp`
- `unit/test_daily_scheduler.cpp`
- `unit/test_delete_guard.cpp`
- `unit/test_diff_capture.cpp`
- `unit/test_help_text.cpp`
- `unit/test_image_input.cpp`
- `unit/test_install_shim.cpp`
- `unit/test_log_files.cpp`
- `unit/test_mcp.cpp`
- `unit/test_memory.cpp`
- `unit/test_osc7501.cpp`
- `unit/test_prompt_seed.cpp`
- `unit/test_prompt_style.cpp`
- `unit/test_prompt_upgrade.cpp`
- `unit/test_reasoning_content.cpp`
- `unit/test_session_init.cpp`
- `unit/test_session_meta.cpp`
- `unit/test_engine.cpp`
- `unit/test_session_title.cpp`
- `unit/test_session_state.cpp`
- `unit/test_sdk.cpp`
- `unit/test_sdk_glue.cpp`
- `unit/test_sdk_tool_paths.cpp`
- `unit/test_chat_anchor.cpp`
- `unit/test_shell.cpp`
- `unit/test_shared_context.cpp`
- `unit/test_skill_index.cpp`
- `unit/test_squad_budget.cpp`
- `unit/test_squad_deliverable.cpp`
- `unit/test_squad_engine.cpp`
- `unit/test_squad_monica.cpp`
- `unit/test_squad_parallel.cpp`
- `unit/test_squad_rounds.cpp`
- `unit/test_squad_runner.cpp`
- `unit/test_squad_sop.cpp`
- `unit/test_squad_swarm.cpp`
- `unit/test_squad_thinking.cpp`
- `unit/test_squad_trigger.cpp`
- `unit/test_snapshot.cpp`
- `unit/test_storage_diff.cpp`
- `unit/test_task_registry.cpp`
- `unit/test_todo_tool.cpp`
- `unit/test_token_estimate.cpp`
- `unit/test_turn_params.cpp`
- `unit/test_turn_driver.cpp`
- `unit/test_turn_end.cpp`
- `unit/test_view_image.cpp`
- `unit/test_worker_wait.cpp`
- `unit/test_wish.cpp`
- `unit/test_wish_close.cpp`

## `proJV_tests_tools` (tools)

覆盖: the built-in tools and the path matrix.

10 files.

- `unit/test_file_tools.cpp`
- `unit/test_shell_output.cpp`
- `unit/test_tool_paths.cpp`
- `unit/test_web_api.cpp`
- `unit/test_workspace_paths.cpp`
- `unit/test_workspace_lock.cpp)`
- `unit/test_api_errors.cpp`
- `unit/test_cli_args.cpp`
- `unit/test_curl_error_text.cpp`
- `unit/test_deepseek_sse.cpp`

## `proJV_tests_client` (client)

覆盖: the DeepSeek client, errors, CLI arguments.

4 files.

- `unit/test_api_errors.cpp`
- `unit/test_cli_args.cpp`
- `unit/test_curl_error_text.cpp`
- `unit/test_deepseek_sse.cpp`

## `proJV_tests_view` (view)

覆盖: the view model, the shared derivation rules, the golden renders.

16 files.

- `unit/test_approval_logic.cpp`
- `unit/test_bubble_model.cpp`
- `unit/test_diff_parse.cpp`
- `unit/test_markdown_text.cpp`
- `unit/test_paste_flatten.cpp`
- `unit/test_slash_menu.cpp`
- `unit/test_speaker_colors.cpp`
- `unit/test_status_line.cpp`
- `unit/test_theme_colors.cpp`
- `unit/test_theme_map.cpp`
- `unit/test_view_model.cpp`
- `golden/test_chat_render.cpp`
- `golden/test_markdown_render.cpp`
- `golden/test_theme_editor.cpp`
- `golden/test_todo_render.cpp`
- `golden/test_tui_smoke.cpp`

## `proJV_tests_studio` (studio)

覆盖: the studio design system and the text surface.

6 files.

- `unit/test_modal_focus.cpp`
- `unit/test_png_writer.cpp`
- `unit/test_studio_chrome.cpp`
- `unit/test_studio_copy.cpp`
- `unit/test_studio_design.cpp`
- `unit/test_studio_select.cpp`

## SDK goal files (`ctest -L sdk`)

覆盖: SDK 的 goal 文件——每个都带断言、失败退出非零，且不需要 API key。

15 files.

- `sdk/e1_hello.cpp`
- `sdk/e2_stream.cpp`
- `sdk/e3_tools.cpp`
- `sdk/e3_squad_chain.cpp`
- `sdk/e5_daily.cpp`
- `sdk/e6_squad.cpp`
- `sdk/queue_goal.cpp`
- `sdk/approval_goal.cpp`
- `sdk/sessions_goal.cpp`
- `sdk/state_goal.cpp`
- `sdk/tasks_goal.cpp`
- `sdk/context_goal.cpp`
- `sdk/cancel_goal.cpp`
- `sdk/mcp_row_goal.cpp`
- `sdk/tools_goal.cpp`
