@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
rem Default: use local data. clean: NEW isolated demo, never remove current state.
rem prepare: isolated test fixtures. prepare-clock: isolated demo with a clock.
if not exist build mkdir build
set "DATASET=data"
if /I "%~1"=="prepare-clock" goto fresh
if /I "%~1"=="prepare" goto fresh
if /I "%~1"=="clean" goto sandbox
if not "%~1"=="" exit /b 1
goto launch

:sandbox
call "%~dp0run_sandbox.bat"
exit /b %errorlevel%

:fresh
set "DATASET=build\demo-%RANDOM%-%RANDOM%"
if exist "%DATASET%" goto fresh
mkdir "%DATASET%" 2>nul || (
    if exist "%DATASET%" goto fresh
    exit /b 1
)
for %%F in (depts doctors layout patients schedules symptoms) do (
    copy /b "_test\data\%%F.txt" "%DATASET%\%%F.txt" >nul || exit /b 1
)
echo %DATASET%
if /I "%~1"=="prepare" exit /b 0
> "%DATASET%\.hospital-demo" echo hospital-demo-v1
if errorlevel 1 exit /b 1
exit /b 0

:launch
if not exist "build\patient.exe" goto compile
if not exist "build\doctor.exe" goto compile
if exist "build\admin.exe" goto ready
:compile
call "tools\build_qt.bat" || exit /b 1
:ready
set "PATH=D:\Qt\6.8.3\msvc2022_64\bin;%PATH%"
echo [demo] Shared directory: %DATASET%
start "Hospital - admin" "build\admin.exe" --shared "%DATASET%"
start "Hospital - doctor" "build\doctor.exe" --shared "%DATASET%"
start "Hospital - patient 1" "build\patient.exe" --shared "%DATASET%"
start "Hospital - patient 2" "build\patient.exe" --shared "%DATASET%"
exit /b 0
