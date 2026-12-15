# proJV -- Android embed build (design 07 section 3.3, C1).
#
# The Android sibling of "cmake -S . -B build": for Android the engine offers ONE
# target, proJV_lib (no TUI, no studio, no tests -- the host app is its own
# project). Three things the desktop root CMakeLists gets for free on other
# platforms are arranged here:
#   * the NDK toolchain: pass -DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake
#     with -DANDROID_ABI=<abi> and -DANDROID_PLATFORM=android-26;
#   * SQLiteCpp: the root CMakeLists builds the vendored copy;
#   * libcurl for this ABI: built here from the vendored copy. TLS is OFF by
#     default -- the library then speaks HTTP only, which is all a compile/link
#     check needs. An HTTPS host passes
#       -DPROJV_ANDROID_TLS=ON -DMBEDTLS_ROOT=<mbedtls 3.x source>
#     and curl is built with CURL_USE_MBEDTLS (the NDK ships no OpenSSL).
#
# Output: <build>/projv/libproJV_lib.a
#
#   cmake -S android -B build-android/arm64-v8a -G Ninja \
#     -DCMAKE_TOOLCHAIN_FILE=$ANDROID_NDK/build/cmake/android.toolchain.cmake \
#     -DANDROID_ABI=arm64-v8a -DANDROID_PLATFORM=android-26 \
#     -DCMAKE_BUILD_TYPE=Release
#   cmake --build build-android/arm64-v8a
cmake_minimum_required(VERSION 3.22)
project(projv_android_lib LANGUAGES C CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

if(NOT ANDROID)
    message(FATAL_ERROR
        "android/: configure this with the NDK toolchain file: "
        "-DCMAKE_TOOLCHAIN_FILE=<ndk>/build/cmake/android.toolchain.cmake")
endif()

get_filename_component(PROJV_ROOT "${CMAKE_CURRENT_LIST_DIR}/.." ABSOLUTE)
set(CURL_ROOT "${PROJV_ROOT}/projv_harness/external/curl-8.21.0")

# --- libcurl for this ABI ---------------------------------------------------
set(BUILD_CURL_EXE OFF CACHE BOOL "" FORCE)
set(BUILD_SHARED_LIBS OFF CACHE BOOL "" FORCE)
set(BUILD_TESTING OFF CACHE BOOL "" FORCE)
foreach(_p LDAP LDAPS RTSP POP3 IMAP SMTP GOPHER MQTT DICT TFTP TELNET FILE FTP SMB WEBSOCKETS)
    set(CURL_DISABLE_${_p} ON CACHE BOOL "" FORCE)
endforeach()
set(CURL_USE_LIBPSL OFF CACHE BOOL "" FORCE)
set(USE_LIBIDN2 OFF CACHE BOOL "" FORCE)
set(USE_NGHTTP2 OFF CACHE BOOL "" FORCE)
set(CURL_ZLIB OFF CACHE BOOL "" FORCE)
set(CURL_BROTLI OFF CACHE BOOL "" FORCE)
set(CURL_ZSTD OFF CACHE BOOL "" FORCE)

option(PROJV_ANDROID_TLS "Build libcurl with mbedTLS (needs -DMBEDTLS_ROOT=...)" OFF)
if(PROJV_ANDROID_TLS)
    if(NOT MBEDTLS_ROOT OR NOT EXISTS "${MBEDTLS_ROOT}/include/mbedtls/ssl.h")
        message(FATAL_ERROR "PROJV_ANDROID_TLS=ON needs -DMBEDTLS_ROOT=<mbedtls 3.x source tree>")
    endif()
    set(ENABLE_TESTING OFF CACHE BOOL "" FORCE)
    set(ENABLE_PROGRAMS OFF CACHE BOOL "" FORCE)
    set(MBEDTLS_FATAL_WARNINGS OFF CACHE BOOL "" FORCE)
    add_subdirectory("${MBEDTLS_ROOT}" mbedtls EXCLUDE_FROM_ALL)
    set(CURL_USE_MBEDTLS ON CACHE BOOL "" FORCE)
    set(MBEDTLS_INCLUDE_DIR "${MBEDTLS_ROOT}/include" CACHE PATH "" FORCE)
    set(MBEDTLS_LIBRARY mbedtls CACHE STRING "" FORCE)
    set(MBEDX509_LIBRARY mbedx509 CACHE STRING "" FORCE)
    set(MBEDCRYPTO_LIBRARY mbedcrypto CACHE STRING "" FORCE)
else()
    set(CURL_USE_OPENSSL OFF CACHE BOOL "" FORCE)
endif()
add_subdirectory("${CURL_ROOT}" curl EXCLUDE_FROM_ALL)

# --- proJV_lib ----------------------------------------------------------------
# The root CMakeLists takes curl from these two variables on Android.
set(CURL_INCLUDE_DIR "${CURL_ROOT}/include")
set(CURL_LIBRARY libcurl)
add_subdirectory("${PROJV_ROOT}" projv)
