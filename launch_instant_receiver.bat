@echo off
setlocal enabledelayedexpansion

title AROKING MIRROR 120 - Instant Receiver (Zero-Compile)
echo =====================================================================
echo         AROKING MIRROR 120 - INSTANT ZERO-COMPILE RECEIVER
echo =====================================================================
echo.

set ADB_EXE=adb
where adb >nul 2>nul
if %ERRORLEVEL% neq 0 (
    if exist "C:\Users\AROKING\Downloads\platform-tools\adb.exe" (
        set "ADB_EXE=C:\Users\AROKING\Downloads\platform-tools\adb.exe"
    ) else if exist "%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe" (
        set "ADB_EXE=%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe"
    )
)

echo [1/2] Setting up ADB port forward: tcp:7120 -> tcp:7120...
"%ADB_EXE%" forward tcp:7120 tcp:7120
if %ERRORLEVEL% equ 0 (
    echo [OK] USB port forward established!
) else (
    echo [WARNING] ADB forward failed. Ensure USB debugging is ON on your Redmi Note 14 Pro.
)

echo.
echo [2/2] Starting Hardware-Accelerated Receiver...
cd /d "%~dp0windows\instant_receiver"
node server.js

pause

