# proJV unit tests (doctest, vendored at external/doctest/doctest.h)
#
# Five executables by module (design 11, P5), each with a ctest LABEL, so a change
# to one area runs one binary:  ctest -L engine | tools | client | view | studio
#
# Every target links proJV_lib, so a test that is filed in the "wrong" module still
# compiles and still runs -- the label says what a change is expected to break, not
# what the test is allowed to touch.

set(ENGINE_TESTS
    unit/test_agent_request.cpp
    unit/test_compactor.cpp
    unit/test_compaction_cursor.cpp
    unit/test_persist_sink.cpp
    unit/test_role_report.cpp
    unit/test_squad_boundary.cpp
    unit/test_squad_run.cpp
    unit/test_agent_role.cpp
    unit/test_agent_status.cpp
    unit/test_agent_archetypes.cpp
    unit/test_readonly_tools.cpp
    unit/test_readonly_agent.cpp
    unit/test_agents_md.cpp
    unit/test_readonly_turn.cpp
    unit/test_dispatch_cancel.cpp
    unit/test_approval_policy.cpp
    unit/test_absorb_tool.cpp
    unit/test_capabilities.cpp
    unit/test_config.cpp
    unit/test_ctrlc_guard.cpp
    unit/test_daily_driver.cpp
    unit/test_events_head.cpp
    unit/test_fs_compat.cpp
    unit/test_platform_hooks.cpp
    unit/test_daily_scheduler.cpp
    unit/test_delete_guard.cpp
    unit/test_diff_capture.cpp
    unit/test_help_text.cpp
    unit/test_image_input.cpp
    unit/test_install_shim.cpp
    unit/test_log_files.cpp
    unit/test_mcp.cpp
    unit/test_memory.cpp
    unit/test_osc7501.cpp
    unit/test_prompt_seed.cpp
    unit/test_prompt_style.cpp
    unit/test_prompt_upgrade.cpp
    unit/test_reasoning_content.cpp
    unit/test_session_init.cpp
    unit/test_session_meta.cpp
    unit/test_engine.cpp
    unit/test_session_title.cpp
    unit/test_session_state.cpp
    unit/test_sdk.cpp
    unit/test_sdk_glue.cpp
    unit/test_harness_lifetime.cpp
    unit/test_sdk_tool_paths.cpp
    unit/test_chat_anchor.cpp
    unit/test_shell.cpp
    unit/test_shared_context.cpp
    unit/test_skill_index.cpp
    unit/test_squad_budget.cpp
    unit/test_squad_deliverable.cpp
    unit/test_squad_engine.cpp
    unit/test_squad_monica.cpp
    unit/test_squad_parallel.cpp
    unit/test_squad_rounds.cpp
    unit/test_squad_runner.cpp
    unit/test_squad_sop.cpp
    unit/test_squad_swarm.cpp
    unit/test_squad_thinking.cpp
    unit/test_squad_trigger.cpp
    unit/test_snapshot.cpp
    unit/test_storage_diff.cpp
    unit/test_task_registry.cpp
    unit/test_todo_tool.cpp
    unit/test_token_estimate.cpp
    unit/test_turn_params.cpp
    unit/test_turn_driver.cpp
    unit/test_turn_end.cpp
    unit/test_view_image.cpp
    unit/test_worker_wait.cpp
    unit/test_wish.cpp
    unit/test_wish_close.cpp
    unit/test_wish_progress.cpp
)

set(TOOLS_TESTS
    unit/test_file_tools.cpp
    unit/test_process_runner.cpp
    unit/test_shell_output.cpp
    unit/test_tool_paths.cpp
    unit/test_web_api.cpp
    unit/test_workspace_paths.cpp
    unit/test_workspace_lock.cpp)

set(CLIENT_TESTS
    unit/test_api_errors.cpp
    unit/test_cli_args.cpp
    unit/test_curl_error_text.cpp
    unit/test_deepseek_sse.cpp
)

