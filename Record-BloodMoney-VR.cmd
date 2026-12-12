@echo off
cd /d "%~dp0"
powershell -NoProfile -ExecutionPolicy Bypass -File "%~dp0Record-VR.ps1" %*
if errorlevel 1 (
    pause
    exit /b 1
)
