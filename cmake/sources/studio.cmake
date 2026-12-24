set(PROJV_STUDIO_SOURCES
    # tui::beepIdle(): the studio makes the TUI's own "a turn ended" sound rather
    # than a second MessageBeep that can drift from it.
    ${APP_DIR}/tui/terminal.cpp
    ${STUDIO_DIR}/design/actions.cpp
    # A published role status as one card: the mapping design 03, section 4.1 needs
    # the supervisor badge to travel through, kept out of the draw path so it is
    # testable.
    ${STUDIO_DIR}/design/agents.cpp
    ${STUDIO_DIR}/design/chrome.cpp
    ${STUDIO_DIR}/design/file_tree.cpp
    ${STUDIO_DIR}/design/fit.cpp
    ${STUDIO_DIR}/design/focus.cpp
    ${STUDIO_DIR}/design/gauges.cpp
    ${STUDIO_DIR}/design/layout.cpp
    ${STUDIO_DIR}/design/open_path.cpp
    ${STUDIO_DIR}/design/path_text.cpp
    ${STUDIO_DIR}/design/text_runs.cpp
    ${STUDIO_DIR}/design/text_select.cpp
    ${STUDIO_DIR}/design/tokens.cpp
    ${STUDIO_DIR}/design/toolbar.cpp
    ${STUDIO_DIR}/design/work_clock.cpp
    ${STUDIO_DIR}/png_writer.cpp
    ${STUDIO_DIR}/studio_app.cpp
    ${STUDIO_DIR}/studio_audio.cpp
    ${STUDIO_DIR}/studio_image.cpp
    ${STUDIO_DIR}/studio_input.cpp
    ${STUDIO_DIR}/studio_leftbar.cpp
    ${STUDIO_DIR}/studio_markdown.cpp
    ${STUDIO_DIR}/studio_modals.cpp
    ${STUDIO_DIR}/studio_paths.cpp
    ${STUDIO_DIR}/squad_ui.cpp
    # The pane manifest (projv_files/studio_state.json) and the sleep rule: plain data
    # and arithmetic, no ImGui, so the unit tests compile it on its own.
    ${STUDIO_DIR}/studio_state.cpp
    ${STUDIO_DIR}/studio_text.cpp
    ${STUDIO_DIR}/studio_theme.cpp
    ${STUDIO_DIR}/studio_ui.cpp
    ${STUDIO_DIR}/ui/ui.cpp
    ${STUDIO_DIR}/wish_glow.cpp
    # The line icons (design 03): one stroke drawing per action, painted from
    # primitives so nothing depends on a glyph being present in a font.
    ${STUDIO_DIR}/ui/icons.cpp
)

# The window itself: the Win32/WGL backend on Windows (the only complete IME
# pipeline), SDL2 everywhere else (GLFW has no IME support at all -- design 08.5 D1).
if(WIN32)
    list(APPEND PROJV_STUDIO_SOURCES
        ${STUDIO_DIR}/main_studio.cpp
        ${SRC_DIR}/platform/desktop/desktop_win.cpp
        ${IMGUI_DIR}/backends/imgui_impl_win32.cpp
    )
else()
    list(APPEND PROJV_STUDIO_SOURCES
        ${STUDIO_DIR}/main_studio_sdl.cpp
        ${SRC_DIR}/platform/desktop/desktop_linux.cpp
        ${IMGUI_DIR}/backends/imgui_impl_sdl2.cpp
    )
endif()
