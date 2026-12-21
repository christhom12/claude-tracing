@echo off
setlocal
set "VSDIR=C:\Program Files\Microsoft Visual Studio\18\Community"
call "%VSDIR%\VC\Auxiliary\Build\vcvars64.bat" >nul || exit /b 1
cd /d "%~dp0"
if not exist out mkdir out
set "INC=/I third_party\nrd\include /I third_party\ffx\include\api\include /I third_party\ffx\include\upscalers\include /I third_party\ffx\include\denoisers\include /I third_party\ffx\include\fg\i /I third_party\streamline\include"
set "DXC=C:\Program Files (x86)\Windows Kits\10\bin\10.0.26100.0\x64\dxc.exe"
"%DXC%" -nologo -T cs_6_5 -E trace -O3 -Fh src\p1_trace_cs.h -Vn g_cs_trace shaders\p1_trace.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E copy_depth -O3 -Fh src\p1_copy_depth_cs.h -Vn g_cs_copy_depth shaders\p1_copy_depth.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gbuf_sample -O3 -Fh src\p1_gbuf_cs.h -Vn g_cs_gbuf shaders\p1_trace.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E probe -O3 -Fh src\p1_probe_cs.h -Vn g_cs_probe shaders\p1_trace.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E mv_clear -O3 -Fh src\p1_mv_clear_cs.h -Vn g_cs_mv_clear shaders\p1_trace.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E mv_snap -O3 -Fh src\p1_mv_snap_cs.h -Vn g_cs_mv_snap shaders\p1_trace.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E mv_moved -O3 -Fh src\p1_mv_moved_cs.h -Vn g_cs_mv_moved shaders\p1_trace.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E rr_prep -O3 -Fh src\p1_rr_prep_cs.h -Vn g_cs_rr_prep shaders\p1_rr.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E rr_prep -O3 -DPLAIN -Fh src\p1_rr_plain_cs.h -Vn g_cs_rr_plain shaders\p1_rr.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -Fh src\p1_gi_initial_cs.h -Vn g_cs_gi_initial shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -Fh src\p1_pt_initial_cs.h -Vn g_cs_pt_initial shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -DGI_AO -Fh src\p1_gi_initial_ao_cs.h -Vn g_cs_gi_initial_ao shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -DGI_AO -Fh src\p1_pt_initial_ao_cs.h -Vn g_cs_pt_initial_ao shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -DGI_LIGHT -Fh src\p1_gi_light_cs.h -Vn g_cs_gi_light shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -DGI_LIGHT -Fh src\p1_pt_light_cs.h -Vn g_cs_pt_light shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -DGI_AO -DGI_LIGHT -Fh src\p1_gi_light_ao_cs.h -Vn g_cs_gi_light_ao shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_initial -O3 -DGI_AO -DGI_LIGHT -Fh src\p1_pt_light_ao_cs.h -Vn g_cs_pt_light_ao shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_temporal -O3 -Fh src\p1_gi_temporal_cs.h -Vn g_cs_gi_temporal shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_spatial -O3 -Fh src\p1_gi_spatial_cs.h -Vn g_cs_gi_spatial shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E pt_temporal -O3 -Fh src\p1_pt_temporal_cs.h -Vn g_cs_pt_temporal shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E pt_shift -O3 -Fh src\p1_pt_shift_cs.h -Vn g_cs_pt_shift shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E pt_combine -O3 -Fh src\p1_pt_combine_cs.h -Vn g_cs_pt_combine shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E pt_dup -O3 -Fh src\p1_pt_dup_cs.h -Vn g_cs_pt_dup shaders\p1_pt.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_upsample -O3 -Fh src\p1_gi_upsample_cs.h -Vn g_cs_gi_upsample shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E water_level -O3 -Fh src\p1_water_level_cs.h -Vn g_cs_water_level shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E water_trace -O3 -Fh src\p1_water_trace_cs.h -Vn g_cs_water_trace shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E refl_trace -O3 -Fh src\p1_refl_trace_cs.h -Vn g_cs_refl_trace shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E ent_head -O3 -Fh src\p1_ent_head_cs.h -Vn g_cs_ent_head shaders\p1_skin.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E ent_body -O3 -Fh src\p1_ent_body_cs.h -Vn g_cs_ent_body shaders\p1_skin.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E ent_skin -O3 -Fh src\p1_ent_skin_cs.h -Vn g_cs_ent_skin shaders\p1_skin.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E ent_motion -O3 -Fh src\p1_ent_motion_cs.h -Vn g_cs_ent_motion shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E ent_motion -O3 -DNO_STATS -Fh src\p1_ent_motion_fast_cs.h -Vn g_cs_ent_motion_fast shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E sun_trace -O3 -Fh src\p1_sun_trace_cs.h -Vn g_cs_sun_trace shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_tiles -O3 -Fh src\p1_gi_tiles_cs.h -Vn g_cs_gi_tiles shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_cdf -O3 -Fh src\p1_gi_cdf_cs.h -Vn g_cs_gi_cdf shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E gi_pick -O3 -Fh src\p1_gi_pick_cs.h -Vn g_cs_gi_pick shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E lamps_copy -O3 -Fh src\p1_lamps_copy_cs.h -Vn g_cs_lamps_copy shaders\p1_lamps.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E lamps_expo -O3 -Fh src\p1_lamps_expo_cs.h -Vn g_cs_lamps_expo shaders\p1_lamps.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E fog_copy -O3 -Fh src\p1_fog_copy_cs.h -Vn g_cs_fog_copy shaders\p1_fog.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E sky_copy -O3 -Fh src\p1_sky_copy_cs.h -Vn g_cs_sky_copy shaders\p1_fog.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E sun_dir -O3 -Fh src\p1_sun_dir_cs.h -Vn g_cs_sun_dir shaders\p1_sun.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E sun_apply -O3 -Fh src\p1_sun_apply_cs.h -Vn g_cs_sun_apply shaders\p1_sun.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E fx_cells -O3 -Fh src\p1_fx_cells_cs.h -Vn g_cs_fx_cells shaders\p1_fx.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E fx_mean -O3 -Fh src\p1_fx_mean_cs.h -Vn g_cs_fx_mean shaders\p1_fx.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E fx_cdf -O3 -Fh src\p1_fx_cdf_cs.h -Vn g_cs_fx_cdf shaders\p1_fx.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E detail_write -O3 -Fh src\p1_detail_write_cs.h -Vn g_cs_detail_write shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E ao_trace -O3 -Fh src\p1_ao_trace_cs.h -Vn g_cs_ao_trace shaders\p1_gi.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E nrd_prep -O3 -I third_party\nrd\include -Fh src\p1_nrd_prep_cs.h -Vn g_cs_nrd_prep shaders\p1_nrd.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E light_apply -O3 -I third_party\nrd\include -Fh src\p1_light_apply_cs.h -Vn g_cs_light_apply shaders\p1_light.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E rreg_prep -O3 -Fh src\p1_rreg_prep_cs.h -Vn g_cs_rreg_prep shaders\p1_rreg.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E refl_clean -O3 -Fh src\p1_refl_clean_cs.h -Vn g_cs_refl_clean shaders\p1_refl.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E rr_down -O3 -Fh src\p1_rr_down_cs.h -Vn g_cs_rr_down shaders\p1_down.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E rr_resize -O3 -Fh src\p1_rr_resize_cs.h -Vn g_cs_rr_resize shaders\p1_resize.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E rr_guard -O3 -Fh src\p1_rr_guard_cs.h -Vn g_cs_rr_guard shaders\p1_guard.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E rr_meter -O3 -Fh src\p1_rr_meter_cs.h -Vn g_cs_rr_meter shaders\p1_rr.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E nr_meter -O3 -Fh src\p1_nr_meter_cs.h -Vn g_cs_nr_meter shaders\p1_nr.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E nr_encode -O3 -Fh src\p1_nr_encode_cs.h -Vn g_cs_nr_encode shaders\p1_nr.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E nr_compose -O3 -Fh src\p1_nr_compose_cs.h -Vn g_cs_nr_compose shaders\p1_nr.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E nr_undo -O3 -Fh src\p1_nr_undo_cs.h -Vn g_cs_nr_undo shaders\p1_nr.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E watch -O3 -Fh src\p1_watch_cs.h -Vn g_cs_watch shaders\p1_watch.hlsl || exit /b 1
"%DXC%" -nologo -T cs_6_5 -E motion -O3 -Fh src\p1_motion_cs.h -Vn g_cs_motion shaders\p1_trace.hlsl || exit /b 1
cl /nologo /std:c++17 /O2 /MT /EHsc /W4 /wd4100 /LD /DFC6_RELEASE /I include /I third_party\dlss\include %INC% src\rtgi_p1.cpp /Fo:out\ /Fe:out\release_fc6_rtgi.addon64 /link user32.lib d3d12.lib advapi32.lib third_party\dlss\lib\nvsdk_ngx_s.lib third_party\nrd\lib\NRD.lib third_party\nrd\lib\ShaderMakeBlob.lib || exit /b 1
del out\*.obj out\*.exp out\*.lib 2>nul
echo BUILD OK
