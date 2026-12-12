set(PROJV_TUI_SOURCES
    # The speaker accents: a palette table plus the FTXUI wrapper that paints it,
    # which is why the pair lives here and not in view/.
    ${APP_DIR}/tui/speaker_colors.cpp
    ${APP_DIR}/tui/app_tui.cpp
    ${APP_DIR}/tui/chat_view.cpp
    ${APP_DIR}/tui/clipboard.cpp
    ${APP_DIR}/tui/config_view.cpp
    ${APP_DIR}/tui/diff_view.cpp
    ${APP_DIR}/tui/main_tui.cpp
    ${APP_DIR}/tui/markdown_view.cpp
    ${APP_DIR}/tui/mcp_view.cpp
    ${APP_DIR}/tui/terminal.cpp
    ${APP_DIR}/tui/theme_editor_view.cpp
    ${APP_DIR}/tui/theme_map.cpp
    ${APP_DIR}/tui/todo_view.cpp
)
