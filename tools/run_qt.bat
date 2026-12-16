@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
rem Usage: tools\run_qt.bat [admin|doctor|patient] [--single|--shared|--shots] ["directory"]
set "ROLE=patient"
if /I "%~1"=="admin" (
    set "ROLE=admin"
    shift
) else if /I "%~1"=="doctor" (
    set "ROLE=doctor"
    shift
) else if /I "%~1"=="patient" (
    shift
)
if not exist "build\%ROLE%.exe" (
    call "tools\build_qt.bat" || exit /b 1
)
set "PATH=D:\Qt\6.8.3\msvc2022_64\bin;%PATH%"
"build\%ROLE%.exe" %1 %2 %3
exit /b %errorlevel%
