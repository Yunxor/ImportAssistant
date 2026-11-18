@echo off
setlocal
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0LaunchImportAssistant.ps1" %*
set "LaunchExitCode=%errorlevel%"
if not "%LaunchExitCode%"=="0" pause
exit /b %LaunchExitCode%
