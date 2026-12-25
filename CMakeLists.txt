cmake_minimum_required(VERSION 3.16)
project(proJV VERSION 0.9.6 LANGUAGES C CXX)

# The C++ standard is a knob, not a constant. 17 is the default because the old
# macOS toolchains this project is ported to (10.13 / 10.14) have no C++20, and
# nothing in the tree needs a C++20 feature; the vendored dependencies
# (toml11, SQLiteCpp, FTXUI, ImGui, curl) all build as C++17 too. A host that
# wants 20 passes -DPROJV_CXX_STANDARD=20 and gets the same sources.
set(PROJV_CXX_STANDARD "17" CACHE STRING "C++ standard for proJV_lib and its hosts (17 or 20)")
set(CMAKE_CXX_STANDARD ${PROJV_CXX_STANDARD})
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# Single source of truth for the version string shown in the UI. To bump the
# version, change ONLY the project() VERSION above; the code reads this macro.
add_compile_definitions(PROJV_VERSION="${PROJECT_VERSION}")

# --- Paths ---------------------------------------------------------------
set(PROJECT_ROOT "${CMAKE_CURRENT_SOURCE_DIR}")
set(EXTERNAL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/projv_harness/external")
set(SRC_DIR      "${CMAKE_CURRENT_SOURCE_DIR}/projv_harness")
# The hosts are their own tree (design 02); until step 3 they still live under src/.
set(APP_DIR      "${CMAKE_CURRENT_SOURCE_DIR}/application")
# Both are needed by the per-module source lists below, so they are defined with
# the other paths rather than next to the targets that use them.
set(STUDIO_DIR   "${APP_DIR}/studio")
set(IMGUI_DIR    "${EXTERNAL_DIR}/imgui-1.93.0-docking")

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

# FTXUI (terminal UI toolkit). The TUI front-end only: an Android embed builds
# no TUI (design 07), so neither the library nor its options come along.
if(NOT ANDROID)
    add_subdirectory("${EXTERNAL_DIR}/FTXUI-7.0.3"
                     "${CMAKE_BINARY_DIR}/ftxui")
endif()

# libcurl include dir and link target for proJV_lib.
if(WIN32)
    set(CURL_INCLUDE_DIR "${EXTERNAL_DIR}/curl-8.21.0/include")
    set(CURL_LIBRARY libcurl)
elseif(ANDROID)
    # An Android host cross-builds libcurl with its TLS backend (mbedTLS) for
    # each ABI and hands the two values in:
    #   -DCURL_INCLUDE_DIR=<curl>/include -DCURL_LIBRARY=<libcurl.a or a target>
    if(NOT CURL_LIBRARY)
        message(FATAL_ERROR
            "Android build: pass -DCURL_INCLUDE_DIR=... and -DCURL_LIBRARY=... "
            "(a libcurl built for this ABI)")
    endif()
else()
    find_package(CURL REQUIRED)
    set(CURL_INCLUDE_DIR ${CURL_INCLUDE_DIRS})
    set(CURL_LIBRARY ${CURL_LIBRARIES})
endif()

# --- Source lists --------------------------------------------------------
# One file per directory tree under cmake/sources/ (design 11, P3 section 3.4).
# Each list is grouped by the path it lives at, so the file that describes a
# module cannot drift away from the directory the module is.
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/common.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/client.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/core-tool.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/core-context.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/core-agent.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/core-store.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/core-runtime.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/core-mcp.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/view.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/tools.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/platform.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/sdk.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/tui.cmake)
include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/sources/studio.cmake)

# proJV_lib is still exactly one library (design 11, section 3.2): the tree is a
# rule about directories and includes, not a link boundary. Only the assembly
# point (core/runtime/session_runtime_tools.cpp) may include tools/.
set(PROJV_LIB_SOURCES
    ${PROJV_COMMON_SOURCES}
    ${PROJV_CLIENT_SOURCES}
    ${PROJV_CORE_TOOL_SOURCES}
    ${PROJV_CORE_CONTEXT_SOURCES}
    ${PROJV_CORE_AGENT_SOURCES}
    ${PROJV_CORE_STORE_SOURCES}
    ${PROJV_CORE_RUNTIME_SOURCES}
    ${PROJV_CORE_MCP_SOURCES}
    ${PROJV_VIEW_SOURCES}
    ${PROJV_TOOLS_SOURCES}
    ${PROJV_PLATFORM_SOURCES}
    ${PROJV_SDK_SOURCES}
    ${EXTERNAL_DIR}/loguru.cpp
)
# --- Release build: strip debug logs -------------------------------------
# Use generator expression for multi-config generators (MSVC/Xcode).
# $<$<CONFIG:Release>:PROJV_RELEASE> adds the define only for Release config.
add_compile_definitions($<$<CONFIG:Release>:PROJV_RELEASE>)

