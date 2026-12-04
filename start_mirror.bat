@echo off
setlocal enabledelayedexpansion

title AROKING MIRROR 120 Launcher
echo =====================================================================
echo                AROKING MIRROR 120 LAUNCHER
echo =====================================================================
echo.

set EXE_PATH="%~dp0windows\build\bin\Release\ArokingMirror120.exe"
if not exist %EXE_PATH% (
    set EXE_PATH="%~dp0windows\build\Release\ArokingMirror120.exe"
)
if not exist %EXE_PATH% (
    set EXE_PATH="%~dp0windows\bin\ArokingMirror120.exe"
)

if exist %EXE_PATH% (
    echo Found Native C++ Windows Receiver: %EXE_PATH%
    call "%~dp0windows\src\adb_helper.bat"
) else (
    echo Native C++ executable not yet compiled.
    echo Launching the instant hardware-accelerated receiver...
    echo.
    call "%~dp0launch_instant_receiver.bat"
)
