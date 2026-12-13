# platform -- process control, machine sampling, the desktop and the app shell.
#
# The two operating systems differ in exactly one place, and this is it: the four
# *_win.cpp / *_linux.cpp pairs are chosen here, so no other file has to know which
# platform it is being built for (design 11, P2/P3).
#
# desktop_*.cpp is NOT here: it is compiled into the studio only, and listing it in
# proJV_lib as well would be a duplicate symbol.
set(PROJV_PLATFORM_SOURCES
    ${SRC_DIR}/platform/app/cli_args.cpp
    ${SRC_DIR}/platform/app/cli_args.h
    ${SRC_DIR}/platform/app/install_shim.cpp
    ${SRC_DIR}/platform/app/install_shim.h
    ${SRC_DIR}/platform/app/log_files.cpp
    ${SRC_DIR}/platform/app/log_files.h
    ${SRC_DIR}/platform/app/paths.cpp
    ${SRC_DIR}/platform/app/paths.h
    ${SRC_DIR}/platform/app/terminal_status.cpp
    ${SRC_DIR}/platform/app/terminal_status.h
    ${SRC_DIR}/platform/process/iprocess_runner.h
    ${SRC_DIR}/platform/process/isystem_util.cpp
    ${SRC_DIR}/platform/process/isystem_util.h
    ${SRC_DIR}/platform/system/isystem_stats.h
    ${SRC_DIR}/platform/system/system_stats.cpp
)

if(WIN32)
    list(APPEND PROJV_PLATFORM_SOURCES
        ${SRC_DIR}/platform/process/process_runner_win.cpp
        ${SRC_DIR}/platform/process/system_util_win.cpp
        ${SRC_DIR}/platform/system/system_stats_win.cpp
    )
else()
    list(APPEND PROJV_PLATFORM_SOURCES
        ${SRC_DIR}/platform/process/process_runner_linux.cpp
        ${SRC_DIR}/platform/process/system_util_linux.cpp
        ${SRC_DIR}/platform/system/system_stats_linux.cpp
    )
endif()