# --- Static library (proJV_lib) ------------------------------------------
add_library(proJV_lib STATIC ${PROJV_LIB_SOURCES})

# Common includes
target_include_directories(proJV_lib PRIVATE
    ${EXTERNAL_DIR}
    ${SRC_DIR}
    ${CURL_INCLUDE_DIR}
)

# The SDK's public header (projv_harness/include/projv/sdk.h) is the one include that is
# NOT relative to the harness root: an embedder writes `#include <projv/sdk.h>` and installs that
# one directory. PUBLIC so a target that links proJV_lib -- the examples, a future
# projv::sdk consumer -- resolves it without repeating the path.
target_include_directories(proJV_lib PUBLIC
    $<BUILD_INTERFACE:${PROJECT_ROOT}/projv_harness/include>
)

# --- Legacy filesystem: macOS 10.13 / 10.14 (design 07, section 2.4) --------
# std::filesystem arrived natively in macOS 10.15. With PROJV_LEGACY_FS every
# file goes through platform/fs_compat.h, which aliases boost::filesystem in
# place of std::filesystem: the same sources, compiled a second way. Needs
# Boost.Filesystem (a system Boost, or -DBoost_ROOT=...). Off by default, so
# every modern build keeps std::filesystem untouched.
option(PROJV_LEGACY_FS "Use boost::filesystem instead of std::filesystem (macOS 10.13/10.14)" OFF)
if(PROJV_LEGACY_FS)
    find_package(Boost REQUIRED COMPONENTS filesystem)
    target_compile_definitions(proJV_lib PUBLIC PROJV_LEGACY_FS)
    target_include_directories(proJV_lib PRIVATE ${Boost_INCLUDE_DIRS})
    target_link_libraries(proJV_lib PRIVATE Boost::filesystem)
endif()

# --- The SDK's link name ---------------------------------------------------
# `add_subdirectory(projv)` + `target_link_libraries(mine PRIVATE projv::sdk)` is how
# a host embeds the engine (design 01_SDK_FRAMEWORK, E7). The alias points at the SAME
# library the TUI and the studio link -- there is no second copy of the engine and no
# separate "sdk build". v1 is source integration: no ABI promise, no shared object.
add_library(projv::sdk ALIAS proJV_lib)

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

# --- Platform: Android ---------------------------------------------------
elseif(ANDROID)
    # Bionic folds pthread and dl into libc; what an app links in addition is
    # liblog. The C++ runtime comes from the NDK toolchain automatically.
    target_link_libraries(proJV_lib PRIVATE
        ${CURL_LIBRARY}
        SQLiteCpp
        log
    )

# --- Platform: Linux -----------------------------------------------------
else()
    target_link_libraries(proJV_lib PRIVATE
        ${CURL_LIBRARY}
        SQLiteCpp
        pthread
        dl
    )
endif()

# Everything from here down is a host application built around the library:
# the TUI, the studio window, the tests, the demos, the installer and the
# packages. An Android host embeds proJV_lib only (it has its own app), so the
# whole tail is skipped there (design 07, section 3.3).
if(NOT ANDROID)

