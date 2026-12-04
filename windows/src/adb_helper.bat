@echo off
setlocal enabledelayedexpansion

title AROKING MIRROR 120 - USB Transport Initializer
echo =====================================================================
echo            AROKING MIRROR 120 - ULTRA-LOW LATENCY STREAMING
echo =====================================================================
echo.

echo [1/3] Checking ADB availability...
where adb >nul 2>nul
if %ERRORLEVEL% neq 0 (
    echo [ERROR] 'adb' was not found in your system PATH.
    echo Please install Android Platform Tools or add adb.exe to your PATH.
    echo Default Android Studio path: %LOCALAPPDATA%\Android\Sdk\platform-tools
    pause
    exit /b 1
)

echo [2/3] Checking connected Android devices...
adb devices -l
echo.

echo [3/3] Setting up high-speed USB port forwarding (TCP 7120 -^> 7120)...
adb forward tcp:7120 tcp:7120
if %ERRORLEVEL% neq 0 (
    echo [ERROR] Failed to set up ADB port forwarding!
    echo Please ensure:
    echo  1. Your Redmi Note 14 Pro is connected via USB.
    echo  2. USB Debugging is ENABLED in Developer Options.
    echo  3. You accepted the 'Allow USB Debugging' prompt on the phone.
    pause
    exit /b %ERRORLEVEL%
)

echo [OK] Port forwarding active: localhost:7120 -^> Android:7120
echo.

set EXE_PATH="%~dp0ArokingMirror120.exe"
if not exist %EXE_PATH% (
    set EXE_PATH="%~dp0bin\ArokingMirror120.exe"
)
if not exist %EXE_PATH% (
    set EXE_PATH="%~dp0..\build\bin\Release\ArokingMirror120.exe"
)
if not exist %EXE_PATH% (
    set EXE_PATH="%~dp0..\build\Release\ArokingMirror120.exe"
)

if exist %EXE_PATH% (
    echo Launching Windows Receiver: %EXE_PATH%
    start "" %EXE_PATH%
) else (
    echo [INFO] Port forward is ready.
    echo Receiver executable not found in default paths. Run CMake build or launch ArokingMirror120.exe manually.
)

echo.
echo Setup completed successfully!
pause

