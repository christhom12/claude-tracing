@echo off
rem Compiles shaders\*.hlsl (Shader Model 5, D3D11) to headers in src\gen with fxc from the Windows SDK.
cd /d "%~dp0"
if not exist src\gen mkdir src\gen
set FXC="C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\fxc.exe" /nologo /O3
%FXC% /T vs_5_0 /E vs_main /Fh src\gen\vs_main.h /Vn g_vs_main shaders\present.hlsl >nul || exit /b 1
%FXC% /T ps_5_0 /E ps_blit /Fh src\gen\ps_blit.h /Vn g_ps_blit shaders\present.hlsl >nul || exit /b 1
%FXC% /T ps_5_0 /E ps_sdr_to_hdr /Fh src\gen\ps_sdr_to_hdr.h /Vn g_ps_sdr_to_hdr shaders\present.hlsl >nul || exit /b 1
%FXC% /T cs_5_0 /E main /Fh src\gen\cs_aces_test.h /Vn g_cs_aces_test shaders\aces_test.hlsl >nul || exit /b 1
echo SHADERS OK