# The view model, the shared derivation rules, and the golden renders: everything a
# front-end draws has to look identical, and these are the tests that say so.
set(VIEW_TESTS
    unit/test_approval_logic.cpp
    unit/test_bubble_model.cpp
    unit/test_diff_parse.cpp
    unit/test_markdown_text.cpp
    unit/test_paste_flatten.cpp
    unit/test_slash_menu.cpp
    unit/test_speaker_colors.cpp
    unit/test_status_line.cpp
    unit/test_theme_colors.cpp
    unit/test_theme_map.cpp
    unit/test_view_model.cpp
    golden/test_chat_render.cpp
    golden/test_markdown_render.cpp
    golden/test_theme_editor.cpp
    golden/test_todo_render.cpp
    golden/test_tui_smoke.cpp
)

# The studio's design system is plain C++ with no ImGui include, so the geometry the
# window is built from is pinned without a GPU, a window or a frame.
set(STUDIO_TESTS
    unit/test_studio_attach.cpp
    unit/test_modal_focus.cpp
    unit/test_png_writer.cpp
    unit/test_studio_chrome.cpp
    unit/test_studio_copy.cpp
    unit/test_studio_design.cpp
    unit/test_studio_select.cpp
    unit/test_studio_state.cpp
    ${APP_DIR}/studio/png_writer.cpp
    ${APP_DIR}/studio/studio_state.cpp
    ${APP_DIR}/studio/studio_paths.cpp
    ${APP_DIR}/studio/design/actions.cpp
    ${APP_DIR}/studio/design/agents.cpp
    ${APP_DIR}/studio/design/chrome.cpp
    ${APP_DIR}/studio/design/file_tree.cpp
    ${APP_DIR}/studio/design/fit.cpp
    ${APP_DIR}/studio/design/focus.cpp
    ${APP_DIR}/studio/design/gauges.cpp
    ${APP_DIR}/studio/design/layout.cpp
    ${APP_DIR}/studio/design/path_text.cpp
    ${APP_DIR}/studio/design/text_runs.cpp
    ${APP_DIR}/studio/design/text_select.cpp
    ${APP_DIR}/studio/design/tokens.cpp
    ${APP_DIR}/studio/design/toolbar.cpp
    ${APP_DIR}/studio/design/work_clock.cpp
)

# The golden renders and the view tests draw FTXUI elements; the studio copy test
# needs the real text surface. Both sets are compiled per target on purpose: a
# shared object file would need its own library, and design 11 keeps one.
set(VIEW_EXTRA_SOURCES
    ${APP_DIR}/tui/speaker_colors.cpp
    ${APP_DIR}/tui/chat_view.cpp
    ${APP_DIR}/tui/diff_view.cpp
    ${APP_DIR}/tui/markdown_view.cpp
    ${APP_DIR}/tui/theme_editor_view.cpp
    ${APP_DIR}/tui/theme_map.cpp
    ${APP_DIR}/tui/todo_view.cpp
)
set(STUDIO_EXTRA_SOURCES
    ${APP_DIR}/studio/studio_markdown.cpp
    ${APP_DIR}/studio/studio_text.cpp
    ${APP_DIR}/studio/studio_theme.cpp
    ${APP_DIR}/studio/design/fit.cpp
    ${APP_DIR}/studio/design/text_runs.cpp
    ${APP_DIR}/studio/design/text_select.cpp
    ${APP_DIR}/studio/design/tokens.cpp
)

