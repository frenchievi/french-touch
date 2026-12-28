@echo off
powershell -NoProfile -STA -ExecutionPolicy Bypass -File "%~dp0install.ps1" %*
echo.
pause
