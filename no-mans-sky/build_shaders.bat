@echo off
rem Compiles shaders\*.hlsl to SPIR-V headers in src\gen. Needs third_party\dxc (DXC 1.10.2611, github.com/microsoft/DirectXShaderCompiler).
cd /d "%~dp0"
set DXC=third_party\dxc\bin\x64\dxc.exe -nologo -spirv -fspv-target-env=vulkan1.2 -T cs_6_6 -E main -O3
%DXC% -Fh src\gen\rt_test_spv.h -Vn spv_rt_test shaders\rt_test.hlsl || exit /b 1
for %%s in (omm water origin inst skin trace temporal blur) do %DXC% -Fh src\gen\%%s_spv.h -Vn spv_%%s shaders\%%s.hlsl || exit /b 1
%DXC% -DAO -Fh src\gen\apply_ao_spv.h -Vn spv_apply_ao shaders\apply.hlsl || exit /b 1
%DXC% -DSUN -Fh src\gen\apply_sun_spv.h -Vn spv_apply_sun shaders\apply.hlsl || exit /b 1
for %%s in (KEEP TRACE APPLY) do %DXC% -D%%s -Fh src\gen\lamp_%%s_spv.h -Vn spv_lamp_%%s shaders\lamps.hlsl || exit /b 1
for %%s in (MARCH TEMPORAL BLUR APPLY) do %DXC% -D%%s -Fh src\gen\vol_%%s_spv.h -Vn spv_vol_%%s shaders\vol.hlsl || exit /b 1
for %%s in (ADD EMIT) do %DXC% -D%%s -Fh src\gen\plants_%%s_spv.h -Vn spv_plants_%%s shaders\plants.hlsl || exit /b 1
for %%s in (STORE RESOLVE INITIAL TEMPORAL SPATIAL SHIFT COMBINE DUP SHINE REFLECT GATHER SMOOTH ADD) do %DXC% -D%%s -Fh src\gen\gi_%%s_spv.h -Vn spv_gi_%%s shaders\gi.hlsl || exit /b 1
for %%s in (PREP GUIDE PATCH UNPACK RRIN) do %DXC% -I third_party\nrd\include -D%%s -Fh src\gen\nrd_%%s_spv.h -Vn spv_nrd_%%s shaders\nrd.hlsl || exit /b 1
for %%s in (FOG SHADE SMOKE CARRY CELLS_ ROWS SUM) do %DXC% -D%%s -Fh src\gen\fog_%%s_spv.h -Vn spv_fog_%%s shaders\fog.hlsl || exit /b 1
%DXC% -Fh src\gen\measure_spv.h -Vn spv_measure shaders\measure.hlsl || exit /b 1
echo SHADERS OK
