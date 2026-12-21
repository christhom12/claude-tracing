@echo off
rem Builds NRD (RELAX / REBLUR) as a static library from third_party\nrd_src, offline: DXIL shaders only,
rem compiled with the Windows SDK's DXC. Built in %TEMP%\fc6_nrd (short path: CMake's nested folders pass
rem MAX_PATH under this project), then NRD.lib + headers are copied to third_party\nrd\.
setlocal
set "VSDIR=C:\Program Files\Microsoft Visual Studio\18\Community"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
set "CM=%VSDIR%\Common7\IDE\CommonExtensions\Microsoft\CMake\CMake\bin\cmake.exe"
set "S=%~dp0third_party\nrd_src"
set "T=%TEMP%\fc6n"
set "B=%T%\b"
rem sources copied to short paths too (ShaderMake's folder name alone is 50 characters)
robocopy "%S%\x_NRD-v4.18.0\NRD-4.18.0" "%T%\nrd" /e /nfl /ndl /njh /njs /np >nul
robocopy "%S%\x_ShaderMake-3f01623\ShaderMake-3f01623a76b092ac127d2debd79a672f55d77665" "%T%\sm" /e /nfl /ndl /njh /njs /np >nul
robocopy "%S%\x_MathLib-v11\MathLib-11" "%T%\ml" /e /nfl /ndl /njh /njs /np >nul
"%CM%" -S "%T%\nrd" -B "%B%" -G Ninja -DCMAKE_BUILD_TYPE=Release ^
 -DNRD_STATIC_LIBRARY=ON -DNRD_EMBEDS_SPIRV_SHADERS=OFF -DNRD_EMBEDS_DXBC_SHADERS=OFF -DNRD_EMBEDS_DXIL_SHADERS=ON -DNRD_NRI=OFF ^
 -DFETCHCONTENT_FULLY_DISCONNECTED=ON ^
 -DFETCHCONTENT_SOURCE_DIR_SHADERMAKE="%T%\sm" ^
 -DFETCHCONTENT_SOURCE_DIR_MATHLIB="%T%\ml" ^
 -DSHADERMAKE_FIND_DXC=OFF -DSHADERMAKE_FIND_FXC=OFF -DSHADERMAKE_FIND_DXC_VK=OFF ^
 -DSHADERMAKE_DXC_PATH="C:/Program Files (x86)/Windows Kits/10/bin/10.0.26100.0/x64/dxc.exe" ^
 -DCMAKE_POLICY_DEFAULT_CMP0091=NEW -DCMAKE_MSVC_RUNTIME_LIBRARY=MultiThreaded || exit /b 1
"%CM%" --build "%B%" --config Release || exit /b 1
if not exist third_party\nrd\lib mkdir third_party\nrd\lib
if not exist third_party\nrd\include mkdir third_party\nrd\include
copy /y "%T%\nrd\_Bin\NRD.lib" third_party\nrd\lib\ >nul || exit /b 1
copy /y "%T%\b\_deps\shadermake-build\ShaderMakeBlob.lib" third_party\nrd\lib\ >nul || exit /b 1
copy /y "%T%\nrd\Shaders\NRDConfig.hlsli" third_party\nrd\include\ >nul
copy /y "%S%\x_NRD-v4.18.0\NRD-4.18.0\Include\*.h" third_party\nrd\include\ >nul
copy /y "%S%\x_NRD-v4.18.0\NRD-4.18.0\Shaders\NRD.hlsli" third_party\nrd\include\ >nul
copy /y "%S%\x_NRD-v4.18.0\NRD-4.18.0\LICENSE.txt" third_party\nrd\ >nul
echo NRD BUILD OK
