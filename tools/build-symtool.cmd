@echo off
setlocal
set "PATH=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer;%PATH%"
call "C:\Program Files (x86)\Microsoft Visual Studio\2022\BuildTools\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist ..\build mkdir ..\build
cl /nologo /std:c++17 /utf-8 /EHsc /O2 /DUNICODE /D_UNICODE symtool.cpp /Fo..\build\symtool.obj /Fe..\build\symtool.exe /link dbghelp.lib psapi.lib
