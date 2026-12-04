@echo off
setlocal enabledelayedexpansion

title AROKING MIRROR 120 - Android APK Builder
echo =====================================================================
echo            AROKING MIRROR 120 - ANDROID APK BUILDER
echo =====================================================================
echo.

if exist "C:\Users\AROKING\.jdks\jbr-21.0.11" (
    set "JAVA_HOME=C:\Users\AROKING\.jdks\jbr-21.0.11"
) else if exist "%ProgramFiles%\Android\Android Studio\jbr" (
    set "JAVA_HOME=%ProgramFiles%\Android\Android Studio\jbr"
)

echo Using JAVA_HOME: %JAVA_HOME%
echo.

cd /d "%~dp0android"
call gradlew.bat assembleDebug

if %ERRORLEVEL% equ 0 (
    echo.
    echo =====================================================================
    echo [SUCCESS] APK built successfully!
    echo Output location:
    echo   %~dp0android\app\build\outputs\apk\debug\app-debug.apk
    echo.
    echo To install on your Redmi Note 14 Pro directly:
    echo   adb install -r "%~dp0android\app\build\outputs\apk\debug\app-debug.apk"
    echo =====================================================================
) else (
    echo.
    echo [ERROR] Build failed. Please check Gradle output above.
)

pause

