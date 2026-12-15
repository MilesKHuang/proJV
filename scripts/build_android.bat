@echo off
chcp 65001 >nul
setlocal

rem proJV -- build proJV_lib for Android with the NDK (Windows host).
rem
rem   scripts\build_android.bat                  android-26, arm64-v8a + x86_64
rem   set ABIS=arm64-v8a & scripts\build_android.bat
rem
rem NDK: ANDROID_NDK_HOME / ANDROID_NDK_LATEST_HOME / ANDROID_NDK_ROOT, else the
rem      newest %LOCALAPPDATA%\Android\Sdk\ndk\* . CMake/Ninja: the SDK's own
rem      cmake\3.22.1\bin if present, else whatever is on PATH.
rem Output: build-android\<abi>\projv\libproJV_lib.a

for %%I in ("%~dp0..") do set REPO=%%~fI

set NDK=
if defined ANDROID_NDK_HOME set "NDK=%ANDROID_NDK_HOME%"
if not defined NDK if defined ANDROID_NDK_LATEST_HOME set "NDK=%ANDROID_NDK_LATEST_HOME%"
if not defined NDK if defined ANDROID_NDK_ROOT set "NDK=%ANDROID_NDK_ROOT%"
if not defined NDK if exist "%LOCALAPPDATA%\Android\Sdk\ndk" (
    for /f "delims=" %%D in ('dir /b /ad /o-n "%LOCALAPPDATA%\Android\Sdk\ndk" 2^>nul') do (
        if not defined NDK set "NDK=%LOCALAPPDATA%\Android\Sdk\ndk\%%D"
    )
)
if not defined NDK (
    echo [ERROR] Android NDK not found ^(set ANDROID_NDK_HOME^)
    exit /b 1
)
if not exist "%NDK%\build\cmake\android.toolchain.cmake" (
    echo [ERROR] not an NDK folder: %NDK%
    exit /b 1
)

set CMAKE=cmake
set NINJA=ninja
if exist "%LOCALAPPDATA%\Android\Sdk\cmake\3.22.1\bin\cmake.exe" set "CMAKE=%LOCALAPPDATA%\Android\Sdk\cmake\3.22.1\bin\cmake.exe"
if exist "%LOCALAPPDATA%\Android\Sdk\cmake\3.22.1\bin\ninja.exe" set "NINJA=%LOCALAPPDATA%\Android\Sdk\cmake\3.22.1\bin\ninja.exe"

set ABIS=%ABIS%
if not defined ABIS set ABIS=arm64-v8a x86_64
set PLATFORM=%ANDROID_PLATFORM%
if not defined PLATFORM set PLATFORM=android-26
set TLSFLAGS=
if "%PROJV_ANDROID_TLS%"=="1" set TLSFLAGS=-DPROJV_ANDROID_TLS=ON -DMBEDTLS_ROOT=%MBEDTLS_ROOT%

for %%A in (%ABIS%) do (
    echo == Android %%A ^(%PLATFORM%^)
    "%CMAKE%" -S "%REPO%\android" -B "%REPO%\build-android\%%A" -G Ninja ^
        -DCMAKE_TOOLCHAIN_FILE="%NDK%\build\cmake\android.toolchain.cmake" ^
        -DANDROID_ABI=%%A -DANDROID_PLATFORM=%PLATFORM% ^
        -DCMAKE_BUILD_TYPE=Release -DCMAKE_MAKE_PROGRAM="%NINJA%" %TLSFLAGS%
    if errorlevel 1 exit /b 1
    "%CMAKE%" --build "%REPO%\build-android\%%A" --parallel
    if errorlevel 1 exit /b 1
    if not exist "%REPO%\build-android\%%A\projv\libproJV_lib.a" (
        echo [ERROR] libproJV_lib.a missing for %%A
        exit /b 1
    )
    echo    -^> %REPO%\build-android\%%A\projv\libproJV_lib.a
)
echo Android build OK.
endlocal
