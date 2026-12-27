@echo off
setlocal DisableDelayedExpansion
cd /d "%SystemRoot%" || exit /b 1
for /L %%i in (1,1,120) do (
    for %%f in ("%~dp0runtime-*.tmp") do if not exist "%%~ff\" del /q "%%~ff" >nul 2>&1
    if not exist "%~dp0runtime-*.tmp" goto finished
    "%SystemRoot%\System32\ping.exe" -n 2 127.0.0.1 >nul
)
:finished
(
    del /q "%~f0"
    rd "%~dp0" 2>nul
)
