# sdk -- the embedding surface (design "SDK / HarnessCore", E1-E7).
#
# One module, no second engine: every file here is a mapping (projv::* <-> the
# engine's types), a queue (one turn at a time, http://iprocess_runner.h), or a
# controller (daily). The public header lives outside src/ because it must be
# installable on its own: include/projv/sdk.h includes nothing from this tree.
#
# check_deps' 'sdk' module: it may include common, client, platform and core, exactly
# like view/ and tools/. Nothing includes it back except the front-ends' own entry
# points and the examples.
set(PROJV_SDK_SOURCES
    ${SRC_DIR}/sdk/harness.cpp
    ${SRC_DIR}/sdk/harness_api.cpp
    ${SRC_DIR}/sdk/harness_impl.h
    ${SRC_DIR}/sdk/harness_session.cpp
    ${SRC_DIR}/sdk/harness_state.cpp
    ${SRC_DIR}/sdk/tools.cpp
    ${SRC_DIR}/sdk/squad_sdk.cpp
    ${SRC_DIR}/sdk/daily_scheduler.cpp
)
