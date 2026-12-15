@echo off
rem Each run starts a separate demo from the six tracked text fixtures.
call "%~dp0run_demo.bat" clean
if errorlevel 1 pause
