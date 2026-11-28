@echo off
rem Runs a command inside the Visual Studio x64 developer environment.
rem Usage: scripts\with-msvc.cmd cmake --preset windows-msvc-debug
setlocal

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VSPATH="
if exist "%VSWHERE%" (
    for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSPATH=%%i"
)

if not defined VSPATH (
    echo with-msvc: Visual Studio with the C++ toolset was not found >&2
    exit /b 1
)

rem vcvars64.bat prints spurious stderr on this machine; show it only on failure.
set "VCVARS_LOG=%TEMP%\aurora-vcvars-%RANDOM%%RANDOM%.log"
call "%VSPATH%\VC\Auxiliary\Build\vcvars64.bat" >nul 2>"%VCVARS_LOG%"
if errorlevel 1 (
    type "%VCVARS_LOG%" >&2
    del "%VCVARS_LOG%" >nul 2>&1
    exit /b 1
)
del "%VCVARS_LOG%" >nul 2>&1

%*
