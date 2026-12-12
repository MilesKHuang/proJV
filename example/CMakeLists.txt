# The SDK's demos: the smallest program that does the thing.
#
# A demo is for a reader, not for CI. No assertions, no fixtures, no exit-code
# contract: `demo` prints what happened and returns 0. Each one is 5-20 lines and the
# interesting part is a single call -- that is the whole point of the SDK.
#
#   cmake --build build --config Release --target projv_demos
#   build/examples/Release/ask              # no key: the canned answer in demoConfig()
#   build/examples/Release/ask sk-...       # the same program over real HTTP
#
# The ACCEPTANCE (assertions, no key, non-zero exit) lives in tests/sdk/ and runs as
# `ctest -L sdk`: same capabilities, different reader. Keeping the two apart is what
# lets a demo be this small.
# Numbered in reading order: the number is the chapter in examples/README.md.
set(PROJV_DEMO_SOURCES
    01_ask
    02_stream
    03_tool
    04_approve
    05_state
    06_context
    07_sessions
    08_tasks
    09_cancel
    10_squad
    11_daily
)

add_custom_target(projv_demos)
foreach(demo ${PROJV_DEMO_SOURCES})
    add_executable(${demo} ${CMAKE_CURRENT_SOURCE_DIR}/${demo}.cpp)
    target_link_libraries(${demo} PRIVATE proJV_lib)
    if(WIN32)
        target_compile_definitions(${demo} PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
    if(MSVC)
        target_compile_options(${demo} PRIVATE /utf-8)
    endif()
    add_dependencies(projv_demos ${demo})
endforeach()
