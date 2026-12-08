@echo off
rem Builds build\dwmapi.dll (the loader proxy) and build\SatisfactoryAccess.dll (the mod).
setlocal
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist build mkdir build
if not exist src\forwards.h (
  powershell -NoProfile -ExecutionPolicy Bypass -File tools\make-forwards.ps1 || exit /b 1
)
cl /nologo /std:c++17 /utf-8 /EHa /O2 /MT /W3 /DUNICODE /D_UNICODE /LD src\mod.cpp src\engine.cpp src\pad.cpp /Fobuild\ /Febuild\SatisfactoryAccess.dll /link user32.lib ole32.lib /IMPLIB:build\SatisfactoryAccess.lib >build\compile.log 2>&1
if errorlevel 1 (type build\compile.log & exit /b 1)
cl /nologo /std:c++17 /utf-8 /EHsc /O2 /MT /W3 /DUNICODE /D_UNICODE /LD src\proxy.cpp /Fobuild\proxy.obj /Febuild\dwmapi.dll /link user32.lib /IMPLIB:build\dwmapi-proxy.lib >build\proxy-compile.log 2>&1
if errorlevel 1 (type build\proxy-compile.log & exit /b 1)
echo Build OK
