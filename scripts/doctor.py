#!/usr/bin/env python3
"""doctor -- check the build environment and say what to do about each miss.

This is the one script a newcomer should run first: it looks at what this machine HAS, compares it
with what the build needs, and prints one line per item with the fix. It changes nothing.

    python scripts/doctor.py            # the build environment
    python scripts/doctor.py --tests    # also the things only the test suite needs
"""
import argparse
import os
import platform
import shutil
import subprocess
import sys

OK, MISS, WARN = "OK  ", "MISS", "WARN"


def run(cmd):
    try:
        out = subprocess.run(cmd, capture_output=True, text=True, timeout=30)
        return out.returncode, (out.stdout or "").strip() or (out.stderr or "").strip()
    except (OSError, subprocess.SubprocessError):
        return -1, ""


def first_line(text):
    return text.splitlines()[0].strip() if text else ""


def version_tuple(text):
    digits = []
    for part in text.replace("-", ".").replace("_", ".").split("."):
        part = part.strip()
        if part.isdigit():
            digits.append(int(part))
        elif digits:
            break
    return tuple(digits)


def check_cmake():
    code, out = run(["cmake", "--version"])
    if code != 0:
        return MISS, "cmake not found", "install CMake 3.16+ (winget install Kitware.CMake / apt install cmake)"
    v = version_tuple(first_line(out).replace("cmake version", ""))
    if v < (3, 16):
        return MISS, "cmake %s" % ".".join(map(str, v)), "3.16+ is required"
    return OK, "cmake %s" % ".".join(map(str, v)), ""


def check_compiler():
    for name in ("cl", "g++", "clang++"):
        path = shutil.which(name)
        if path:
            _, out = run([name, "--version"])
            return OK, "%s (%s)" % (name, path), ""
    return MISS, "no C++ compiler on PATH", (
        "Windows: run scripts/clean_and_build.bat, or call vcvarsall.bat x64 first "
        "(a plain prompt has no compiler)")


def check_python(tests_only):
    for name in ("python", "python3", "py"):
        if shutil.which(name):
            v = platform.python_version()
            line = "python %s" % v
            if version_tuple(v) < (3, 8):
                return WARN, line, "3.8+ recommended for the gates and the fake API"
            return OK, line, ""
    return WARN, "python not found", "needed by the test suite and the baseline gate, not by the build"


def check_sdl2():
    if platform.system() != "Linux":
        return OK, "SDL2: bundled (Win32 backend)", ""
    if shutil.which("pkg-config") and run(["pkg-config", "--exists", "sdl2"])[0] == 0:
        return OK, "SDL2 present (the window builds)", ""
    return WARN, "SDL2 missing", "apt install libsdl2-dev, or pass -DPROJV_BUILD_STUDIO=OFF"


def check_curl():
    if platform.system() == "Windows":
        return OK, "libcurl: built from projv_harness/external", ""
    if shutil.which("curl-config") or os.path.exists("/usr/include/curl/curl.h"):
        return OK, "libcurl present (system)", ""
    return MISS, "libcurl development files missing", "apt install libcurl4-openssl-dev"


def check_tree():
    missing = [p for p in ("CMakeLists.txt", "projv_harness", "application", "tests")
               if not os.path.exists(p)]
    if missing:
        return MISS, "not in the repository root (missing %s)" % ", ".join(missing), (
            "run it from the folder that contains CMakeLists.txt")
    return OK, "repository tree looks complete", ""


def main():
    ap = argparse.ArgumentParser(description="check the proJV build environment")
    ap.add_argument("--tests", action="store_true", help="also check what the test suite needs")
    args = ap.parse_args()

    checks = [check_tree(), check_cmake(), check_compiler(), check_curl(), check_sdl2()]
    if args.tests:
        checks.append(check_python(True))

    print("proJV doctor -- %s %s" % (platform.system(), platform.machine()))
    misses = 0
    for state, what, fix in checks:
        print("  %s  %s" % (state, what))
        if fix:
            print("        -> %s" % fix)
        if state == MISS:
            misses += 1
    print()
    if misses:
        print("%d item(s) must be fixed before the build can run." % misses)
        return 1
    print("Ready. Next: scripts/clean_and_build.bat (Windows) or ./scripts/clean_and_build.sh.")
    return 0


if __name__ == "__main__":
    sys.exit(main())