# -- MCP test fixture -----------------------------------------------------
# MCP is a process protocol, so the test spawns a real executable. It must be its
# own target: linking the code into a test binary would produce a "server" that is
# already inside the test process and never exercises a pipe.
add_executable(fake_mcp_server fakes/fake_mcp_server.cpp)
target_include_directories(fake_mcp_server PRIVATE ${EXTERNAL_DIR})
if(WIN32)
    target_compile_definitions(fake_mcp_server PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()
if(MSVC)
    target_compile_options(fake_mcp_server PRIVATE /utf-8)
endif()

set(DOCTEST_MAIN unit/test_main.cpp)

# One function builds a target the same way five times: same includes, same link,
# same UTF-8 flags, same example-skills definition. A sixth target is one call.
function(projv_test_target name label sources extra)
    add_executable(${name} ${DOCTEST_MAIN} ${sources} ${extra})
    add_dependencies(${name} fake_mcp_server)
    target_include_directories(${name} PRIVATE
        ${EXTERNAL_DIR}
        ${EXTERNAL_DIR}/doctest
        ${EXTERNAL_DIR}/FTXUI-7.0.3/include
        ${SRC_DIR}
        ${APP_DIR}
        ${EXTERNAL_DIR}/SQLiteCpp-3.3.3/include
    )
    target_link_libraries(${name} PRIVATE proJV_lib ftxui::dom ftxui::component SQLiteCpp)
    # The example skills ship with the package, and the tests read them from there.
    target_compile_definitions(${name} PRIVATE
        PROJV_EXAMPLE_SQUADS_DIR="${CMAKE_SOURCE_DIR}/application/projv_files/squads")
    if(WIN32)
        target_compile_definitions(${name} PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
    if(MSVC)
        target_compile_options(${name} PRIVATE /utf-8)
    endif()
    add_test(NAME ${name} COMMAND ${name})
    set_tests_properties(${name} PROPERTIES LABELS "${label}")
endfunction()

projv_test_target(proJV_tests_engine engine "${ENGINE_TESTS}" "")
projv_test_target(proJV_tests_tools  tools  "${TOOLS_TESTS}"  "")
projv_test_target(proJV_tests_client client "${CLIENT_TESTS}" "")
projv_test_target(proJV_tests_view   view   "${VIEW_TESTS}"   "${VIEW_EXTRA_SOURCES}")
projv_test_target(proJV_tests_studio studio "${STUDIO_TESTS}" "${STUDIO_EXTRA_SOURCES}")

# The studio text surface is Dear ImGui: the design system is glued to the atlas and
# the draw list, so this target needs the vendored imgui target for its include
# paths (SYSTEM PUBLIC) and for the symbols the surface calls.
target_link_libraries(proJV_tests_studio PRIVATE projv_imgui)

# SQLiteCpp is linked PRIVATE by proJV_lib, so its symbols do not reach the tests.
# test_storage_diff opens a database directly to build a pre-migration schema, so
# the engine target links it explicitly -- scoped there on purpose: making the lib
# link it PUBLIC would leak the dependency into every consumer.
target_link_libraries(proJV_tests_engine PRIVATE SQLiteCpp)

# --- Headless copy probe -------------------------------------------------
# No API key, no model, no GPU, no window: it drives the real studio::TextSurface
# through a headless ImGui context with real mouse/keyboard events and checks that a
# drag's clipboard text equals the glyphs it covered (the "copy does not match the
# selection" bug, especially over Chinese). The unit test above pins the arithmetic;
# this one pins the font: only a real face can show that a CJK advance is not two
# Latin cells.
add_executable(proJV_copy_probe
    ${CMAKE_SOURCE_DIR}/tests/copy_selftest.cpp
    ${APP_DIR}/studio/studio_text.cpp
    ${APP_DIR}/studio/studio_markdown.cpp
    ${APP_DIR}/studio/studio_theme.cpp
    ${APP_DIR}/studio/design/tokens.cpp
    ${APP_DIR}/studio/design/fit.cpp
    ${APP_DIR}/studio/design/text_select.cpp
    ${APP_DIR}/studio/design/text_runs.cpp
)
target_include_directories(proJV_copy_probe PRIVATE
    ${EXTERNAL_DIR}
    ${SRC_DIR}
    ${APP_DIR}
)
target_link_libraries(proJV_copy_probe PRIVATE proJV_lib projv_imgui)
if(WIN32)
    target_compile_definitions(proJV_copy_probe PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()
if(MSVC)
    target_compile_options(proJV_copy_probe PRIVATE /utf-8)
endif()
add_test(NAME studio_copy_probe COMMAND proJV_copy_probe)
set_tests_properties(studio_copy_probe PROPERTIES LABELS "studio")

# --- The SDK's goal files ------------------------------------------------
# A sixth label, `sdk`: the embedding surface judged end to end (design
# 01_SDK_FRAMEWORK, E7). They have their own main and their own support.h, so they do
# not use projv_test_target -- that one links doctest's main.
add_subdirectory(sdk)
