@echo off
setlocal DisableDelayedExpansion
cd /d "%SystemRoot%" || exit /b 1
for /L %%i in (1,1,30) do (
    if exist "%~dp0RocketSwap.exe" goto finished
    del /q "%~dp0Uninstall.exe" >nul 2>&1
    if not exist "%~dp0Uninstall.exe" goto finished
    "%SystemRoot%\System32\ping.exe" -n 2 127.0.0.1 >nul
)
:finished
for %%d in ("%~dp0.") do set "folder=%%~nxd"
(
    del /q "%~f0"
    if /i "%folder%"=="RocketSwapApp" rd "%~dp0" 2>nul
)
