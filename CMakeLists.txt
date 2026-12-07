cmake_minimum_required(VERSION 3.16)
project(proJV VERSION 0.8.8 LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 20)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Single source of truth for the version string shown in the UI. To bump the
# version, change ONLY the project() VERSION above; the code reads this macro.
add_compile_definitions(PROJV_VERSION="${PROJECT_VERSION}")

# --- Paths ---------------------------------------------------------------
set(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(EXTERNAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/external")
set(SRC_DIR      "${CMAKE_CURRENT_SOURCE_DIR}/src")

# --- Third-party dependencies --------------------------------------------
# The bundled deps (FTXUI / SQLiteCpp / libcurl) each ship install() rules
# that would leak their headers and static libs into our release package.
# Those artifacts are pruned from the CPack staging tree before zipping -- see
# cmake/prune_package.cmake and CPACK_PRE_BUILD_SCRIPTS at the bottom.

# libcurl: Windows builds from source, Linux uses the system library.
if(WIN32)
    set(CURL_USE_SCHANNEL ON CACHE BOOL "Use Windows native SSL" FORCE)
    set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
    set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
    set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
    set(CURL_DISABLE_LDAP ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_LDAPS ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_RTSP ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_POP3 ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_IMAP ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_SMTP ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_GOPHER ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_MQTT ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_DICT ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_TFTP ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_TELNET ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_FILE ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_FTP ON CACHE BOOL "" FORCE)
    set(CURL_DISABLE_SMB ON CACHE BOOL "" FORCE)
    set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
    set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
    set(PROJV_BUILD_CURL ON)
else()
    set(PROJV_BUILD_CURL OFF)
endif()

# FTXUI options: library only, no examples / tests / docs / install rules.
set(FTXUI_BUILD_EXAMPLES OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_TESTS OFF CACHE BOOL "" FORCE)
set(FTXUI_BUILD_DOCS OFF CACHE BOOL "" FORCE)
set(FTXUI_ENABLE_INSTALL OFF CACHE BOOL "" FORCE)

# SQLiteCpp (both platforms, built from source; also builds sqlite3).
# Its CMakeLists defaults SQLITECPP_RUN_CPPCHECK and SQLITECPP_RUN_CPPLINT to ON
# and attaches both as ALL custom targets. That is a lint gate for SQLiteCpp
# itself, not for us, and on CI it aborted the whole Windows build with
#   error MSB8066: Custom build for '...SQLiteCpp_cppcheck.rule' exited with code 1
# Turn them off before add_subdirectory so the option is already set.
set(SQLITECPP_RUN_CPPCHECK OFF CACHE BOOL "SQLiteCpp cppcheck target" FORCE)
set(SQLITECPP_RUN_CPPLINT OFF CACHE BOOL "SQLiteCpp cpplint target" FORCE)
add_subdirectory("${EXTERNAL_DIR}/SQLiteCpp-3.3.3"
                 "${CMAKE_BINARY_DIR}/SQLiteCpp")

# libcurl (Windows only; on Linux the system library is used instead).
if(PROJV_BUILD_CURL)
    add_subdirectory("${EXTERNAL_DIR}/curl-8.21.0"
                     "${CMAKE_BINARY_DIR}/external/curl-8.21.0")
endif()

# FTXUI (terminal UI toolkit).
add_subdirectory("${EXTERNAL_DIR}/FTXUI-7.0.3"
                 "${CMAKE_BINARY_DIR}/ftxui")

# libcurl include dir and link target for proJV_lib.
if(WIN32)
    set(CURL_INCLUDE_DIR "${EXTERNAL_DIR}/curl-8.21.0/include")
    set(CURL_LIBRARY libcurl)
else()
    find_package(CURL REQUIRED)
    set(CURL_INCLUDE_DIR ${CURL_INCLUDE_DIRS})
    set(CURL_LIBRARY ${CURL_LIBRARIES})
endif()

# --- Common sources (platform-agnostic business logic) -------------------
set(COMMON_SOURCES
    ${SRC_DIR}/client/models.cpp
    ${SRC_DIR}/client/deepseek.cpp
    ${SRC_DIR}/client/curl_error.cpp
    ${SRC_DIR}/core/config.cpp
    ${SRC_DIR}/core/agent.cpp
    ${SRC_DIR}/core/api_errors.cpp
    ${SRC_DIR}/core/delete_guard.cpp
    ${SRC_DIR}/core/snapshot.cpp
    ${SRC_DIR}/core/session.cpp
    ${SRC_DIR}/core/tool/registry.cpp
    ${SRC_DIR}/core/tool/tool_paths.cpp
    ${SRC_DIR}/tools/file/file_tool.cpp
    # The daily pane's one report-removing operation (absorb_report). Separate file
    # because it is the only tool whose permission is its own path bound.
    ${SRC_DIR}/tools/agent/absorb_tool.cpp
    ${SRC_DIR}/tools/file/format_tool.cpp
    ${SRC_DIR}/tools/file/md_file_tool.cpp
    ${SRC_DIR}/tools/file/edit_file_tool.cpp
    ${SRC_DIR}/core/tool/diff_capture.cpp
    ${SRC_DIR}/tools/file/file_search_tool.cpp
    ${SRC_DIR}/tools/web/web_tools.cpp
    ${SRC_DIR}/core/context/todo.cpp
    ${SRC_DIR}/core/agent/wish_tool.cpp
    # The one cross-session memory file (design 09, P0): the file format, the
    # trimming caps and the update_memory tool live together so the writer and the
    # reader cannot disagree about the limits.
    ${SRC_DIR}/tools/agent/memory_tool.cpp
    # Background tasks: detached children with file-backed output. Platform-agnostic
    # (the #ifdefs live inside task_registry.cpp), so it belongs here.
    ${SRC_DIR}/core/task_registry.cpp
    ${SRC_DIR}/tools/shell/task_output_tool.cpp
    # Output shaping for exec_shell (tail-first truncation). Platform-agnostic and
    # shared by both process runners, so it lives here, not in PLATFORM_SOURCES.
    ${SRC_DIR}/common/shell_output.cpp
    ${SRC_DIR}/platform/process/isystem_util.cpp
    ${SRC_DIR}/core/storage.cpp
    ${SRC_DIR}/core/tool_list_parser.cpp
    ${SRC_DIR}/core/prompts_loader.cpp
    ${SRC_DIR}/core/project_context.cpp
    ${SRC_DIR}/core/context_assembler.cpp
    # SessionRuntime: the whole orchestration with no view attached (design 08).
    # The TUI and the `run` subcommand both drive it through submit/run/cancel.
    ${SRC_DIR}/core/session_runtime.cpp
    # routine.json -> "what should run now": pure date logic plus the driver the
    # studio's resident daily pane ticks. Front-end neutral (no FTXUI, no ImGui),
    # so the unit test links it from here -- the studio only owns the pane.
    ${SRC_DIR}/core/daily_routine.cpp
    # Bounded join (worker_wait.h): a worker that ignores its cancel flag must not
    # be able to keep the process — or the window — alive at exit.
    ${SRC_DIR}/core/worker_wait.cpp
    # The one command table (/help, the "/" menu, F1). In the lib so the unit test
    # can link it without pulling in the TUI.
    ${SRC_DIR}/core/help_text.cpp
    ${SRC_DIR}/core/sub_agent.cpp
    ${SRC_DIR}/core/image_input.cpp
    ${SRC_DIR}/core/skill_trigger.cpp
    ${SRC_DIR}/core/skill_runner.cpp
    ${SRC_DIR}/platform/app/terminal_status.cpp
    # Paste detection: pure timing/boolean logic, no FTXUI. Lives in the lib (not
    # in proJV_tui) because the unit test links proJV_lib only.
    ${SRC_DIR}/tui/paste_flatten.cpp
    # --- Front-end-neutral view logic (design 08.5, D5) --------------------
    # These translation units live under src/tui for historical reasons but
    # contain no FTXUI type (verified: no ftxui include in any of them). They sit
    # in the lib so proJV_tui, proJV_studio and the unit tests share ONE copy of
    # the derivation rules instead of three that drift. The TUI's own rendering
    # (chat_view, markdown_view, theme_map, the dialogs) stays in proJV_tui.
    ${SRC_DIR}/tui/bubble_model.cpp
    ${SRC_DIR}/tui/markdown_text.cpp
    ${SRC_DIR}/tui/status_line.cpp
    ${SRC_DIR}/tui/status_bar.cpp
    ${SRC_DIR}/tui/approval_logic.cpp
    ${SRC_DIR}/tui/slash_menu.cpp
    ${SRC_DIR}/tui/theme_colors.cpp
    ${SRC_DIR}/tui/theme_manager.cpp
    # The whole-screen view model (design 08.5, D4): Source -> Screen -> one JSON
    # object. The contract both front-ends render from.
    ${SRC_DIR}/core/view_model.cpp
    # Unified diff -> aligned rows: the pairing/trim/cap rule the TUI and the
    # studio both draw (design 08.5, D5).
    ${SRC_DIR}/core/diff_rows.cpp
    # Palette slots for speaker accents: the table the TUI and the studio share.
    ${SRC_DIR}/core/speaker_slots.cpp
    # MCP client (stdio JSON-RPC): framing, three-pipe child control, config,
    # resident server pool. Platform-agnostic; the #ifdefs live in mcp_process.
    ${SRC_DIR}/core/mcp_protocol.cpp
    ${SRC_DIR}/core/mcp_config.cpp
    ${SRC_DIR}/core/mcp_process.cpp
    ${SRC_DIR}/core/mcp_manager.cpp
    # Install / shim management (--install / --post-install / --uninstall /
    # --purge). Cross-platform: std::filesystem plus a few #ifdef blocks, so the
    # unit tests link it from here.
    ${SRC_DIR}/platform/app/install_shim.cpp
    ${SRC_DIR}/platform/app/cli_args.cpp
    ${SRC_DIR}/platform/app/log_files.cpp
    # The one header every tool reads its roots from (design 11, P2): the
    # workspace, the exe dir and the projv_files/ tree that hangs off it.
    ${SRC_DIR}/platform/app/paths.cpp
    ${SRC_DIR}/platform/system/system_stats.cpp
    ${EXTERNAL_DIR}/loguru.cpp
)

set(HEADERS
    ${SRC_DIR}/client/models.h
    ${SRC_DIR}/client/deepseek.h
    ${SRC_DIR}/core/config.h
    ${SRC_DIR}/core/agent.h
    ${SRC_DIR}/core/delete_guard.h
    ${SRC_DIR}/core/snapshot.h
    ${SRC_DIR}/common/sha256.h
    ${SRC_DIR}/core/session.h
    ${SRC_DIR}/core/storage.h
    ${SRC_DIR}/core/tool/registry.h
    ${SRC_DIR}/core/tool/tool_paths.h
    ${SRC_DIR}/core/skill_config.h
    ${SRC_DIR}/core/image_input.h
    ${SRC_DIR}/core/skill_trigger.h
    ${SRC_DIR}/common/base64.h
    ${SRC_DIR}/core/sub_agent.h
    ${SRC_DIR}/core/skill_runner.h
    ${SRC_DIR}/platform/app/terminal_status.h
    ${SRC_DIR}/core/mcp_protocol.h
    ${SRC_DIR}/core/mcp_config.h
    ${SRC_DIR}/core/mcp_process.h
    ${SRC_DIR}/core/mcp_manager.h
    ${SRC_DIR}/platform/app/install_shim.h
    ${SRC_DIR}/platform/app/cli_args.h
    ${SRC_DIR}/platform/app/log_files.h
    ${SRC_DIR}/platform/app/paths.h
    ${SRC_DIR}/client/curl_error.h
    ${SRC_DIR}/tools/file/file_tool.h
    ${SRC_DIR}/tools/agent/absorb_tool.h
    ${SRC_DIR}/core/tool/diff_capture.h
    ${SRC_DIR}/tools/shell/python_tool_manager.h
    ${SRC_DIR}/common/json_utils.h
    ${SRC_DIR}/common/shell_output.h
    ${SRC_DIR}/core/task_registry.h
    ${SRC_DIR}/core/wish.h
    ${SRC_DIR}/core/agent/wish_tool.h
    ${SRC_DIR}/tools/agent/memory_tool.h
    # Headless event stream + the runtime that emits it (design 08). Header-only, so
    # they need no COMMON_SOURCES entry; listed for the IDE view.
    ${SRC_DIR}/core/events.h
    ${SRC_DIR}/core/session_runtime.h
    # Whole-screen view model + the shared diff alignment (design 08.5).
    ${SRC_DIR}/core/view_model.h
    ${SRC_DIR}/core/speaker_slots.h
    ${SRC_DIR}/core/diff_rows.h
    # Deliverable text rules shared by SkillRunner and SubAgent.
    ${SRC_DIR}/core/skill_text.h
)

# --- Platform-specific sources -------------------------------------------
if(WIN32)
    set(PLATFORM_SOURCES
        ${SRC_DIR}/tools/shell/shell_tool.cpp
        ${SRC_DIR}/tools/shell/python_tool_manager.cpp
        ${SRC_DIR}/platform/process/process_runner_win.cpp
        ${SRC_DIR}/platform/process/system_util_win.cpp
        ${SRC_DIR}/platform/system/system_stats_win.cpp
    )
else()
    set(PLATFORM_SOURCES
        ${SRC_DIR}/tools/shell/shell_tool.cpp
        ${SRC_DIR}/tools/shell/python_tool_manager.cpp
        ${SRC_DIR}/platform/process/process_runner_linux.cpp
        ${SRC_DIR}/platform/process/system_util_linux.cpp
        ${SRC_DIR}/platform/system/system_stats_linux.cpp
    )
endif()

# --- Release build: strip debug logs -------------------------------------
# Use generator expression for multi-config generators (MSVC/Xcode).
# $<$<CONFIG:Release>:PROJV_RELEASE> adds the define only for Release config.
add_compile_definitions($<$<CONFIG:Release>:PROJV_RELEASE>)

# --- Static library (proJV_lib) ------------------------------------------
add_library(proJV_lib STATIC ${COMMON_SOURCES} ${PLATFORM_SOURCES} ${HEADERS})

# Common includes
target_include_directories(proJV_lib PRIVATE
    ${EXTERNAL_DIR}
    ${SRC_DIR}
    ${SRC_DIR}/client
    ${CURL_INCLUDE_DIR}
)

# --- Platform: Windows ---------------------------------------------------
if(WIN32)
    target_link_libraries(proJV_lib PRIVATE
        crypt32 ole32 shell32 comctl32 comdlg32 gdi32 user32 dbghelp advapi32
        pdh psapi
        ${CURL_LIBRARY}
        SQLiteCpp
    )
    target_compile_definitions(proJV_lib PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    )
    if(MSVC)
        # Sources are UTF-8; compile the lib as UTF-8 too so Chinese string
        # literals are encoded correctly. NOTE: must be target_compile_options
        # (add_compile_options after add_library would NOT apply to proJV_lib).
        target_compile_options(proJV_lib PRIVATE /utf-8 /wd4005)
    endif()

# --- Platform: Linux -----------------------------------------------------
else()
    target_link_libraries(proJV_lib PRIVATE
        ${CURL_LIBRARY}
        SQLiteCpp
        pthread
        dl
    )
endif()

# --- TUI frontend --------------------------------------------------------
# Only the files that return an ftxui::Element / build a Component are here.
# Everything front-end-neutral (bubble_model, markdown_text, status_line,
# status_bar, approval_logic, slash_menu, theme_colors, theme_manager) is in
# proJV_lib; listing it twice would be a duplicate-symbol link error.
add_executable(proJV_tui
    ${SRC_DIR}/tui/main_tui.cpp
    ${SRC_DIR}/tui/terminal.cpp
    ${SRC_DIR}/tui/app_tui.cpp
    ${SRC_DIR}/tui/chat_view.cpp
    ${SRC_DIR}/tui/diff_view.cpp
    ${SRC_DIR}/tui/speaker_colors.cpp
    ${SRC_DIR}/tui/markdown_view.cpp
    ${SRC_DIR}/tui/todo_view.cpp
    ${SRC_DIR}/tui/config_view.cpp
    ${SRC_DIR}/tui/mcp_view.cpp
    ${SRC_DIR}/tui/theme_map.cpp
    ${SRC_DIR}/tui/theme_editor_view.cpp
    ${SRC_DIR}/tui/clipboard.cpp
)
target_include_directories(proJV_tui PRIVATE
    ${EXTERNAL_DIR}/FTXUI-7.0.3/include
    ${EXTERNAL_DIR}
    ${SRC_DIR}
    ${SRC_DIR}/client
    ${SRC_DIR}/tui
)
target_link_libraries(proJV_tui PRIVATE proJV_lib ftxui::component)

if(WIN32)
    target_compile_definitions(proJV_tui PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    )
endif()
if(MSVC)
    target_compile_options(proJV_tui PRIVATE /utf-8)
endif()

# --- Deploy projv_files/ into the build tree ----------------------------
# The engine reads projv_files/ from {exeDir}. A released package gets it from
# install(); a build tree has to get it too, or a local run has no themes and no
# skills and looks healthy while it is not (design 11, P1). Only the editable
# subtrees are synced -- never config.toml, sessions/ or logs/.
add_custom_command(TARGET proJV_tui POST_BUILD
    COMMAND ${CMAKE_COMMAND}
            -DSRC=${CMAKE_SOURCE_DIR}/projv_files
            -DDST=$<TARGET_FILE_DIR:proJV_tui>/projv_files
            -P ${CMAKE_SOURCE_DIR}/cmake/sync_projv_files.cmake
    COMMENT "Syncing projv_files/ -> build tree"
)

# --- Dear ImGui (docking branch), vendored: the studio's only GUI dependency --
# Version + commit are recorded in AGENTS.md's vendored table. Only the core
# library and the two backends each platform needs are compiled; the demo and the
# example backends stay out of the build (they are not shipped).
set(IMGUI_DIR "${EXTERNAL_DIR}/imgui-1.93.0-docking")
add_library(projv_imgui STATIC
    ${IMGUI_DIR}/imgui.cpp
    ${IMGUI_DIR}/imgui_draw.cpp
    ${IMGUI_DIR}/imgui_tables.cpp
    ${IMGUI_DIR}/imgui_widgets.cpp
    # std::string overloads for InputText: the config form edits std::string.
    ${IMGUI_DIR}/misc/cpp/imgui_stdlib.cpp
)
target_include_directories(projv_imgui SYSTEM PUBLIC
    ${IMGUI_DIR}
    ${IMGUI_DIR}/backends
    ${IMGUI_DIR}/misc/cpp
)
if(MSVC)
    target_compile_options(projv_imgui PRIVATE /utf-8)
endif()

# --- studio: the GUI front-end (design 08.5 D3) ------------------------------
# Always built. It links proJV_lib for everything that is not drawing, so the
# TUI and the window share one orchestration (SessionRuntime) and one view model.
set(STUDIO_DIR "${SRC_DIR}/studio")
set(STUDIO_SOURCES
    ${STUDIO_DIR}/studio_app.cpp
    ${STUDIO_DIR}/studio_theme.cpp
    ${STUDIO_DIR}/studio_markdown.cpp
    ${STUDIO_DIR}/studio_text.cpp
    ${STUDIO_DIR}/studio_input.cpp
    ${STUDIO_DIR}/studio_ui.cpp
    ${STUDIO_DIR}/studio_leftbar.cpp
    ${STUDIO_DIR}/studio_modals.cpp
    ${STUDIO_DIR}/png_writer.cpp
    # tui::beepIdle(): the studio makes the TUI's own "a turn ended" sound, and one
    # implementation is better than a second MessageBeep that can drift from it.
    ${SRC_DIR}/tui/terminal.cpp
    # The design system: pure tokens + layout + text fitting (no ImGui), then the
    # widget kit that paints them.
    ${STUDIO_DIR}/design/tokens.cpp
    ${STUDIO_DIR}/design/layout.cpp
    ${STUDIO_DIR}/design/fit.cpp
    ${STUDIO_DIR}/design/actions.cpp
    ${STUDIO_DIR}/design/file_tree.cpp
    ${STUDIO_DIR}/design/path_text.cpp
    ${STUDIO_DIR}/design/gauges.cpp
    ${STUDIO_DIR}/design/work_clock.cpp
    # The three draggable chrome sizes: the read path (computeFrame) and the drag
    # handles call the same functions, so a drag stops where a resize stops.
    ${STUDIO_DIR}/design/chrome.cpp
    # What a text selection covers: the ordering the surface, the highlight and the
    # clipboard share. ImGui-free so the unit tests can pin it (see tests/CMakeLists).
    ${STUDIO_DIR}/design/text_select.cpp
    # Selection arithmetic on RENDERED lines: character offsets measured by the font
    # that draws them, so a click, a highlight and a copy agree on a mixed Latin/CJK
    # line. ImGui-free (it consumes offsets the layout already measured), unit-tested.
    ${STUDIO_DIR}/design/text_runs.cpp
    ${STUDIO_DIR}/ui/ui.cpp
)
set(STUDIO_BACKEND_SOURCES
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)

if(WIN32)
    # D1: Win32 has the only complete IME pipeline. No SDL2 on this platform.
    list(APPEND STUDIO_SOURCES ${STUDIO_DIR}/main_studio.cpp
                               ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
                               ${SRC_DIR}/platform/desktop/desktop_win.cpp)
    find_package(OpenGL REQUIRED)
else()
    # D1: SDL2, because GLFW has no IME support at all. System library, the same
    # treatment libcurl gets on Linux (see docs/en/user-guide/01-install.md).
    # CONFIG mode: SDL2 ships sdl2-config.cmake in libsdl2-dev; CMake itself has
    # no FindSDL2 module, so the explicit form says what is actually looked for.
    find_package(SDL2 CONFIG REQUIRED)
    list(APPEND STUDIO_SOURCES ${STUDIO_DIR}/main_studio_sdl.cpp
                               ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
                               ${SRC_DIR}/platform/desktop/desktop_linux.cpp)
    find_package(OpenGL REQUIRED)
endif()

add_executable(proJV_studio ${STUDIO_SOURCES} ${STUDIO_BACKEND_SOURCES})
target_include_directories(proJV_studio PRIVATE
    ${EXTERNAL_DIR}
    ${SRC_DIR}
    ${SRC_DIR}/client
    ${STUDIO_DIR}
)
target_link_libraries(proJV_studio PRIVATE proJV_lib projv_imgui)

if(WIN32)
    target_link_libraries(proJV_studio PRIVATE OpenGL::GL imm32 dwmapi gdi32 shell32)
    target_compile_definitions(proJV_studio PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    )
    if(MSVC)
        target_compile_options(proJV_studio PRIVATE /utf-8)
        # No console window behind the GUI: the entry point is wWinMain.
        target_link_options(proJV_studio PRIVATE /SUBSYSTEM:WINDOWS)
    endif()
else()
    target_link_libraries(proJV_studio PRIVATE OpenGL::GL)
    if(TARGET SDL2::SDL2)
        target_link_libraries(proJV_studio PRIVATE SDL2::SDL2)
    else()
        target_include_directories(proJV_studio PRIVATE ${SDL2_INCLUDE_DIRS})
        target_link_libraries(proJV_studio PRIVATE ${SDL2_LIBRARIES})
    endif()
endif()

# The studio reads the same projv_files/ layout; a build tree has to carry it next
# to BOTH binaries or the two front-ends see different worlds.
add_custom_command(TARGET proJV_studio POST_BUILD
    COMMAND ${CMAKE_COMMAND}
            -DSRC=${CMAKE_SOURCE_DIR}/projv_files
            -DDST=$<TARGET_FILE_DIR:proJV_studio>/projv_files
            -P ${CMAKE_SOURCE_DIR}/cmake/sync_projv_files.cmake
    COMMENT "Syncing projv_files/ -> build tree (studio)"
)

# --- Tests ---------------------------------------------------------------
option(PROJV_BUILD_TESTS "Build proJV unit tests" ON)
option(PROJV_BUILD_E2E "Build the headless end-to-end harness (dev only)" OFF)
if(PROJV_BUILD_E2E)
    set(E2E_SOURCES
        ${CMAKE_SOURCE_DIR}/tests/e2e/main_e2e.cpp
        ${SRC_DIR}/tui/terminal.cpp
        ${SRC_DIR}/tui/app_tui.cpp
        ${SRC_DIR}/tui/chat_view.cpp
        ${SRC_DIR}/tui/diff_view.cpp
        ${SRC_DIR}/tui/speaker_colors.cpp
        ${SRC_DIR}/tui/markdown_view.cpp
        ${SRC_DIR}/tui/todo_view.cpp
        ${SRC_DIR}/tui/config_view.cpp
        ${SRC_DIR}/tui/mcp_view.cpp
        ${SRC_DIR}/tui/theme_map.cpp
        ${SRC_DIR}/tui/theme_editor_view.cpp
        ${SRC_DIR}/tui/clipboard.cpp
    )
    add_executable(proJV_e2e ${E2E_SOURCES})
    target_include_directories(proJV_e2e PRIVATE
        ${EXTERNAL_DIR}/FTXUI-7.0.3/include
        ${EXTERNAL_DIR}
        ${SRC_DIR}
        ${SRC_DIR}/client
        ${SRC_DIR}/tui
    )
    target_link_libraries(proJV_e2e PRIVATE proJV_lib ftxui::component)
    target_compile_definitions(proJV_e2e PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX
    )
    if(MSVC)
        target_compile_options(proJV_e2e PRIVATE /utf-8)
    endif()
endif()
if(PROJV_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

# --- Release payload: install rules + CPack ------------------------------
# Default install prefix: a user-level directory, so `cmake --install` needs no
# administrator rights. An explicit
# -DCMAKE_INSTALL_PREFIX always wins; we only replace CMake's own default.
if(CMAKE_INSTALL_PREFIX_INITIALIZED_TO_DEFAULT)
    if(WIN32)
        set(CMAKE_INSTALL_PREFIX "$ENV{LOCALAPPDATA}/Programs/projv" CACHE PATH "" FORCE)
    elseif(APPLE)
        set(CMAKE_INSTALL_PREFIX "$ENV{HOME}/Library/Application Support/projv" CACHE PATH "" FORCE)
    else()
        set(CMAKE_INSTALL_PREFIX "$ENV{HOME}/.local/share/projv" CACHE PATH "" FORCE)
    endif()
endif()

# Layout produced by `cpack` (and `cmake --install`):
#   proJV_v<VER>_win64/
#     proJV_tui.exe
#     projv_files/{pytool,theme,skills}   <- copy this next to the exe
#     README.md, README_zh.md, LICENSE
# A user only needs to keep proJV_tui.exe + projv_files/ together and run.
# The dependencies contribute no install() rules (see cmake/third_party/), so
# this install set is exactly what ships.
# NOTE: projv_files/prompts/ and projv_files/sessions/ are created and seeded
# by the exe on first launch, so they are intentionally not shipped.
install(TARGETS proJV_tui proJV_studio RUNTIME DESTINATION .)

install(DIRECTORY "${CMAKE_SOURCE_DIR}/projv_files/"
        DESTINATION projv_files
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        # Never ship secrets or history: these are generated on first launch.
        # CI builds from a clean checkout, but a local `cpack` would otherwise
        # pack the developer's API key and chat sessions.
        PATTERN "config.toml" EXCLUDE
        PATTERN "sessions" EXCLUDE
        PATTERN "prompts" EXCLUDE)

# The example squads and the authoring guide travel inside projv_files/skills/,
# so the install(DIRECTORY projv_files/) above already ships them. A skill is a
# folder; nothing here is compiled in.

install(FILES
        "${CMAKE_SOURCE_DIR}/README.md"
        "${CMAKE_SOURCE_DIR}/README_zh.md"
        "${CMAKE_SOURCE_DIR}/LICENSE"
        DESTINATION .)

# Prune dependency install artifacts. The bundled dep subprojects (FTXUI /
# SQLiteCpp / libcurl) register install() rules that drop their headers and
# static libs under include/ lib/ bin/ share/ in the staging tree. Our own
# payload lives only at the root (proJV_tui.exe, README*, LICENSE) and under
# projv_files/, so removing those four directories leaves exactly the runtime.
# Runs at install time, in order AFTER the subdirectory install scripts.
install(CODE [[
  foreach(_dep_dir include lib bin share)
    if(EXISTS "${CMAKE_INSTALL_PREFIX}/${_dep_dir}")
      message(STATUS "prune: removing staging dir '${_dep_dir}/' (dependency artifacts)")
      file(REMOVE_RECURSE "${CMAKE_INSTALL_PREFIX}/${_dep_dir}")
    endif()
  endforeach()
]])

# Last step: let the just-installed binary write the `projv` shim, so the
# download-a-ZIP route and the cmake route end in the same state. Only a
# warning: a packaged / cross-compiled staging tree may not be runnable here,
# and a failed shim must never fail the install itself.
install(CODE [[
  set(_exe "${CMAKE_INSTALL_PREFIX}/proJV_tui${CMAKE_EXECUTABLE_SUFFIX}")
  # CPack stages into *_CPack_Packages/*: packaging must never create a command
  # in the machine or profile that builds the package.
  if("${CMAKE_INSTALL_PREFIX}" MATCHES "_CPack_Packages")
    message(STATUS "cpack staging: skipping the shim step (install it on the target machine)")
  elseif(EXISTS "${_exe}")
    execute_process(COMMAND "${_exe}" --post-install
                    RESULT_VARIABLE _shim_result
                    OUTPUT_VARIABLE _shim_output)
    if(NOT _shim_result EQUAL 0)
      message(WARNING "proJV installed, but the `projv` command was not created "
                      "(run it yourself: \"${_exe}\" --post-install)")
    else()
      message(STATUS "${_shim_output}")
    endif()
  endif()
]])

# --- CPack: one-click package (ZIP on Windows, TGZ on Linux) -------------
# Releases are produced by .github/workflows/release.yml on a `v*` tag; the
# same commands work locally:
#   cmake -B build -DCMAKE_BUILD_TYPE=Release
#   cmake --build build --config Release
#   cpack --config build/CPackConfig.cmake -B dist
if(WIN32)
    set(CPACK_GENERATOR "ZIP")
    set(CPACK_SYSTEM_NAME "windows-x64")
else()
    set(CPACK_GENERATOR "TGZ")
    set(CPACK_SYSTEM_NAME "linux-x64")
endif()
set(CPACK_PACKAGE_NAME "proJV")
set(CPACK_PACKAGE_VENDOR "Humanity")
set(CPACK_PACKAGE_VERSION "${PROJECT_VERSION}")
set(CPACK_PACKAGE_VERSION_MAJOR "${PROJECT_VERSION_MAJOR}")
set(CPACK_PACKAGE_VERSION_MINOR "${PROJECT_VERSION_MINOR}")
set(CPACK_PACKAGE_VERSION_PATCH "${PROJECT_VERSION_PATCH}")
set(CPACK_PACKAGE_DESCRIPTION_SUMMARY "proJV -- native C++ DeepSeek AI agent (TUI)")
set(CPACK_PACKAGE_FILE_NAME "proJV-${PROJECT_VERSION}-${CPACK_SYSTEM_NAME}")
set(CPACK_INCLUDE_TOPLEVEL_DIRECTORY ON)
include(CPack)
