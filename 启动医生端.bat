@echo off
call "%~dp0tools\run_sandbox.bat" doctor
exit /b %errorlevel%
