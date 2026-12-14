# The SDK's acceptance: six goal files, one per level of the design.
#
# Not demos. Each one asserts, prints PASS/FAIL per check and exits non-zero on
# failure, and none needs an API key (the in-process fake). `ctest -L sdk` is the
# verdict; `examples/` is the same capabilities written for a reader instead.
#
#   ctest --test-dir build -C Release -L sdk --output-on-failure
#   build/tests/Release/e1_hello           # one goal by hand
#   build/tests/Release/e1_hello sk-...    # and the same goal over real HTTP
set(SDK_TESTS
    e1_hello
    e2_stream
    e3_tools
    e3_squad_chain
    e5_daily
    e6_squad
    queue_goal
    approval_goal
    sessions_goal
    state_goal
    tasks_goal
    context_goal
    cancel_goal
    mcp_row_goal
    tools_goal
    platform_goal
)

# A squad is a folder (config.json + tools/*.json); two goal files read one from here.
set(PROJV_SDK_DATA "${CMAKE_CURRENT_SOURCE_DIR}/data")

foreach(goal ${SDK_TESTS})
    add_executable(${goal} ${CMAKE_CURRENT_SOURCE_DIR}/${goal}.cpp)
    target_include_directories(${goal} PRIVATE ${CMAKE_CURRENT_SOURCE_DIR})
    target_link_libraries(${goal} PRIVATE proJV_lib)
    target_compile_definitions(${goal} PRIVATE
        PROJV_EXAMPLE_DATA_DIR="${PROJV_SDK_DATA}")
    if(WIN32)
        target_compile_definitions(${goal} PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
    if(MSVC)
        target_compile_options(${goal} PRIVATE /utf-8)
    endif()
    add_test(NAME ${goal} COMMAND ${goal})
    set_tests_properties(${goal} PROPERTIES LABELS "sdk" TIMEOUT 300)
endforeach()
