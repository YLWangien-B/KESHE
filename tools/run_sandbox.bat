@echo off
setlocal
rem No argument starts a fresh demo. A role reconnects to the current demo.
set "ROLE=all"
if not "%~1"=="" set "ROLE=%~1"
powershell.exe -NoProfile -ExecutionPolicy Bypass -File "%~dp0start_demo.ps1" -Role "%ROLE%"
set "RESULT=%errorlevel%"
if not "%RESULT%"=="0" pause
exit /b %RESULT%
