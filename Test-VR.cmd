@echo off
setlocal
if "%~1"=="" (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-vr.ps1"
) else (
    powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0test-vr.ps1" -Module %*
)
exit /b %errorlevel%
