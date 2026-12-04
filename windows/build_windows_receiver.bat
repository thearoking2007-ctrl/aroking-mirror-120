@echo off
setlocal enabledelayedexpansion

title AROKING MIRROR 120 - Windows Receiver Builder
echo =====================================================================
echo           AROKING MIRROR 120 - WINDOWS RECEIVER BUILDER
echo =====================================================================
echo.

where cmake >nul 2>nul
if %ERRORLEVEL% neq 0 (
    echo [ERROR] 'cmake' command not found in PATH.
    echo Please install CMake (https://cmake.org/download/) or
    echo install "C++ CMake tools for Windows" via Visual Studio Installer.
    echo.
    echo If Visual Studio 2022 is already installed, open Developer Command
    echo Prompt for VS 2022 and run this script again.
    pause
    exit /b 1
)

set BUILD_DIR=%~dp0build
if not exist "%BUILD_DIR%" mkdir "%BUILD_DIR%"

cd /d "%BUILD_DIR%"
echo Configuring CMake (x64 Release)...
cmake .. -G "Visual Studio 17 2022" -A x64

if %ERRORLEVEL% neq 0 (
    echo CMake generation failed with Visual Studio 17 2022. Trying default generator...
    cmake ..
)

echo.
echo Building ArokingMirror120.exe (Release)...
cmake --build . --config Release

if %ERRORLEVEL% equ 0 (
    echo.
    echo =====================================================================
    echo [SUCCESS] Windows Receiver built successfully!
    echo Executable location:
    echo   %BUILD_DIR%\bin\Release\ArokingMirror120.exe
    echo   or %BUILD_DIR%\Release\ArokingMirror120.exe
    echo.
    echo You can start screen mirroring by running:
    echo   %~dp0..\start_mirror.bat
    echo =====================================================================
) else (
    echo.
    echo [ERROR] Compilation failed. Please check build errors above.
)

pause

