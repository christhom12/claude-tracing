@echo off
setlocal
call "C:\Program Files\Microsoft Visual Studio\18\Community\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist out\obj mkdir out\obj
set "RS=..\external\reshade"
cl /nologo /std:c++20 /O2 /MT /EHsc /W4 /wd4100 /wd4324 /utf-8 /D_CRT_SECURE_NO_WARNINGS /I "%RS%\include" /I "%RS%\deps\imgui" /I third_party\nrd\include /I third_party\dlss\include /LD src\probe.cpp /Fo:out\obj\ /Fe:out\claudetracingnms0.8.addon64 /link /IMPLIB:out\obj\probe.lib user32.lib || exit /b 1
echo BUILD OK
