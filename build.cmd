@echo off
rem Builds MarmaladeSkies.dll (32-bit, static CRT) with the newest installed Visual Studio C++ tools.
setlocal EnableDelayedExpansion
set "VS="
set "VSWHERE=%ProgramFiles(x86)%\Microsoft Visual Studio\Installer\vswhere.exe"
for /f "usebackq delims=" %%i in (`"!VSWHERE!" -latest -products * -requires Microsoft.VisualStudio.Component.VC.Tools.x86.x64 -property installationPath`) do set "VS=%%i"
if not defined VS (echo Visual Studio C++ tools not found. & exit /b 1)
call "%VS%\VC\Auxiliary\Build\vcvars32.bat" >nul || exit /b 1
setlocal DisableDelayedExpansion
cd /d "%~dp0" || exit /b 1
if not exist Release mkdir Release || exit /b 1
if /i "%~1"=="multipass" goto multipass
if /i "%~1"=="cost" goto cost
set "OUT=MarmaladeSkies.dll"
if /i "%~1"=="check" set "OUT=Release\MarmaladeSkies.dll"
set "CXX=cl /nologo /O2 /MT /W4 /EHsc /FoRelease\"
%CXX% /LD MarmaladeSkies.cpp audio.cpp /link /OUT:%OUT% opengl32.lib ole32.lib || exit /b 1
echo Built %~dp0%OUT%
if /i not "%~1"=="check" exit /b 0
%CXX% tests\audio_check.cpp /link /OUT:Release\audio_check.exe ole32.lib || exit /b 1
%CXX% tests\gl_smoke.cpp Release\audio.obj /link /OUT:Release\gl_smoke.exe opengl32.lib user32.lib gdi32.lib ole32.lib || exit /b 1
Release\audio_check.exe || exit /b 1
Release\gl_smoke.exe || exit /b 1
exit /b 0

:multipass
if not exist Release\multipass mkdir Release\multipass || exit /b 1
set "CXX=cl /nologo /O2 /MT /W4 /EHsc /FoRelease\multipass\"
%CXX% /LD MarmaladeSkies.cpp audio.cpp /link /OUT:Release\multipass\MarmaladeSkies.dll opengl32.lib ole32.lib || exit /b 1
%CXX% tests\gl_smoke.cpp Release\multipass\audio.obj /link /OUT:Release\multipass\gl_smoke.exe opengl32.lib user32.lib gdi32.lib ole32.lib || exit /b 1
Release\multipass\gl_smoke.exe "%~2" "%~3" || exit /b 1
exit /b 0

:cost
if not exist Release\cost mkdir Release\cost || exit /b 1
cl /nologo /O2 /MT /W4 /EHsc /FoRelease\cost\ tests\sky_cost.cpp audio.cpp /link /OUT:Release\cost\sky_cost.exe opengl32.lib user32.lib gdi32.lib ole32.lib || exit /b 1
Release\cost\sky_cost.exe "%~2" "%~3" || exit /b 1
exit /b 0
