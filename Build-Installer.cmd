@echo off
setlocal
if "%~1"=="" (
    powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0build-installer.ps1" -Interactive
) else (
    powershell.exe -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0build-installer.ps1" %*
)
set "BUILD_RESULT=%errorlevel%"
echo.
pause
exit /b %BUILD_RESULT%
