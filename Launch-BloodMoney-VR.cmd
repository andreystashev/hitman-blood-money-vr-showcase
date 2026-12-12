@echo off
cd /d "%~dp0"
if exist "LaunchVR.exe" goto launch
if exist "%~dp0dist-vr-main\build-manifest.json" (
    call "%~dp0dist-vr-main\Launch-BloodMoney-VR.cmd" %*
    exit /b
)
if "%~1"=="" if exist "%LOCALAPPDATA%\BloodMoneyVR\BloodMoneyVR.exe" (
    start "" "%LOCALAPPDATA%\BloodMoneyVR\BloodMoneyVR.exe"
    exit /b
)
echo Current test package is missing. Open the checked mod package instead.
pause
exit /b 2
:launch
if "%~1"=="" (
    if exist "%~dp0BloodMoneyVR.exe" (
        start "" "%~dp0BloodMoneyVR.exe"
        exit /b
    )
    echo BloodMoneyVR.exe is missing. Open a complete checked package.
    pause
    exit /b 2
)
LaunchVR.exe %*
set "LAUNCH_RESULT=%errorlevel%"
pause
exit /b %LAUNCH_RESULT%
