# The SDK's examples (design 01_SDK_FRAMEWORK, E7).
#
# Two kinds, on purpose -- they are different jobs and mixing them is why the "10 line
# demo" stopped being 10 lines:
#
#   minimal.cpp          the SHAPE. Ten lines, no assertions, no fixtures: a host reads
#                        this one to see what using the SDK looks like. Built, not run
#                        as a test -- with no key it prints one line and exits 0, which
#                        proves nothing and would only add a green dot.
#   e1_hello … e6_squad  the ACCEPTANCE. Each asserts, prints PASS/FAIL per check and
#                        exits non-zero on failure, so `ctest -L examples` is the whole
#                        verdict and nobody has to read them to know the answer.
#
#   cmake --build build --config Release --target projv_examples
#   build/examples/Release/minimal            # no key, one line
#   build/examples/Release/minimal sk-...     # the same program over real HTTP
#   build/examples/Release/e1_hello           # the four E1 checks
set(PROJV_EXAMPLE_SOURCES
    e1_hello
    e2_stream
    e3_tools
    e3_squad_chain
    e5_daily
    e6_squad
)

# One target per file, because a single broken example must not hide the others in the
# build log; `projv_examples` builds them all.
add_custom_target(projv_examples)

# A squad is a FOLDER (config.json + tools/*.json), so the two squad examples read one
# from data/ instead of carrying a 30-line JSON literal: the file is the documentation.
set(PROJV_EXAMPLE_DATA "${CMAKE_CURRENT_SOURCE_DIR}/data")

foreach(example ${PROJV_EXAMPLE_SOURCES})
    add_executable(${example} ${CMAKE_CURRENT_SOURCE_DIR}/${example}.cpp)
    target_link_libraries(${example} PRIVATE proJV_lib)
    if(WIN32)
        target_compile_definitions(${example} PRIVATE
            UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
    endif()
    if(MSVC)
        target_compile_options(${example} PRIVATE /utf-8)
    endif()
    target_compile_definitions(${example} PRIVATE
        PROJV_EXAMPLE_DATA_DIR="${PROJV_EXAMPLE_DATA}")
    add_dependencies(projv_examples ${example})
    if(PROJV_BUILD_TESTS)
        add_test(NAME ${example} COMMAND ${example})
        set_tests_properties(${example} PROPERTIES LABELS "examples" TIMEOUT 300)
    endif()
endforeach()

# The shape, not a test: see the comment at the top.
add_executable(minimal ${CMAKE_CURRENT_SOURCE_DIR}/minimal.cpp)
target_link_libraries(minimal PRIVATE proJV_lib)
if(WIN32)
    target_compile_definitions(minimal PRIVATE
        UNICODE _UNICODE WIN32_LEAN_AND_MEAN NOMINMAX)
endif()
if(MSVC)
    target_compile_options(minimal PRIVATE /utf-8)
endif()
add_dependencies(projv_examples minimal)
