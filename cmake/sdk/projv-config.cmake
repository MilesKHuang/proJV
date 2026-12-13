# A minimal package config for the shipped library: enough for
#   find_package(projv REQUIRED)            # -Dprojv_DIR=<release>/sdk/lib/cmake/projv
#   target_link_libraries(app PRIVATE projv::sdk)
#
# It is written by hand rather than exported from the build because the dependencies are not
# exported with us (curl is the system's on Linux and a vendored static lib on Windows, and
# SQLite is compiled in). The link lines are documented in ../README.md.
get_filename_component(_projv_prefix "${CMAKE_CURRENT_LIST_DIR}/../.." ABSOLUTE)

add_library(projv::sdk STATIC IMPORTED)

if(WIN32)
    set(_projv_lib "${_projv_prefix}/lib/proJV_lib.lib")
    set(_projv_extra
        libcurl.lib crypt32 ole32 shell32 comctl32 comdlg32 gdi32 user32
        dbghelp advapi32 pdh psapi)
else()
    set(_projv_lib "${_projv_prefix}/lib/libprojv_lib.a")
    set(_projv_extra curl pthread dl)
endif()

if(NOT EXISTS "${_projv_lib}")
    set(projv_FOUND FALSE)
    set(projv_NOT_FOUND_MESSAGE "projv: library not found at ${_projv_lib}")
    return()
endif()

set_target_properties(projv::sdk PROPERTIES
    IMPORTED_LOCATION "${_projv_lib}"
    INTERFACE_INCLUDE_DIRECTORIES "${_projv_prefix}/include"
    INTERFACE_LINK_LIBRARIES "${_projv_extra}")

if(NOT TARGET proJV_lib)
    add_library(proJV_lib ALIAS projv::sdk)   # the name the in-tree build uses
endif()

set(projv_FOUND TRUE)
