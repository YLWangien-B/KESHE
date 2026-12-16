@echo off
setlocal
cd /d "%~dp0.." || exit /b 1
call tools\build.bat test || exit /b 1
call tools\build.bat || exit /b 1
call tools\check.bat || exit /b 1
set "PS=powershell.exe"
where pwsh.exe >nul 2>&1 && set "PS=pwsh.exe"
"%PS%" -NoProfile -NonInteractive -File tools\check_shared.ps1 || exit /b 1
call tools\build_qt.bat test || exit /b 1
echo [PASS] All service, console, shared and Qt checks passed.
exit /b 0