# --- TUI frontend --------------------------------------------------------
# Only the files that return an ftxui::Element / build a Component are here.
# Everything front-end-neutral (bubble_model, markdown_text, status_line,
# status_bar, approval_logic, slash_menu, theme_colors, theme_manager) is in
# proJV_lib; listing it twice would be a duplicate-symbol link error.
add_executable(proJV_tui ${PROJV_TUI_SOURCES})
target_include_directories(proJV_tui PRIVATE
    ${EXTERNAL_DIR}/FTXUI-7.0.3/include
    ${EXTERNAL_DIR}
    ${SRC_DIR}
    ${APP_DIR}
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

# --- Deploy application/projv_files/ into the build tree ----------------
# The engine reads projv_files/ from {exeDir}. A released package gets it from
# install(); a build tree has to get it too, or a local run has no themes and no
# skills and looks healthy while it is not (design 11, P1). Only the editable
# subtrees are synced -- never config.toml, sessions/ or logs/.
add_custom_command(TARGET proJV_tui POST_BUILD
    COMMAND ${CMAKE_COMMAND}
            -DSRC=${CMAKE_SOURCE_DIR}/application/projv_files
            -DDST=$<TARGET_FILE_DIR:proJV_tui>/projv_files
            -P ${CMAKE_SOURCE_DIR}/cmake/sync_projv_files.cmake
    COMMENT "Syncing projv_files/ -> build tree"
)

# --- Dear ImGui (docking branch), vendored: the studio's only GUI dependency --
# Version + commit are recorded in AGENTS.md's vendored table. Only the core
# library and the two backends each platform needs are compiled; the demo and the
# example backends stay out of the build (they are not shipped).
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
set(STUDIO_BACKEND_SOURCES
    ${IMGUI_DIR}/backends/imgui_impl_opengl3.cpp
)

# The window is one of three hosts. A machine without a window backend (a Linux CI image,
# a server, a headless container) must still be able to build the library, the TUI and the
# tests -- which is what "multi-platform" means for a project whose acceptance is a suite.
option(PROJV_BUILD_STUDIO "Build the ImGui window" ON)
set(PROJV_STUDIO_OK ${PROJV_BUILD_STUDIO})
if(WIN32)
    find_package(OpenGL QUIET)
else()
    # D1: SDL2, because GLFW has no IME support at all. System library, the same
    # treatment libcurl gets on Linux (see docs/en/user-guide/01-install.md).
    # CONFIG mode: SDL2 ships sdl2-config.cmake in libsdl2-dev; CMake itself has
    # no FindSDL2 module, so the explicit form says what is actually looked for.
    find_package(SDL2 CONFIG QUIET)
    find_package(OpenGL QUIET)
    if(NOT SDL2_FOUND)
        set(PROJV_STUDIO_OK OFF)
        message(STATUS "studio: skipped (no SDL2; install libsdl2-dev to build the window)")
    endif()
endif()
if(PROJV_STUDIO_OK AND NOT OPENGL_FOUND AND NOT WIN32)
    set(PROJV_STUDIO_OK OFF)
    message(STATUS "studio: skipped (no OpenGL)")
endif()

if(PROJV_STUDIO_OK)

add_executable(proJV_studio ${PROJV_STUDIO_SOURCES} ${STUDIO_BACKEND_SOURCES})
target_include_directories(proJV_studio PRIVATE
    ${EXTERNAL_DIR}
    ${SRC_DIR}
    ${APP_DIR}
)
target_link_libraries(proJV_studio PRIVATE proJV_lib projv_imgui)

if(WIN32)
    target_link_libraries(proJV_studio PRIVATE OpenGL::GL imm32 dwmapi gdi32 shell32 ole32)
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
    # miniaudio capture (design 06, part 3): ALSA/PulseAudio are opened at run time.
    target_link_libraries(proJV_studio PRIVATE dl pthread m)
    if(TARGET SDL2::SDL2)
        target_link_libraries(proJV_studio PRIVATE SDL2::SDL2)
    else()
        target_include_directories(proJV_studio PRIVATE ${SDL2_INCLUDE_DIRS})
        target_link_libraries(proJV_studio PRIVATE ${SDL2_LIBRARIES})
    endif()
endif()
endif()  # PROJV_STUDIO_OK

# The studio reads the same projv_files/ layout; a build tree has to carry it next
# to BOTH binaries or the two front-ends see different worlds.
if(PROJV_STUDIO_OK)
    add_custom_command(TARGET proJV_studio POST_BUILD
        COMMAND ${CMAKE_COMMAND}
                -DSRC=${CMAKE_SOURCE_DIR}/application/projv_files
                -DDST=$<TARGET_FILE_DIR:proJV_studio>/projv_files
                -P ${CMAKE_SOURCE_DIR}/cmake/sync_projv_files.cmake
        COMMENT "Syncing projv_files/ -> build tree (studio)"
    )
endif()

# --- Tests ---------------------------------------------------------------
option(PROJV_BUILD_TESTS "Build proJV unit tests" ON)
option(PROJV_BUILD_E2E "Build the headless end-to-end harness (dev only)" OFF)
if(PROJV_BUILD_E2E)
    set(E2E_SOURCES
        ${CMAKE_SOURCE_DIR}/tests/e2e/main_e2e.cpp
        ${APP_DIR}/tui/terminal.cpp
        ${APP_DIR}/tui/app_tui.cpp
        ${APP_DIR}/tui/chat_view.cpp
        ${APP_DIR}/tui/diff_view.cpp
        ${APP_DIR}/tui/speaker_colors.cpp
        ${APP_DIR}/tui/markdown_view.cpp
        ${APP_DIR}/tui/todo_view.cpp
        ${APP_DIR}/tui/config_view.cpp
        ${APP_DIR}/tui/mcp_view.cpp
        ${APP_DIR}/tui/theme_map.cpp
        ${APP_DIR}/tui/theme_editor_view.cpp
        ${APP_DIR}/tui/clipboard.cpp
    )
    add_executable(proJV_e2e ${E2E_SOURCES})
    target_include_directories(proJV_e2e PRIVATE
        ${EXTERNAL_DIR}/FTXUI-7.0.3/include
        ${EXTERNAL_DIR}
        ${SRC_DIR}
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

# --- The SDK's demos (design 01_SDK_FRAMEWORK, E7) ------------------------
# `examples/` is for a reader: the smallest program that does the thing, no assertions.
# The ACCEPTANCE is the other half and lives in tests/sdk/ (`ctest -L sdk`), because a
# file that must assert and a file that must be readable are two different files.
option(PROJV_BUILD_EXAMPLES "Build the SDK demos (examples/)" ON)
if(PROJV_BUILD_EXAMPLES)
    add_subdirectory(example)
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
if(PROJV_STUDIO_OK)
    install(TARGETS proJV_tui proJV_studio RUNTIME DESTINATION .)
else()
    install(TARGETS proJV_tui RUNTIME DESTINATION .)
endif()

install(DIRECTORY "${CMAKE_SOURCE_DIR}/application/projv_files/"
        DESTINATION projv_files
        PATTERN "__pycache__" EXCLUDE
        PATTERN "*.pyc" EXCLUDE
        # Never ship secrets or history: these are generated on first launch.
        # CI builds from a clean checkout, but a local `cpack` would otherwise
        # pack the developer's API key and chat sessions.
        PATTERN "config.toml" EXCLUDE
        PATTERN "sessions" EXCLUDE
        PATTERN "prompts" EXCLUDE)

# The example squads and the authoring guide travel inside projv_files/squads/,
# so the install(DIRECTORY projv_files/) above already ships them. A skill is a
# folder; nothing here is compiled in.

install(FILES
        "${CMAKE_SOURCE_DIR}/README.md"
        "${CMAKE_SOURCE_DIR}/README_zh.md"
        "${CMAKE_SOURCE_DIR}/LICENSE"
        DESTINATION .)

# --- The SDK half of the release -----------------------------------------
# A release is an application AND a library: the header and the static library travel with the
# binaries, under sdk/, so a consumer who downloads the archive can also embed the engine.
# sdk/ is deliberately outside the dependency pruning below (which removes include/ and lib/ at
# the root, where the vendored projects put THEIR artifacts).
set_target_properties(proJV_lib PROPERTIES EXPORT_NAME sdk)
install(TARGETS proJV_lib ARCHIVE DESTINATION sdk/lib)
install(FILES "${CMAKE_SOURCE_DIR}/projv_harness/include/projv/sdk.h"
        DESTINATION sdk/include/projv)
install(FILES "${CMAKE_SOURCE_DIR}/cmake/sdk/README.md"
        DESTINATION sdk)
install(FILES "${CMAKE_SOURCE_DIR}/cmake/sdk/projv-config.cmake"
        DESTINATION sdk/lib/cmake/projv)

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

endif()  # NOT ANDROID (TUI, studio, tests, examples, install, CPack)
