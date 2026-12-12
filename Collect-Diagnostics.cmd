@echo off
cd /d "%~dp0"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0Collect-Diagnostics.ps1" %*
set "REPORT_RESULT=%errorlevel%"
pause
exit /b %REPORT_RESULT%
