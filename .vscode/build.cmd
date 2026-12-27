@echo off
setlocal

set "AXTXT_VSDEVCMD="
for /f "usebackq delims=" %%I in (`call "%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe" -latest -products * -version "[18.0,19.0)" -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -find Common7\Tools\VsDevCmd.bat`) do set "AXTXT_VSDEVCMD=%%I"

if not defined AXTXT_VSDEVCMD (
    echo Visual Studio 2026 with the MSVC x86/x64 Build Tools was not found. 1>&2
    exit /b 1
)

call "%AXTXT_VSDEVCMD%" -no_logo -host_arch=x64 -arch=%1
if errorlevel 1 exit /b %errorlevel%

nmake /nologo ARCH=%1 %2
exit /b %errorlevel%
