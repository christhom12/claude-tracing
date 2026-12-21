@echo off
rem Builds the add-on for 32-bit games (.addon32) and 64-bit games (.addon64) from the same source,
rem then copies the 32-bit one into Far Cry 3's bin folder (the game must be closed).
setlocal
cd /d "%~dp0"
call "%~dp0build_shaders.bat" || exit /b 1
if not exist out\obj32 mkdir out\obj32
if not exist out\obj64 mkdir out\obj64
call :build x86 32 || exit /b 1
call :build x64 64 || exit /b 1
set "FC3=C:\Program Files (x86)\Steam\steamapps\common\Far Cry 3\bin"
if exist "%FC3%" copy /y out\claudetracingdx11-0.1.addon32 "%FC3%\" >nul || (echo COPY TO FAR CRY 3 FAILED: is the game running? & exit /b 1)
echo BUILD OK
exit /b 0

:build
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvarsall.bat" %1 >nul || exit /b 1
set "RS=..\external\reshade"
cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /wd4100 /wd4324 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I "%RS%\include" /I "%RS%\deps\imgui" /I src /LD src\main.cpp /Fo:out\obj%2\ /Fe:out\claudetracingdx11-0.1.addon%2 /link /IMPLIB:out\obj%2\main.lib user32.lib d3d11.lib dxgi.lib psapi.lib || exit /b 1
endlocal
exit /b 0
