@echo off
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
set "VCVARS="

if exist "%VSWHERE%" (
    for /f "usebackq delims=" %%i in (`"%VSWHERE%" -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do (
        if not defined VCVARS if exist "%%i\VC\Auxiliary\Build\vcvars64.bat" set "VCVARS=%%i\VC\Auxiliary\Build\vcvars64.bat"
    )
)
if not defined VCVARS (
    for /f "delims=" %%i in ('dir /b /s "%ProgramFiles%\Microsoft Visual Studio\*\*\VC\Auxiliary\Build\vcvars64.bat" 2^>nul') do (
        if not defined VCVARS set "VCVARS=%%i"
    )
)
if not defined VCVARS (
    echo vcvars64.bat not found - install Visual Studio with the C++ workload.
    exit /b 1
)
call "%VCVARS%" >nul

cl /nologo /O2 /MT /EHsc /std:c++17 /DUNICODE /D_UNICODE /LD ibm26_cheat.cpp /link /OUT:ibm26_cheat.dll shell32.lib user32.lib
if errorlevel 1 goto fail

cl /nologo /O2 /MT /EHsc /std:c++17 /DUNICODE /D_UNICODE launcher.cpp /link /OUT:IBM26_Cheat.exe /SUBSYSTEM:WINDOWS user32.lib
if errorlevel 1 goto fail

echo BUILD OK
exit /b 0

:fail
echo BUILD FAILED
exit /b 1
