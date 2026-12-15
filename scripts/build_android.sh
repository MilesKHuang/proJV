#!/usr/bin/env bash
# proJV -- build proJV_lib for Android with the NDK.
#
#   ./scripts/build_android.sh                      # arm64-v8a + x86_64
#   ABIS="arm64-v8a" ./scripts/build_android.sh
#   PROJV_ANDROID_TLS=1 MBEDTLS_ROOT=/path/to/mbedtls ./scripts/build_android.sh
#
# Needs an NDK (ANDROID_NDK_HOME, ANDROID_NDK_LATEST_HOME or ANDROID_NDK_ROOT);
# ninja is used when it is on PATH (GitHub's ubuntu runners have it), else the
# generator's default. Output: build-android/<abi>/projv/libproJV_lib.a
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_ROOT:-}}}"
if [ -z "${ndk}" ] || [ ! -f "${ndk}/build/cmake/android.toolchain.cmake" ]; then
    echo "[ERROR] Android NDK not found (set ANDROID_NDK_HOME to the NDK folder)"
    exit 1
fi
abis="${ABIS:-arm64-v8a x86_64}"
platform="${ANDROID_PLATFORM:-android-26}"
gen=()
if command -v ninja >/dev/null 2>&1; then gen=(-G Ninja); fi
extra=()
if [ "${PROJV_ANDROID_TLS:-0}" = "1" ]; then
    : "${MBEDTLS_ROOT:?MBEDTLS_ROOT must point at an mbedtls 3.x source tree when PROJV_ANDROID_TLS=1}"
    extra+=(-DPROJV_ANDROID_TLS=ON -DMBEDTLS_ROOT="${MBEDTLS_ROOT}")
fi

for abi in ${abis}; do
    echo "== Android ${abi} (${platform}${PROJV_ANDROID_TLS:+, TLS=mbedtls})"
    cmake -S "${root}/android" -B "${root}/build-android/${abi}" "${gen[@]}" \
        -DCMAKE_TOOLCHAIN_FILE="${ndk}/build/cmake/android.toolchain.cmake" \
        -DANDROID_ABI="${abi}" -DANDROID_PLATFORM="${platform}" \
        -DCMAKE_BUILD_TYPE=Release "${extra[@]}"
    cmake --build "${root}/build-android/${abi}" --parallel "$(nproc 2>/dev/null || echo 4)"
    ls -l "${root}/build-android/${abi}/projv/libproJV_lib.a"
done
echo "Android build OK -> ${root}/build-android/<abi>/projv/libproJV_lib.a"
