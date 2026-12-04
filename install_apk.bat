@echo off
setlocal

title AROKING MIRROR 120 - One-Click APK Installer
echo =====================================================================
echo          AROKING MIRROR 120 - ONE-CLICK APK INSTALLER
echo =====================================================================
echo.

set ADB_EXE=adb
where adb >nul 2>nul
if %ERRORLEVEL% neq 0 (
    if exist "C:\Users\AROKING\Downloads\platform-tools\adb.exe" (
        set "ADB_EXE=C:\Users\AROKING\Downloads\platform-tools\adb.exe"
    ) else if exist "%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe" (
        set "ADB_EXE=%LOCALAPPDATA%\Android\Sdk\platform-tools\adb.exe"
    ) else (
        echo [ERROR] adb.exe was not found. Please connect your phone with USB debugging.
        pause
        exit /b 1
    )
)

echo Checking for connected Android device (Redmi Note 14 Pro)...
"%ADB_EXE%" devices
echo.

set APK_PATH=%~dp0android\app\build\outputs\apk\debug\app-debug.apk
if not exist "%APK_PATH%" (
    echo [ERROR] APK not found at %APK_PATH%
    echo Building APK now...
    call "%~dp0build_apk.bat"
)

if exist "%APK_PATH%" (
    echo Installing %APK_PATH% onto your device...
    "%ADB_EXE%" install -r -d "%APK_PATH%"
    if %ERRORLEVEL% equ 0 (
        echo.
        echo [SUCCESS] AROKING MIRROR 120 installed successfully on your phone!
        echo.
        echo Granting optional permissions for ultra-low latency capture:
        "%ADB_EXE%" shell pm grant com.aroking.mirror android.permission.POST_NOTIFICATIONS 2>nul
        "%ADB_EXE%" shell pm grant com.aroking.mirror android.permission.RECORD_AUDIO 2>nul
        echo [OK] Permissions configured.
        echo.
        echo Launching app on your phone...
        "%ADB_EXE%" shell am start -n com.aroking.mirror/.MainActivity
        echo [OK] App launched!
    ) else (
        echo.
        echo [ERROR] Installation failed. Make sure USB Debugging is ON and 'Install via USB' is enabled in MIUI/HyperOS Developer Options.
    )
)

pause

