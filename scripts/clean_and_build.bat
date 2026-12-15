@echo off
chcp 65001 >nul
setlocal

for %%I in ("%~dp0..\build") do set BUILD_DIR=%%~fI
set REPO=%~dp0..
set VCVARS="C:\Program Files (x86)\Microsoft Visual Studio\2019\Community\VC\Auxiliary\Build\vcvarsall.bat"

echo =========================================
echo  proJV - Clean Build + Package
echo =========================================
echo.

where cmake >nul 2>&1
if errorlevel 1 (
    echo [ERROR] CMake not found
    exit /b 1
)

if not exist %VCVARS% (
    echo [ERROR] Visual Studio 2019 not found
    exit /b 1
)

echo [1/5] Loading VS environment...
call %VCVARS% x64 >nul 2>&1

where cl >nul 2>&1
if errorlevel 1 (
    echo [ERROR] MSVC compiler not found
    exit /b 1
)

echo [2/5] Cleaning...
if exist "%BUILD_DIR%" rmdir /s /q "%BUILD_DIR%" 2>nul
mkdir "%BUILD_DIR%" 2>nul

echo [3/5] Configuring...
cd /d "%REPO%"
cmake -S . -B build -G "Visual Studio 16 2019" -A x64
if errorlevel 1 (
    echo [FAIL] Configure failed
    exit /b 1
)

echo [4/5] Building...
cmake --build build --config Release
if errorlevel 1 (
    echo [FAIL] Build failed
    exit /b 1
)

echo [4b/5] Testing...
ctest --test-dir "%BUILD_DIR%" -C Release --output-on-failure
if errorlevel 1 (
    echo [FAIL] Tests failed
    exit /b 1
)

echo [5/5] Packaging (CPack ZIP)...
where cpack >nul 2>&1
if errorlevel 1 (
    echo [FAIL] cpack not found
    exit /b 1
)
cpack --config "%BUILD_DIR%\CPackConfig.cmake" -G ZIP -C Release -B "%BUILD_DIR%\dist"
if errorlevel 1 (
    echo [FAIL] Packaging failed
    exit /b 1
)

echo.
echo Build OK  - Exe:  %BUILD_DIR%\Release\proJV_tui.exe
echo Package  - Zip:  %BUILD_DIR%\dist\proJV-*.zip
echo The zip contains the binaries + a complete projv_files\ (copy both to run).

echo.
echo [6/6] Android library (needs an NDK; skipped without one)...
if defined ANDROID_NDK_HOME goto :do_android
if defined ANDROID_NDK_LATEST_HOME goto :do_android
if defined ANDROID_NDK_ROOT goto :do_android
if exist "%LOCALAPPDATA%\Android\Sdk\ndk" goto :do_android
echo   Skipped: no Android NDK found (set ANDROID_NDK_HOME to include it).
goto :done_android
:do_android
call "%~dp0build_android.bat"
if errorlevel 1 (
    echo [FAIL] Android build failed
    exit /b 1
)
:done_android
endlocal
