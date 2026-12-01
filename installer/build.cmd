@echo off
setlocal
cd /d "%~dp0"
for /f "usebackq tokens=*" %%i in (`"%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "RS_VS=%%i"
if not defined RS_VS (
 echo Install Visual Studio with Desktop development with C++.
 exit /b 1
)
call "%RS_VS%\VC\Auxiliary\Build\vcvars64.bat" >nul
set "RS_CMAKE=%RS_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "RS_NINJA=%RS_VS%\Common7\IDE\CommonExtensions\Microsoft\CMake\Ninja\ninja.exe"
"%RS_CMAKE%" -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_TRY_COMPILE_CONFIGURATION=Release -DCMAKE_MAKE_PROGRAM="%RS_NINJA%"
if errorlevel 1 exit /b 1
"%RS_CMAKE%" --build build
