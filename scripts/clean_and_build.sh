#!/usr/bin/env bash
# proJV -- clean build + package, the sibling of clean_and_build.bat.
#
#   ./clean_and_build.sh                 # Release, then a CPack ZIP
#   CMAKE_BUILD_TYPE=Debug ./clean_and_build.sh
#   ./clean_and_build.sh --no-package    # build only
#
# Same five steps as the .bat so the two platforms produce the same two artifacts: the
# binary and a package that contains a complete projv_files (both are needed to run).
# Step 6 is Android: scripts/build_android.sh builds proJV_lib for arm64-v8a and
# x86_64 when an NDK is present (ANDROID_NDK_HOME) and is skipped otherwise.
set -euo pipefail

root="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
build="${root}/build"
type="${CMAKE_BUILD_TYPE:-Release}"
package=1
for arg in "$@"; do
    case "$arg" in
    --no-package) package=0 ;;
    esac
done

echo "========================================="
echo " proJV - Clean Build + Package (${type})"
echo "========================================="
echo

command -v cmake >/dev/null || { echo "[ERROR] CMake not found"; exit 1; }

echo "[1/5] Cleaning..."
rm -rf "${build}"
mkdir -p "${build}"

echo "[2/5] Configuring..."
cmake -S "${root}" -B "${build}" -DCMAKE_BUILD_TYPE="${type}"

echo "[3/5] Building..."
cmake --build "${build}" --config "${type}" --parallel "$(nproc 2>/dev/null || echo 4)"

echo "[4/5] Verifying..."
ctest --test-dir "${build}" -C "${type}" --output-on-failure

echo "[5/5] Packaging (CPack ZIP)..."
if [ "${package}" -eq 1 ]; then
    command -v cpack >/dev/null || { echo "[FAIL] cpack not found"; exit 1; }
    (cd "${build}" && cpack -G ZIP -C "${type}")
    echo "Package - Zip: ${build}/proJV_v*_linux64.zip"
else
    echo "Skipped (--no-package)."
fi

echo
echo "[6/6] Android library (NDK, optional)..."
ndk="${ANDROID_NDK_HOME:-${ANDROID_NDK_LATEST_HOME:-${ANDROID_NDK_ROOT:-}}}"
if [ -n "${ndk}" ]; then
    bash "${root}/scripts/build_android.sh"
else
    echo "Skipped: no Android NDK (set ANDROID_NDK_HOME to include it)."
fi

echo
echo "Build OK - Exe: ${build}/proJV_tui"
