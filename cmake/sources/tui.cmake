set(PROJV_TUI_SOURCES
    # The speaker accents: a palette table plus the FTXUI wrapper that paints it,
    # which is why the pair lives here and not in view/.
    ${SRC_DIR}/tui/speaker_colors.cpp
    ${SRC_DIR}/tui/app_tui.cpp
    ${SRC_DIR}/tui/chat_view.cpp
    ${SRC_DIR}/tui/clipboard.cpp
    ${SRC_DIR}/tui/config_view.cpp
    ${SRC_DIR}/tui/diff_view.cpp
    ${SRC_DIR}/tui/main_tui.cpp
    ${SRC_DIR}/tui/markdown_view.cpp
    ${SRC_DIR}/tui/mcp_view.cpp
    ${SRC_DIR}/tui/terminal.cpp
    ${SRC_DIR}/tui/theme_editor_view.cpp
    ${SRC_DIR}/tui/theme_map.cpp
    ${SRC_DIR}/tui/todo_view.cpp
)
