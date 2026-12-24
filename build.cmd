@echo off
setlocal
cd /d "%~dp0"

set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
if not exist "%VSWHERE%" (
  echo Cannot find vswhere.exe. Please install Visual Studio Build Tools.
  exit /b 1
)

for /f "usebackq tokens=*" %%i in (`"%VSWHERE%" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VSDIR=%%i"
if "%VSDIR%"=="" (
  echo Cannot find Visual Studio C++ x64 build tools.
  exit /b 1
)

call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul
if errorlevel 1 (
  echo Failed to initialize vcvars64.bat
  exit /b 1
)

rc /nologo app.rc
if errorlevel 1 exit /b 1

cl /nologo /O2 /W4 /utf-8 /DUNICODE /D_UNICODE AppleMusicTrayLite.c app.res /Fe:AppleMusicTrayLite.exe ^
   /link /SUBSYSTEM:WINDOWS /MACHINE:X64 user32.lib shell32.lib advapi32.lib kernel32.lib ole32.lib dwmapi.lib gdi32.lib gdiplus.lib
if errorlevel 1 exit /b 1

del /q AppleMusicTrayLite.obj app.res >nul 2>nul
echo Built AppleMusicTrayLite.exe successfully!
