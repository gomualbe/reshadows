@echo off
rem usage: scripts\vsenv.cmd <command...>   runs a command inside the VS x64 dev environment
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
pushd "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer"
for /f "usebackq delims=" %%i in (`.\vswhere.exe -latest -property installationPath`) do set "VSPATH=%%i"
popd
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
%*
