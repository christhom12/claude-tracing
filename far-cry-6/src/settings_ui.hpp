// FC6 RTGI: the "FC6 RTGI" window in ReShade's overlay (open the overlay with its key, Home by default).
// Every setting the hotkeys change, plus the GI parameters, with sliders. Settings are saved in ReShade.ini,
// section [FC6_RTGI], whenever they change (from the window or a hotkey) and loaded at start.
// Included at the end of rtgi_p1.cpp. ImGui is called through ReShade's function table (imgui_shim.hpp).
#include "imgui_shim.hpp"

static const imgui_function_table_19250 *g_ui = nullptr;
static const char *const CFG = "FC6_RTGI";

namespace ui
{
	static void text(const char *fmt, ...) { va_list a; va_start(a, fmt); g_ui->TextV(fmt, a); va_end(a); }
	static void dim(const char *fmt, ...) { va_list a; va_start(a, fmt); g_ui->TextDisabledV(fmt, a); va_end(a); }
	static void wrap(const char *fmt, ...) { va_list a; va_start(a, fmt); g_ui->TextWrappedV(fmt, a); va_end(a); }
	static void color(float r, float g, float b, const char *fmt, ...)
	{
		const ImVec4 c = { r, g, b, 1.0f };
		va_list a; va_start(a, fmt); g_ui->TextColoredV(c, fmt, a); va_end(a);
	}
	static void tip(const char *fmt, ...)
	{
		va_list a; va_start(a, fmt); g_ui->SetItemTooltipV(fmt, a); va_end(a);
	}
	static bool combo(const char *label, int *v, const char *const items[], int n) { return g_ui->Combo(label, v, items, n, -1); }
	static bool slider(const char *label, float *v, float lo, float hi, const char *fmt) { return g_ui->SliderFloat(label, v, lo, hi, fmt, 0); }
	static bool check(const char *label, bool *v) { return g_ui->Checkbox(label, v); }
	static bool slider_int(const char *label, int *v, int lo, int hi) { float f = static_cast<float>(*v); const bool c = g_ui->SliderFloat(label, &f, static_cast<float>(lo), static_cast<float>(hi), "%.0f", 0); *v = static_cast<int>(std::lround(f)); return c; }
	static bool button(const char *label) { const ImVec2 z = { 0, 0 }; return g_ui->Button(label, z); }
	static void section(const char *label) { g_ui->Spacing(); g_ui->SeparatorText(label); }
}

// ---- settings in ReShade.ini ------------------------------------------------------------------------------
struct settings_snapshot
{
	int taa, refl, gi, jit, mats, view, mask, older;
	float strength, ray, radius, mcap, cell;
	int water, sea_manual;
	float wstrength, wrough, wray, sea, waves, murk;
	float gi_scale, refl_smooth;
	int rr_up, rr_pmask, refl_hybrid;
	int upscaler, fsr3, denoiser, ao, ao_rays;
	float ao_strength, ao_radius;
	float whaze, wcaus; int body_sex;
	int player_body, gi_vis, entities, sun_shadow, gi_bright, fx_on;
	float fx_strength;
	int gi_quality, gi_method, lamp_shadow, fog_rays;
	float lamp_gi;
	int refl_res, ao_fine;
	float ao_fine_strength;
	int fg_cut, fg_audio, out_size, sky_sun, leaves, refl_fine; float night, sunset;
	int fg_mode, fg_count, nr, nr_place; nr_settings nrs;
	bool operator==(const settings_snapshot &o) const { return memcmp(this, &o, sizeof(*this)) == 0; }
};
static settings_snapshot settings_now()
{
	settings_snapshot s;
	memset(&s, 0, sizeof(s));
	s.taa = g_taa_mode; s.refl = g_refl_mode; s.gi = g_gi_mode; s.jit = g_rr_jit; s.mats = g_rr_mats;
	s.view = g_mode; s.mask = g_mask_idx; s.older = g_older;
	s.strength = g_gi_strength; s.ray = g_gi_ray; s.radius = g_gi_radius; s.mcap = g_gi_mcap; s.cell = g_gi_cell;
	s.water = g_water_mode; s.sea_manual = g_sea_manual;
	s.wstrength = g_water_strength; s.wrough = g_water_rough; s.wray = g_water_ray; s.sea = g_sea_level;
	s.waves = g_water_waves; s.murk = g_water_murk; s.whaze = g_water_haze; s.wcaus = g_water_caus; s.body_sex = av.sex;
	s.gi_scale = g_gi_scale; s.refl_smooth = g_refl_smooth; s.rr_up = g_rr_upscale; s.rr_pmask = g_rr_pmask_on; s.refl_hybrid = g_refl_hybrid;
	s.upscaler = g_upscaler; s.fsr3 = g_fsr3; s.denoiser = g_denoiser; s.ao = g_ao_mode; s.ao_rays = g_ao_rays; s.ao_strength = g_ao_strength; s.ao_radius = g_ao_radius;
	s.player_body = g_player_body; s.gi_vis = g_gi_vis; s.entities = g_entities;
	s.sun_shadow = g_sun_shadow; s.gi_bright = g_gi_bright; s.fx_on = g_fx_on; s.fx_strength = g_fx_strength; s.gi_quality = g_gi_quality; s.gi_method = g_gi_method; s.lamp_shadow = g_lamp_shadow; s.lamp_gi = g_lamp_gi;
	s.fog_rays = g_fog_rays; s.fg_mode = g_fg_mode; s.fg_count = g_fg_count; s.fg_cut = g_fg_cut; s.fg_audio = g_fg_audio; s.leaves = g_leaves; s.sky_sun = g_sky_sun; s.out_size = g_out_size; s.refl_fine = g_refl_fine; s.night = g_night; s.sunset = g_sunset; s.nr = g_nr; s.nr_place = g_nr_place; s.nrs = rr.nr_want;
	s.refl_res = g_refl_res; s.ao_fine = g_ao_fine; s.ao_fine_strength = g_ao_fine_strength;
	return s;
}
static settings_snapshot g_saved = {};

template <class T, class A> static void cfg_get(const char *key, A &target, T lo, T hi)
{
	T v;
	if (reshade::get_config_value(nullptr, CFG, key, v)) target = std::min(hi, std::max(lo, v));
}
static void settings_load()
{
	cfg_get<int>("AntiAliasing", g_taa_mode, 0, 4);
	cfg_get<int>("Upscaler", g_upscaler, 0, 2);
	cfg_get<int>("FrameGeneration", g_fg_mode, 0, 2);
	cfg_get<int>("NeuralRendering", g_nr, 0, 1); cfg_get<int>("NeuralPlacement", g_nr_place, 0, 2);
	{
		nr_settings &n = rr.nr_want;
		cfg_get<int>("NeuralPasses", n.passes, 1, static_cast<int>(NR_PASSES)); cfg_get<int>("NeuralPreset", n.preset, 0, 2); cfg_get<float>("NeuralSize", n.scale, 0.33f, 1.0f); cfg_get<float>("NeuralStrength", n.strength, 0.0f, 2.0f);
		cfg_get<float>("NeuralColour", n.colour, 0.0f, 1.0f); cfg_get<float>("NeuralBrightenLimit", n.most, 1.0f, 8.0f); cfg_get<float>("NeuralExposure", n.white, 0.25f, 4.0f);
		for (UINT i = 0; i < NR_PASSES; ++i)
		{
			const std::string k = i ? "Neural" + std::to_string(i + 1) : "Neural"; nr_pass &q = n.p[i];
			cfg_get<int>((k + "Style").c_str(), q.style, 0, 2); cfg_get<float>((k + "Intensity").c_str(), q.intensity, 0.0f, 2.0f); cfg_get<float>((k + "Structure").c_str(), q.structure, 0.0f, 2.0f);
			cfg_get<float>((k + "Tone").c_str(), q.tone, 0.0f, 2.0f); cfg_get<float>((k + "Skin").c_str(), q.skin, -1.0f, 2.0f); cfg_get<int>((k + "AutoMask").c_str(), q.automask, 0, 1);
		}
	}
	cfg_get<int>("FrameGenerationFrames", g_fg_count, 1, 5); cfg_get<int>("FrameGenerationCutscenesOnly", g_fg_cut, 0, 1); cfg_get<int>("CutsceneSoundDelay", g_fg_audio, -1, 100);
	cfg_get<int>("FSR3Only", g_fsr3, 0, 1);
	{ int v; g_first_start = !reshade::get_config_value(nullptr, CFG, "GIDenoiser", v); }
	cfg_get<int>("GIDenoiser", g_denoiser, 0, 3);
	cfg_get<int>("GIQuality", g_gi_quality, 0, 2);
	cfg_get<int>("GIMethod", g_gi_method, 0, 1);
	cfg_get<int>("AmbientOcclusion", g_ao_mode, 0, 1);
	cfg_get<float>("AOStrength", g_ao_strength, 0.0f, 1.5f);
	cfg_get<float>("AORadius", g_ao_radius, 0.2f, 10.0f);
	cfg_get<int>("AORays", g_ao_rays, 1, 8);
	cfg_get<int>("PlayerBlocksLight", g_player_body, 0, 1);
	cfg_get<int>("GIVisibility", g_gi_vis, 0, 1);
	cfg_get<int>("PlayerModel", av.sex, 0, 2);
	cfg_get<int>("MovingThings", g_entities, 0, 1);
	cfg_get<int>("SunShadows", g_sun_shadow, 0, 1);
	cfg_get<int>("LampShadows", g_lamp_shadow, 0, 1);
	cfg_get<int>("FogOnRays", g_fog_rays, 0, 1);
	cfg_get<float>("LampLight", g_lamp_gi, 0.0f, 4.0f);
	cfg_get<int>("GIBrightSurfaces", g_gi_bright, 0, 1);
	cfg_get<int>("EffectsLight", g_fx_on, 0, 1);
	cfg_get<float>("EffectsLightStrength", g_fx_strength, 0.0f, 4.0f);
	cfg_get<int>("Reflections", g_refl_mode, 0, 3);
	cfg_get<int>("GI", g_gi_mode, 0, 2);
	cfg_get<int>("RRJitterFlip", g_rr_jit, 0, 3);
	cfg_get<int>("RRMatrices", g_rr_mats, 0, 2);
	cfg_get<int>("GrassAndLeaves", g_leaves, 0, 1); cfg_get<int>("SkyLightFromSunAndMoon", g_sky_sun, 0, 1); cfg_get<int>("ReflectionHighDetail", g_refl_fine, 0, 1); cfg_get<float>("NightSkyLight", g_night, 0.0f, 1.0f); cfg_get<float>("SunsetOrangeCut", g_sunset, 0.0f, 1.0f);
	cfg_get<float>("GIStrength", g_gi_strength, 0.0f, 4.0f);
	cfg_get<float>("GIRayLength", g_gi_ray, 10.0f, 2000.0f);
	cfg_get<float>("GISpatialRadius", g_gi_radius, 0.0f, 96.0f);
	cfg_get<float>("GIHistory", g_gi_mcap, 1.0f, 64.0f);
	cfg_get<float>("GICacheCell", g_gi_cell, 0.01f, 1.0f);
	cfg_get<float>("GIResolution", g_gi_scale, 0.25f, 1.0f);
	cfg_get<int>("RRUpscale", g_rr_upscale, 0, 1); cfg_get<int>("UpscalerOutput", g_out_size, 0, 100);
	cfg_get<int>("RRParticleMask", g_rr_pmask_on, 0, 1);
	cfg_get<float>("ReflectionNoiseFilter", g_refl_smooth, 0.0f, 1.0f);
	cfg_get<int>("ReflectionHybrid", g_refl_hybrid, 0, 1);
	cfg_get<int>("ReflectionResolution", g_refl_res, 0, 2);
	cfg_get<int>("SmallCracks", g_ao_fine, 0, 1);
	cfg_get<float>("SmallCracksStrength", g_ao_fine_strength, 0.0f, 1.5f);
	cfg_get<float>("DebugViewBrightness", g_dbg_bright, 0.0f, 20.0f);   // ini only (0 = automatic)
	cfg_get<int>("Ocean", g_water_mode, 0, 2);
	cfg_get<float>("OceanStrength", g_water_strength, 0.0f, 1.0f);
	cfg_get<float>("OceanRoughness", g_water_rough, 0.0f, 0.3f);
	if (g_water_rough.load() == 0.04f) g_water_rough = 0.015f;   // the old default (no waves then): the waves carry it now
	cfg_get<float>("OceanWaves", g_water_waves, 0.0f, 0.3f);
	cfg_get<float>("UnderwaterMurkiness", g_water_murk, 0.0f, 4.0f);
	cfg_get<float>("WaterHazeDistance", g_water_haze, 500.0f, 30000.0f);
	cfg_get<float>("Caustics", g_water_caus, 0.0f, 2.0f);
	cfg_get<float>("OceanRayLength", g_water_ray, 100.0f, 5000.0f);
	cfg_get<int>("SeaLevelByHand", g_sea_manual, 0, 1);
	cfg_get<float>("SeaLevel", g_sea_level, -500.0f, 1500.0f);
#ifdef FC6_RELEASE
	// test modes that only the debug build has
	if (g_taa_mode != 4) g_taa_mode = 0;
	if (g_refl_mode == 2) g_refl_mode = 3;
	g_rr_jit = 0; g_rr_mats = 0;
#endif
	g_saved = settings_now();
	logf("[settings] Loaded: anti-aliasing mode %d, reflections %d, GI %d (strength %.2f, rays %.0f m, radius %.0f px, history %.0f, cache cell %.3f m).",
		static_cast<int>(g_taa_mode), static_cast<int>(g_refl_mode), static_cast<int>(g_gi_mode), g_gi_strength.load(), g_gi_ray.load(),
		g_gi_radius.load(), g_gi_mcap.load(), g_gi_cell.load());
}
// Called every frame: writes ReShade.ini only when something changed (debug view settings aren't saved).
static void settings_autosave()
{
	const settings_snapshot s = settings_now();
	if (s == g_saved) return;
	g_saved = s;
	reshade::set_config_value(nullptr, CFG, "AntiAliasing", s.taa);
	reshade::set_config_value(nullptr, CFG, "Upscaler", s.upscaler);
	reshade::set_config_value(nullptr, CFG, "FSR3Only", s.fsr3);
	reshade::set_config_value(nullptr, CFG, "FrameGeneration", s.fg_mode);
	reshade::set_config_value(nullptr, CFG, "NeuralRendering", s.nr); reshade::set_config_value(nullptr, CFG, "NeuralPlacement", s.nr_place);
	{
		const nr_settings &n = s.nrs;
		reshade::set_config_value(nullptr, CFG, "NeuralPasses", n.passes); reshade::set_config_value(nullptr, CFG, "NeuralPreset", n.preset); reshade::set_config_value(nullptr, CFG, "NeuralSize", n.scale); reshade::set_config_value(nullptr, CFG, "NeuralStrength", n.strength);
		reshade::set_config_value(nullptr, CFG, "NeuralColour", n.colour); reshade::set_config_value(nullptr, CFG, "NeuralBrightenLimit", n.most); reshade::set_config_value(nullptr, CFG, "NeuralExposure", n.white);
		for (UINT i = 0; i < NR_PASSES; ++i)
		{
			const std::string k = i ? "Neural" + std::to_string(i + 1) : "Neural"; const nr_pass &q = n.p[i];
			reshade::set_config_value(nullptr, CFG, (k + "Style").c_str(), q.style); reshade::set_config_value(nullptr, CFG, (k + "Intensity").c_str(), q.intensity); reshade::set_config_value(nullptr, CFG, (k + "Structure").c_str(), q.structure);
			reshade::set_config_value(nullptr, CFG, (k + "Tone").c_str(), q.tone); reshade::set_config_value(nullptr, CFG, (k + "Skin").c_str(), q.skin); reshade::set_config_value(nullptr, CFG, (k + "AutoMask").c_str(), q.automask);
		}
	}
	reshade::set_config_value(nullptr, CFG, "FrameGenerationFrames", s.fg_count);
	reshade::set_config_value(nullptr, CFG, "GIDenoiser", s.denoiser);
	reshade::set_config_value(nullptr, CFG, "GIQuality", s.gi_quality);
	reshade::set_config_value(nullptr, CFG, "GIMethod", s.gi_method);
	reshade::set_config_value(nullptr, CFG, "AmbientOcclusion", s.ao);
	reshade::set_config_value(nullptr, CFG, "AOStrength", s.ao_strength);
	reshade::set_config_value(nullptr, CFG, "AORadius", s.ao_radius);
	reshade::set_config_value(nullptr, CFG, "AORays", s.ao_rays);
	reshade::set_config_value(nullptr, CFG, "PlayerBlocksLight", s.player_body);
	reshade::set_config_value(nullptr, CFG, "GIVisibility", s.gi_vis);
	reshade::set_config_value(nullptr, CFG, "PlayerModel", s.body_sex);
	reshade::set_config_value(nullptr, CFG, "MovingThings", s.entities);
	reshade::set_config_value(nullptr, CFG, "SunShadows", s.sun_shadow);
	reshade::set_config_value(nullptr, CFG, "LampShadows", s.lamp_shadow);
	reshade::set_config_value(nullptr, CFG, "FogOnRays", s.fog_rays);
	reshade::set_config_value(nullptr, CFG, "LampLight", s.lamp_gi);
	reshade::set_config_value(nullptr, CFG, "GIBrightSurfaces", s.gi_bright);
	reshade::set_config_value(nullptr, CFG, "EffectsLight", s.fx_on);
	reshade::set_config_value(nullptr, CFG, "EffectsLightStrength", s.fx_strength);
	reshade::set_config_value(nullptr, CFG, "Reflections", s.refl);
	reshade::set_config_value(nullptr, CFG, "GI", s.gi);
#ifndef FC6_RELEASE
	reshade::set_config_value(nullptr, CFG, "RRJitterFlip", s.jit);
#endif
#ifndef FC6_RELEASE
	reshade::set_config_value(nullptr, CFG, "RRMatrices", s.mats);
#endif
	reshade::set_config_value(nullptr, CFG, "GrassAndLeaves", s.leaves); reshade::set_config_value(nullptr, CFG, "SkyLightFromSunAndMoon", s.sky_sun); reshade::set_config_value(nullptr, CFG, "ReflectionHighDetail", s.refl_fine); reshade::set_config_value(nullptr, CFG, "NightSkyLight", s.night); reshade::set_config_value(nullptr, CFG, "SunsetOrangeCut", s.sunset);
	reshade::set_config_value(nullptr, CFG, "GIStrength", s.strength);
	reshade::set_config_value(nullptr, CFG, "GIRayLength", s.ray);
	reshade::set_config_value(nullptr, CFG, "GISpatialRadius", s.radius);
	reshade::set_config_value(nullptr, CFG, "GIHistory", s.mcap);
	reshade::set_config_value(nullptr, CFG, "GICacheCell", s.cell);
	reshade::set_config_value(nullptr, CFG, "GIResolution", s.gi_scale);
	reshade::set_config_value(nullptr, CFG, "RRUpscale", s.rr_up);
	reshade::set_config_value(nullptr, CFG, "RRParticleMask", s.rr_pmask); reshade::set_config_value(nullptr, CFG, "UpscalerOutput", s.out_size); reshade::set_config_value(nullptr, CFG, "FrameGenerationCutscenesOnly", s.fg_cut); reshade::set_config_value(nullptr, CFG, "CutsceneSoundDelay", s.fg_audio);
	reshade::set_config_value(nullptr, CFG, "ReflectionNoiseFilter", s.refl_smooth);
	reshade::set_config_value(nullptr, CFG, "ReflectionHybrid", s.refl_hybrid);
	reshade::set_config_value(nullptr, CFG, "ReflectionResolution", s.refl_res);
	reshade::set_config_value(nullptr, CFG, "SmallCracks", s.ao_fine);
	reshade::set_config_value(nullptr, CFG, "SmallCracksStrength", s.ao_fine_strength);
	reshade::set_config_value(nullptr, CFG, "Ocean", s.water);
	reshade::set_config_value(nullptr, CFG, "OceanStrength", s.wstrength);
	reshade::set_config_value(nullptr, CFG, "OceanRoughness", s.wrough);
	reshade::set_config_value(nullptr, CFG, "OceanRayLength", s.wray);
	reshade::set_config_value(nullptr, CFG, "OceanWaves", s.waves);
	reshade::set_config_value(nullptr, CFG, "UnderwaterMurkiness", s.murk);
	reshade::set_config_value(nullptr, CFG, "WaterHazeDistance", s.whaze);
	reshade::set_config_value(nullptr, CFG, "Caustics", s.wcaus);
	reshade::set_config_value(nullptr, CFG, "SeaLevelByHand", s.sea_manual);
	reshade::set_config_value(nullptr, CFG, "SeaLevel", s.sea);
}

static void gi_defaults() { g_gi_strength = 1.0f; g_gi_ray = 300.0f; g_gi_radius = 24.0f; g_gi_mcap = 20.0f; g_gi_cell = 0.0625f; g_gi_scale = 0.5f; g_fx_strength = 1.0f; g_night = 0.25f; g_sunset = 0.5f; if (g_lamp_gi > 0) g_lamp_gi = 1.0f; }

// Everything is off until the player wants it. One click for a good start (the upscaler stays whichever was chosen), one for none.
static void all_on()
{
	if (g_taa_mode != 4)
	{
		std::lock_guard<std::mutex> lock(rr.m);
		if (g_vendor != 0 && g_vendor != NVIDIA) g_upscaler = 2;
		rr.failed[g_upscaler] = false; g_taa_mode = 4;
	}
	g_gi_mode = 1; g_ao_mode = g_gi_scale >= 1.0f ? 0 : 1; g_ao_fine = 1; g_refl_mode = 3; g_refl_hybrid = 1; g_water_mode = 1;
	g_entities = g_player_body = g_sun_shadow = g_lamp_shadow = g_fx_on = 1;
	if (g_lamp_gi <= 0) g_lamp_gi = 1.0f;
	logf("[settings] Recommended effects on.");
}
static void all_off()
{
	g_taa_mode = 0; g_gi_mode = g_ao_mode = g_ao_fine = g_refl_mode = g_refl_hybrid = g_water_mode = 0;
	g_entities = g_player_body = g_sun_shadow = g_lamp_shadow = g_fx_on = 0; g_lamp_gi = 0.0f; g_nr = 0;
	logf("[settings] All effects off.");
}

// Presets: for who doesn't want to know what each setting does. Each turns on the recommended effects, then sets how much they may cost.
// Strengths and colours stay as they are. Frame generation isn't touched (it needs a restart).
static const char *const g_presets[] = { "Fast", "Balanced", "Beautiful", "Maximum" };
static void apply_preset(int p)
{
	all_on();
	const bool nv = g_vendor == 0 || g_vendor == NVIDIA;
	{
		std::lock_guard<std::mutex> lock(rr.m);
		// Fast: plain DLSS (its cost follows the output's size, about 2 ms less at 4K) with NRD's denoiser; else Ray Reconstruction. FSR elsewhere.
		const int up = !nv ? 2 : p == 0 ? 1 : 0; rr.failed[up] = false; g_upscaler = up; if (up != 0) g_denoiser = 1;
	}
	g_gi_method = p >= 2 ? 1 : 0;              // ReSTIR PT from Beautiful on
	g_gi_scale = p == 3 ? 1.0f : 0.5f;          // bounce light at every pixel only for Maximum
	g_ao_mode = g_gi_scale >= 1.0f ? 0 : 1;
	g_refl_mode = p == 0 ? 0 : 3; g_refl_hybrid = p == 0 ? 0 : 1; g_refl_fine = p >= 2 ? 1 : 0; g_refl_res = p == 3 ? 2 : p == 2 ? 1 : 0;
	g_water_mode = 1; g_leaves = 1; g_fog_rays = 1; g_out_size = 100;
	logf("[settings] Preset: %s.", g_presets[p]);
}

// ---- the window -------------------------------------------------------------------------------------------
static void draw_settings(effect_runtime *)
{
	if (!g_ui) return;
	// status
	bool rr_failed, rr_ok; uint64_t evals, gi_frame; int nrd_now, rreg_offered; UINT rreg_now;
	char up_name[80]; snprintf(up_name, sizeof(up_name), "%s", upscaler_name(g_upscaler));
	{
		std::lock_guard<std::mutex> lock(rr.m);
		nrd_now = rr.nrd_gi.denoiser; rreg_now = rr.rreg.signals; rreg_offered = rr.rreg_failed ? 0 : rr.rreg_offered;
		if (rreg_now & FFX_DENOISER_SIGNAL_INDIRECT_DIFFUSE) nrd_now = 3;
		if (rr.backend == 2 && rr.ready) snprintf(up_name, sizeof(up_name), "FSR %s", rr.fsr.version);
		rr_failed = rr.dead || rr.failed[g_upscaler]; rr_ok = rr.ready; evals = rr.evals; gi_frame = rr.gi_res_frame;
		water_readback(g_present_count.load());
	}
	const int taa = g_taa_mode;
	ui::section("Status");
	if (taa != 4) ui::dim("Upscaler: off (FC6's own anti-aliasing)");
	else if (rr_failed) ui::color(1.0f, 0.45f, 0.4f, "%s: unavailable, FC6's anti-aliasing is used (see fc6_rtgi.log: GPU, driver or a missing DLL)", up_name);
	else if (!rr_ok) ui::color(1.0f, 0.8f, 0.3f, "%s: starting...", up_name);
	else if (!rr_running()) ui::color(1.0f, 0.8f, 0.3f, "%s: waiting for FC6's TAA pass (FC6's anti-aliasing is used meanwhile)", up_name);
	else ui::color(0.45f, 0.9f, 0.5f, "%s: running (%llu frames so far)", up_name, static_cast<unsigned long long>(evals));
	if (g_render_w.load() && g_render_w.load() > g_bb_w.load())
		ui::dim("FC6 renders at %ux%u for a %ux%u screen (cutscene supersampling).", g_render_w.load(), g_render_h.load(), g_bb_w.load(), g_bb_h.load());
	else if (g_render_w.load() && g_render_w.load() < g_bb_w.load())
	{
		const unsigned pct = static_cast<unsigned>(100.0f * g_render_w.load() / g_bb_w.load() + 0.5f);
		if (taa == 4 && rr_ok && rr.sw == g_bb_w.load() && rr.w == g_render_w.load())
			ui::dim("FC6 renders at %ux%u (%u%%); %s upscales to %ux%u (%s).", rr.w, rr.h, pct, up_name, rr.ow, rr.oh, rr.quality);
		else
			ui::dim("FC6 renders at %ux%u (%u%%) and upscales to %ux%u itself.", g_render_w.load(), g_render_h.load(), pct, g_bb_w.load(), g_bb_h.load());
	}
	if (g_gi_mode == 0) ui::dim("Global illumination: off");
	else if (taa != 4 || !rr_ok || !rr_running()) ui::color(1.0f, 0.8f, 0.3f, "Global illumination: waiting for the upscaler");
	else if (gi_frame + 3 < g_frame + 1) ui::color(1.0f, 0.8f, 0.3f, "Global illumination: not traced recently (are FC6's DXR reflections on?)");
	else ui::color(0.45f, 0.9f, 0.5f, "Global illumination: running, denoised by %s", g_upscaler == 0 ? "Ray Reconstruction" : denoiser_name(nrd_now));

	ui::section("Quick setup");
	{
		static int pick = 1;
		ui::combo("Preset", &pick, g_presets, 4);
		ui::tip("Not sure what to pick? Choose one and press Use.\n"
			"Fast: for high frame rates. Plain DLSS, bounce light, no extra reflections.\n"
			"Balanced: what most people want. Ray Reconstruction, bounce light, reflections.\n"
			"Beautiful: path-traced bounce light, sharper reflections. Needs a strong card.\n"
			"Maximum: everything at full detail. For RTX 4080 / 5080 and up, with a low Resolution Scale.\n"
			"Your strength and colour sliders stay as they are. More frames: lower the game's Resolution Scale, or turn on frame generation below.");
		g_ui->SameLine(0.0f, -1.0f);
		if (ui::button("Use")) apply_preset(pick);
		g_ui->SameLine(0.0f, -1.0f);
	}
	if (ui::button("Everything off")) all_off();

	// upscaler and denoiser
	ui::section("Upscaler and denoiser");
	{
		const bool rtx = g_vendor == 0 || g_vendor == NVIDIA;   // DLSS
		static int dlss_rr = g_upscaler == 2 ? 1 : g_upscaler == 0;   // DLSS: with Ray Reconstruction (remembered while FSR is on)
		if (taa == 4 && g_upscaler != 2) dlss_rr = g_upscaler == 0;
		const auto pick = [&](int backend)
		{
			std::lock_guard<std::mutex> lock(rr.m);
			rr.failed[backend] = false;   // choosing it again tries again
			g_upscaler = backend;
		};
		// upscaler
		static const char *const ups[] = { "Off (FC6's TAA)", "AMD FSR 3 / 4", "NVIDIA DLSS", "TAA off (test)", "TAA pass 1 off (test)", "TAA pass 2 off (test)" };
		static const int to_taa[] = { 0, 4, 4, 1, 2, 3 };
		int up_i = taa == 4 ? (g_upscaler == 2 ? 1 : 2) : taa == 0 ? 0 : 2 + taa;
		const int seen = up_i;
#ifdef FC6_RELEASE
		const int n_ups = rtx ? 3 : 2;
#else
		const int n_ups = 6;
#endif
		if (ui::combo("Upscaler", &up_i, ups, n_ups) && up_i != seen)
		{
			if (up_i == 1) pick(2);
			else if (up_i == 2) pick(dlss_rr ? 0 : 1);
			g_taa_mode = to_taa[up_i];
			g_taa_skipped = 0; g_taa_failed = 0; logf("[settings] Upscaler: %s", ups[up_i]);
		}
		ui::tip("What replaces FC6's TAA and upscales to the screen.\nDLSS: GeForce RTX cards. FSR: any card; FSR 4 where the card supports it, else FSR 3.1.\n"
			"Keep FC6's own anti-aliasing on in the game's settings: the mod hooks into its passes. Hotkey: F3.");
		if (taa == 4)
		{
			// denoiser: what cleans up the bounce light. Ray Reconstruction is part of DLSS; AMD's Ray Regeneration needs a
			// Radeon, where DLSS doesn't run: each list has what can work with that upscaler.
			static const char *const with_dlss[] = { "DLSS Ray Reconstruction", "NRD RELAX (sharper)", "NRD REBLUR (smoother)", "None (noisy)" };
			static const char *const with_fsr[] = { "FSR Ray Regeneration (RX 9000)", "NRD RELAX (sharper)", "NRD REBLUR (smoother)", "None (noisy)" };
			static const int to_d[] = { 3, 1, 2, 0 }, from_d[] = { 3, 1, 2, 0 };
			const bool fsr = g_upscaler == 2;
			int d = fsr ? from_d[g_denoiser & 3] : g_upscaler == 0 ? 0 : g_denoiser == 3 ? 1 : from_d[g_denoiser & 3];
			const int had = d;
			if (ui::combo("Denoiser", &d, fsr ? with_fsr : with_dlss, 4) && d != had)
			{
				if (!fsr && d == 0) pick(0);
				else
				{
					if (!fsr) pick(1);
					if (d == 0) { std::lock_guard<std::mutex> lock(rr.m); rr.rreg_failed = false; }
					g_denoiser = to_d[d];
				}
				logf("[settings] Denoiser: %s", (fsr ? with_fsr : with_dlss)[d]);
			}
			ui::tip("What cleans up the ray-traced light. It can be switched at any time, with either upscaler.\n"
				"Ray Reconstruction: NVIDIA's AI denoiser, part of DLSS. It also takes raw reflections.\n"
				"Ray Regeneration: AMD's AI denoiser, Radeon RX 9000 and newer. Elsewhere RELAX takes over.\n"
				"RELAX keeps more detail, REBLUR is steadier and softer (NVIDIA's NRD library, any card).\n"
				"Textures are never filtered, only the light. Reflections use FC6's own denoiser unless Ray Reconstruction is on.");
			if (fsr && g_denoiser == 3 && rreg_offered == 0)
				ui::color(1.0f, 0.8f, 0.3f, "Ray Regeneration does not run on this card or driver: RELAX and REBLUR are used.");
			if (fsr)
			{
				bool f3 = g_fsr3 != 0;
				if (ui::check("FSR 3 only", &f3)) { g_fsr3 = f3 ? 1 : 0; logf("[settings] FSR 3 only: %s", f3 ? "on" : "off"); }
				ui::tip("Skips FSR 4 on GPUs that can run it.");
			}
			static const char *const sizes[] = { "Full screen size (sharpest)", "Follows the resolution scale", "80%", "67%", "50% (fastest)" }; static const int size_of[] = { 100, 0, 80, 67, 50 };
			int si = 0; for (int i = 0; i < 5; ++i) if (size_of[i] == g_out_size) si = i;
			if (ui::combo("Upscaler output", &si, sizes, 5)) { g_out_size = size_of[si]; logf("[settings] Upscaler output: %s", sizes[si]); }
			ui::tip("How large a picture DLSS or FSR makes. Smaller than the screen: a sharp resize does the rest, a little faster and softer.\n"
				"Saves about 1 ms at 5120x2160 with DLSS and an NRD denoiser, about 0.5 ms with Ray Reconstruction, whose cost follows the game's own\n"
				"Resolution Scale. 'Follows' only changes something below about 60%%.\nNow: %ux%u to %ux%u, shown at %ux%u.", rr.w, rr.h, rr.ow, rr.oh, rr.sw, rr.sh);
			bool up = g_rr_upscale != 0;
			if (ui::check("Upscale to the screen", &up)) { g_rr_upscale = up ? 1 : 0; logf("[settings] Upscaling %s", up ? "on" : "off"); }
			ui::tip("When the game's Resolution Scale (video settings) is below 100%, the chosen upscaler upscales to the screen,\n"
				"replacing FC6's own upscale. About 67% = Quality, 58% = Balanced, 50% = Performance.\n"
				"GI and reflection rays follow the render resolution.");
			bool pm = g_rr_pmask_on != 0;
			if (ui::check("Keep rain and particles sharp", &pm)) { g_rr_pmask_on = pm ? 1 : 0; logf("[settings] RR particle mask %s", pm ? "on" : "off"); }
			ui::tip("Hands the upscaler FC6's own particle mask (rain, sparks, smoke: the mask FC6's TAA uses).\n"
				"It keeps the current frame there instead of filtering or blending it, so raindrops don't turn into speckles.\n"
				"DLSS and FSR only: Ray Reconstruction ignores this mask.");
			static const char *const gens[] = { "Off", "AMD FSR", "NVIDIA DLSS" };
			int gen = g_fg_mode; const int gen_was = gen;
			if (ui::combo("Frame generation", &gen, gens, rtx ? 3 : 2) && gen != gen_was) { g_fg_mode = gen; logf("[settings] Frame generation: %s", gens[gen]); }
			ui::tip("Puts generated frames between the game's: smoother, with a little more delay.\n"
				"FSR: any card. DLSS: GeForce RTX 40 and newer, with Windows' hardware-accelerated GPU scheduling on.\n"
				"NVIDIA requires its Reflex with DLSS frame generation: it runs only while that does.\n"
				"Turn off NVIDIA Smooth Motion, AMD Fluid Motion Frames and other frame generation. A frame limit applies to the game's own frames.");
			if (g_fg_mode != 0)
			{
				bool cut = g_fg_cut != 0;
				if (ui::check("Only in cutscenes", &cut)) { g_fg_cut = cut ? 1 : 0; logf("[settings] Frame generation only in cutscenes: %s", cut ? "on" : "off"); }
				ui::tip("FC6 holds cutscenes at 30 fps. With this, frames are made in between only there (60 fps), and play stays as it is.\nThe game's own frame limits stay as they are.");
				int a = g_fg_audio; static const char *const as[] = { "Automatic", "Off" };
				int ai = a < 0 ? 0 : a == 0 ? 1 : 2; const char *now = ai == 2 ? "Fixed" : as[ai];
				if (ui::slider_int("Cutscene sound delay (ms, -1 = automatic)", &a, -1, 100)) { g_fg_audio = a; logf("[settings] Cutscene sound delay: %d", a); }
				ui::tip("Generated frames hold the picture back a little (about 20 ms at 30 fps). In cutscenes the sound is held back as long,\n"
					"so voices stay with lips. -1: automatic, 0: off, else fixed (ms). Now: %s, %.0f ms. Needs a restart to go from off to on.", now, g_audio_delay_ms.load());
			}
			if (g_fg_mode != 0 && fg.kind != g_fg_mode) ui::color(1.0f, 0.8f, 0.3f, "Restart the game to start it. After that it can be turned off and on at any time.");
			else if (g_fg_mode != 0 && (fg.failed || (fg.be && !fg.be->error.empty()))) ui::color(1.0f, 0.5f, 0.4f, "Problem: %s.", fg.be ? fg.be->error.c_str() : "not available");
			if (g_fg_mode == 2 && fg.be && fg.be->short_vram) ui::color(1.0f, 0.8f, 0.3f, "The video memory is full: frames are still made, but it can stutter. Lower the game's textures.");
			if (g_vram_most != 0) { if (g_vram_used > g_vram_most * 0.95f) ui::color(1.0f, 0.8f, 0.3f, "Video memory: %.1f of %.1f GB", g_vram_used / 1024.0f, g_vram_most / 1024.0f); else ui::dim("Video memory: %.1f of %.1f GB", g_vram_used / 1024.0f, g_vram_most / 1024.0f); }
			if (g_fg_mode == 2 && fg.be && fg.live && fg.be->max_made > 1)
			{
				static const char *const times[] = { "2x", "3x", "4x", "5x", "6x" }; int c = g_fg_count - 1;
				if (ui::combo("Frame rate multiplied by", &c, times, static_cast<int>(std::min(fg.be->max_made.load(), 5u)))) { g_fg_count = c + 1; logf("[settings] Frame generation: %s", times[c]); }
				ui::tip("RTX 50: more than one frame in between. More than 2x is for high refresh rate screens.");
			}
		}
	}
#ifndef FC6_RELEASE
	if (taa == 4)
	{
		int j = g_rr_jit;
		bool fx = (j & 1) != 0, fy = (j & 2) != 0;
		bool changed = ui::check("Flip jitter X", &fx);
		g_ui->SameLine(0.0f, -1.0f);
		changed |= ui::check("Flip jitter Y", &fy);
		if (changed) g_rr_jit = (fx ? 1 : 0) | (fy ? 2 : 0);
		ui::tip("Try these if the image shimmers or looks soft. Hotkey: Shift+F3.");
		static const char *const mats[] = { "Row-vector (transposed)", "As FC6 stores them", "None" };
		int m = g_rr_mats;
		if (g_upscaler == 0)
		{
		if (ui::combo("Camera matrices", &m, mats, 3)) g_rr_mats = m;
		ui::tip("Matrices handed to Ray Reconstruction. Change if lighting or denoising looks wrong. Hotkey: Ctrl+F3.");
		}
	}
#endif

	// reflections
	ui::section("Reflections");
	{
		static const char *const items[] = { "Auto (raw into Ray Reconstruction when it's on)", "FC6's denoiser", "Raw rays (noisy)", "Off (test)" };
		static const int to_mode[] = { 3, 0, 1, 2 }, to_item[] = { 1, 2, 3, 0 };
		int item = to_item[g_refl_mode % 4];
#ifdef FC6_RELEASE
		const int n_src = 3;
#else
		const int n_src = 4;
#endif
		if (ui::combo("Source", &item, items, n_src)) { g_refl_mode = to_mode[item]; g_refl_replaced = 0; g_refl_missed = 0; logf("[settings] Reflections: %s", items[item]); }
		ui::tip("Needs FC6's ray-traced reflections on in the game's graphics settings. Hotkey: F4.");
		float v = g_refl_smooth;
		if (ui::slider("Noise filter", &v, 0.0f, 1.0f, "%.2f")) g_refl_smooth = v;
		ui::tip("Raw rays only: mixes in this much of FC6's own denoised reflection before Ray Reconstruction. Higher = less grain, "
			"softer mirror reflections. Untraced pixels and fireflies are always cleaned up. FC6 traces reflections at half its render size.");
		bool hy = g_refl_hybrid != 0;
		if (ui::check("Use on-screen detail (hybrid)", &hy)) { g_refl_hybrid = hy ? 1 : 0; logf("[settings] Hybrid reflections %s", hy ? "on" : "off"); }
		ui::tip("Traces its own reflection rays. Where the reflected point was visible on screen last frame, its real colour, textures and\n"
			"lighting are used instead of FC6's one-colour-per-triangle ray shading. Exact points only, depth-checked: no blur, no smearing.\n"
			"Hidden and off-screen points keep FC6's rays. Needs Ray Reconstruction and the Auto/Raw source.");
		static const char *const rl[] = { "Half (FC6's own)", "High (half of all pixels)", "Full (every pixel)" };
		int ri = g_refl_res;
		bool fd = g_refl_fine != 0;
		if (hy && ui::check("High detail reflections", &fd)) { g_refl_fine = fd ? 1 : 0; logf("[settings] High detail reflections: %s", fd ? "on" : "off"); }
		if (hy) ui::tip("Things within a few metres of a reflecting surface are reflected as the game draws them, grass and all, instead of as the\n"
			"simpler shapes of its ray tracing scene: sharper, and they meet their reflection. Costs some performance. Needs to have been on screen.");
		if (hy && ui::combo("Reflection resolution", &ri, rl, 3)) { g_refl_res = ri; logf("[settings] Reflection resolution: %s", rl[ri]); }
		if (hy) ui::tip("How many reflection rays this add-on traces. FC6 reflects at half the render size, a quarter of the pixels.\n"
			"High: twice as many rays, the extra ones in turn. Full: one ray per pixel, four times as many: sharpest, costs the most.\n"
			"The extra detail shows where the reflected point was on screen; needs Ray Reconstruction.");
	}

	// GI
	ui::section("Global illumination (ReSTIR)");
	{
		static const char *const items[] = { "Off", "On", "GI only (debug view)" };
		int gm = g_gi_mode;
		if (ui::combo("GI", &gm, items, 3)) { g_gi_mode = gm; logf("[settings] GI: %s", items[gm]); }
		ui::tip("Ray-traced bounce light, cleaned up by the denoiser chosen above. Hotkey: F10.");
		if (taa != 4 && g_gi_mode != 0) ui::color(1.0f, 0.8f, 0.3f, "GI needs DLSS or FSR (Upscaler above).");
		static const char *const ml[] = { "ReSTIR GI (faster)", "ReSTIR PT Enhanced" };
		int me = g_gi_method;
		if (ui::combo("Method", &me, ml, 2)) { g_gi_method = me; logf("[settings] GI method: %s", ml[me]); }
		ui::tip("How rays are shared between pixels and frames.\n"
			"ReSTIR PT Enhanced (2026): less noise and truer shade in corners and next to small things. About 2 ms more on an RTX 5080\n"
			"at 1440p with the trace resolution at 100%%, and up to 210 MB of graphics memory.");
		float v;
		v = g_gi_scale * 100.0f; if (ui::slider("Trace resolution", &v, 25.0f, 100.0f, "%.0f%% of render size")) g_gi_scale = v / 100.0f;
		ui::tip("GI rays are traced on a grid this fraction of the game's render size (per axis), moving a little every frame, "
			"then scaled up along edges. 50% = a quarter of the rays (default); 100% = one ray per pixel. Follows the game's render resolution.");
		static const char *const ql[] = { "Automatic", "Full", "Light" };
		int qi = g_gi_quality;
		if (ui::combo("Light samples", &qi, ql, 3)) { g_gi_quality = qi; logf("[settings] GI light samples: %s", ql[qi]); }
		ui::tip("How many light sources and bright surfaces each pixel considers. Automatic: full on GeForce and Radeon RX 9000 cards,\n"
			"light on older Radeon and Intel cards, where ray tracing costs more. Now: %s.", gi_light() ? "light" : "full");
		v = g_gi_strength; if (ui::slider("Strength", &v, 0.0f, 3.0f, "%.2f")) g_gi_strength = v;
		bool ss = g_sky_sun != 0;
		if (ui::check("Sky light from sun and moon only", &ss)) { g_sky_sun = ss ? 1 : 0; logf("[settings] Sky light from sun and moon only: %s", ss ? "on" : "off"); }
		ui::tip("On: bounce light gets the sky's light only from around the sun, at night the moon, so it has a direction and shadows.\n"
			"Off: from the whole sky as the game shows it, which is brighter and flatter. Mirror images of the sky stay whole.");
		v = g_night; if (ui::slider("Sky light at night", &v, 0.0f, 1.0f, "%.2f")) g_night = v;
		ui::tip("How much blue the nights have: in the bounce light, and in the game's own picture, where its sky light tints everything.\n"
			"1 = as the game has it, with all of the sky's light in the GI. 0 = almost none. Lamps and screens keep their colour.");
		v = g_sunset; if (ui::slider("Less orange at sunrise and sunset", &v, 0.0f, 1.0f, "%.2f")) g_sunset = v;
		ui::tip("Takes orange out of the picture and the bounce light while the sun is low. Other colours stay. 0 = as the game has it.");
		if (rr.mood) ui::text("Now: night %.0f%%, low sun %.0f%%", rr.dark * 100, rr.low_sun * 100);
		ui::tip("How much bounce light is added on top of FC6's own ambient light. Around 0.5 to 1 looks natural.");
		v = g_gi_ray; if (ui::slider("Ray length", &v, 20.0f, 1000.0f, "%.0f m")) g_gi_ray = v;
		ui::tip("How far GI rays reach in FC6's world. Longer finds more distant light, costs more.");
		v = g_gi_radius; if (ui::slider("Spatial radius", &v, 0.0f, 64.0f, "%.0f px")) g_gi_radius = v;
		ui::tip("How far each pixel borrows samples from its neighbours. Larger = smoother, softer contact detail.");
		v = g_gi_mcap; if (ui::slider("History", &v, 1.0f, 64.0f, "%.0f frames")) g_gi_mcap = v;
		ui::tip("How many frames of samples are kept. More = steadier, slower to react to changing light.");
		v = g_gi_cell; if (ui::slider("Cache cell size", &v, 0.02f, 0.5f, "%.3f m at 1 m")) g_gi_cell = v;
		ui::tip("Size of the off-screen radiance cache cells near the camera (they grow with distance).");
		bool vis = g_gi_vis != 0;
		if (ui::check("Shadows in bounce light", &vis)) { g_gi_vis = vis ? 1 : 0; logf("[settings] GI visibility rays: %s", vis ? "on" : "off"); }
		ui::tip("Checks with one more ray that the light a pixel borrowed from its neighbours or from earlier frames isn't blocked:\n"
			"objects and characters on screen cast soft shadows in the bounce light, and less light leaks through thin walls.");
		bool gl = g_leaves != 0;
		if (ui::check("Grass, bushes and leaves", &gl)) { g_leaves = gl ? 1 : 0; logf("[settings] Grass, bushes and leaves: %s", gl ? "on" : "off"); }
		ui::tip("Grass blades, bushes and leaves within 20 m block and bounce light in every effect that is on: GI, occlusion, reflections, water,\n"
			"and the shadows of sun and lamps (with \"Sun shadows\", \"Lamp shadows\"). The game's own ray tracing has no grass. They need to have been on screen.");
		bool en = g_entities != 0;
		if (ui::check("Characters and moving things", &en)) { g_entities = en ? 1 : 0; logf("[settings] Characters and moving things: %s", en ? "on" : "off"); }
		ui::tip("Puts people, animals, vehicles, held items and moving props into the ray tracing, with their real shapes: they cast\n"
			"shadows in the bounce light, shade themselves (faces included) and show up in reflections, on screen or not.");
		bool pb = g_player_body != 0;
		if (ui::check("The player blocks light", &pb)) { g_player_body = pb ? 1 : 0; if (pb) g_entities = 1; logf("[settings] Player blocks light: %s", pb ? "on" : "off"); }
		ui::tip("FC6 only draws your arms and legs in first person. This adds the third-person model co-op partners see, in your clothes,\nread from your game files. It walks with you: it casts your shadow\n"
			"in the sun, blocks bounce light and adds contact shadow. It is gone while you drive in third person.");
		static const char *const who[] = { "Automatic", "Dani (male)", "Dani (female)" };
		int bs = av.sex;
		if (ui::combo("Your model", &bs, who, 3)) { av.sex = bs; logf("[settings] Player model: %s", who[bs]); }
		ui::tip("Which body casts your shadow. Automatic tells it by the clothes and skin the game draws in first person.");
		bool sn = g_sun_shadow != 0;
		if (ui::check("Sun shadows of you and moving things", &sn)) { g_sun_shadow = sn ? 1 : 0; if (sn) g_entities = 1; logf("[settings] Sun shadows: %s", sn ? "on" : "off"); }
		ui::tip("Rays toward FC6's sun against you, people, animals, vehicles and moving props, added to FC6's own sun shadows.\n"
			"Needs DXR Shadows on in FC6's video settings.");
		bool ls = g_lamp_shadow != 0;
		if (ui::check("Lamp shadows of you and moving things", &ls)) { g_lamp_shadow = ls ? 1 : 0; if (ls) g_entities = 1; logf("[settings] Lamp shadows: %s", ls ? "on" : "off"); }
		ui::tip("FC6 gives only three lamps on screen a shadow. With this, you, people, animals, vehicles and moving props also block\n"
			"the light of all others: lanterns, string lights, wall lamps. Highlights on shiny surfaces stay.");
		bool fr = g_fog_rays != 0;
		if (ui::check("Fog and clouds on the rays", &fr)) { g_fog_rays = fr ? 1 : 0; logf("[settings] Fog on rays: %s", fr ? "on" : "off"); }
		ui::tip("Bounce light, reflections, water, lamps and fire go through FC6's own fog and haze, on the ray's way and on the way to your eye,\n"
			"and sky that isn't on screen comes from FC6's sky with its clouds. Off: as before, rays ignore the fog.");
		v = g_lamp_gi; if (ui::slider("Lamp light in the GI", &v, 0.0f, 3.0f, "%.2f")) g_lamp_gi = v;
		ui::tip("FC6's lanterns, string lights and other lamps become light sources for ReSTIR: they light what the camera hasn't seen yet,\n"
			"and their light fades out softly, with shadows, instead of ending at the short range FC6 gives them. 0 = off.");
		bool br = g_gi_bright != 0;
		if (ui::check("Aim at bright surfaces (flashlight)", &br)) { g_gi_bright = br ? 1 : 0; logf("[settings] GI aims at bright surfaces: %s", br ? "on" : "off"); }
		ui::tip("ReSTIR also draws samples from whatever is brightly lit on screen: your flashlight's beam, headlights, a sunny patch.\n"
			"Their bounce light gets far less noisy. Costs one more ray per pixel.");
		bool fxo = g_fx_on != 0;
		if (ui::check("Fire and explosions light the scene", &fxo)) { g_fx_on = fxo ? 1 : 0; logf("[settings] Effects as light sources: %s", fxo ? "on" : "off"); }
		ui::tip("Flames, explosions, sparks and muzzle flashes on screen become light sources for ReSTIR, with shadows.\n"
			"FC6 also puts its own lamps into many fires: lower the strength below if a fire looks too bright.");
		if (fxo) { v = g_fx_strength; if (ui::slider("Fire and explosion light", &v, 0.0f, 3.0f, "%.2f")) g_fx_strength = v; }
		if (ui::button("Reset GI settings")) gi_defaults();
	}

	// neural rendering
	ui::section("Neural rendering (DLSS 5)");
	{
		bool on = g_nr != 0; nr_settings n; std::string why; bool bad, runs, before; UINT mw, mh;
		{ std::lock_guard<std::mutex> lock(rr.m); n = rr.nr_want; why = rr.nr.error; bad = rr.nr_failed || (rr.ready && !rr.ngx); runs = rr.nr.n != 0; before = nr_before(); mw = rr.nr.mw; mh = rr.nr.mh; }
		if (ui::check("Neural rendering", &on)) { g_nr = on ? 1 : 0; logf("[settings] Neural rendering: %s", on ? "on" : "off"); }
		ui::tip("NVIDIA's model repaints light and material detail: skin, hair, cloth, leaves, stone. It gets the picture, the depth, the motion\n"
			"of everything and where rain and particles are. Only on GeForce RTX 50, and it costs a lot: about 4 ms and 0.5 GB per pass at 1440p on an RTX 5080.\n"
			"It needs NVIDIA's nvngx_dlssnr.dll in fc6_rtgi_ngx next to the game. That file isn't part of this mod: games with DLSS 5 have it.");
		if (on && taa != 4) ui::color(1.0f, 0.8f, 0.3f, "Neural rendering needs DLSS or FSR (Upscaler above).");
		else if (on && bad) ui::color(1.0f, 0.5f, 0.4f, "Problem: %s. Turn it off and on to try again.", why.c_str());
		else if (on && runs) ui::color(0.45f, 0.9f, 0.5f, "Running at %ux%u, %s the upscaler", mw, mh, before ? "before" : "after");
		if (on)
		{
			static const char *const places[] = { "Automatic", "Before the upscaler", "After the upscaler" }; int pl = g_nr_place;
			if (ui::combo("Where", &pl, places, 3)) { g_nr_place = pl; logf("[settings] Neural rendering: %s", places[pl]); }
			ui::tip("Before: cheaper when upscaling, and the upscaler steadies what the model adds. After: the model sees the finished picture.\n"
				"Automatic: before DLSS and FSR, after Ray Reconstruction, whose input still has the rays' noise, which the model would paint into the picture.");
			if (g_nr_place == 1 && rr.backend == 0) ui::color(1.0f, 0.8f, 0.3f, "Ray Reconstruction's input is noisy: expect flicker. Automatic is better here.");
			static const char *const counts[] = { "1", "2", "3", "4" }; int c = n.passes - 1; if (ui::combo("Passes", &c, counts, 4)) n.passes = c + 1;
			ui::tip("Each pass works on the result of the one before: a stronger effect, easily too much. Every pass costs the same again, in time and in video memory.");
			static const char *const models[] = { "Automatic", "Original", "Optimized (faster)" }; ui::combo("Model", &n.preset, models, 3);
			ui::tip("Original took about 1.7 times as long as Optimized. Automatic is NVIDIA's choice: Optimized in the file tested (310.9.16).");
			ui::slider("Model resolution", &n.scale, 0.33f, 1.0f, "%.2f"); ui::tip("Lower = faster. The picture keeps its resolution, only what the model adds gets coarser.");
			ui::slider("Effect strength", &n.strength, 0.0f, 2.0f, "%.2f"); ui::tip("How much of the model's change reaches the picture. 0 = none, 1 = all of it, more = exaggerated.");
			ui::slider("Colour change", &n.colour, 0.0f, 1.0f, "%.2f"); ui::tip("0 = only light and dark, the game's colours stay. 1 = the model's colours too.");
			ui::slider("Brightest change", &n.most, 1.0f, 8.0f, "%.1fx"); ui::tip("How many times brighter or darker the model may make a pixel. Keeps lamps, the sun and lightning from blowing up.");
			ui::slider("Exposure for the model", &n.white, 0.25f, 4.0f, "%.2f"); ui::tip("The model is shown a well exposed picture, day and night. This makes what it sees brighter or darker, not the game's picture.");
			static int edit = 0; edit = std::min(edit, n.passes - 1); if (n.passes > 1) { ui::combo("Settings of pass", &edit, counts, n.passes); ui::tip("Each pass has its own settings below."); }
			nr_pass &q = n.p[edit]; static const char *const styles[] = { "Standard", "Natural", "Cinematic" };
			ui::combo("Style", &q.style, styles, 3);
			ui::slider("Intensity", &q.intensity, 0.0f, 2.0f, "%.2f"); ui::tip("The model's own strength.");
			ui::slider("Surface detail", &q.structure, 0.0f, 2.0f, "%.2f"); ui::tip("Local structure: texture and relief.");
			ui::slider("Local contrast", &q.tone, 0.0f, 2.0f, "%.2f"); ui::tip("Local tone: light and shade over larger areas.");
			bool follow = q.skin < 0; if (ui::check("Skin like the other surfaces", &follow)) q.skin = follow ? -1.0f : 1.0f;
			if (!follow) { ui::slider("Skin detail", &q.skin, 0.0f, 2.0f, "%.2f"); }
			bool am = q.automask != 0; if (ui::check("Automatic mask", &am)) q.automask = am ? 1 : 0; ui::tip("The model finds skin and other parts by itself and treats them differently.");
			static const char *const views[] = { "Off", "What the model changes", "What the model sees" }; ui::combo("Show", &n.view, views, 3);
			if (ui::button("Reset neural rendering")) { const int keep = n.passes; n = nr_settings(); n.passes = keep; }
			std::lock_guard<std::mutex> lock(rr.m); rr.nr_want = n;
		}
	}

	// ambient occlusion
	ui::section("Path-traced ambient occlusion");
	{
		bool on = g_ao_mode != 0;
		if (ui::check("Ambient occlusion", &on)) { g_ao_mode = on ? 1 : 0; logf("[settings] Path-traced AO %s", on ? "on" : "off"); }
		ui::tip("Short rays around every pixel find corners and contact points and darken the indirect light there, on top of FC6's own.\n"
			"Works best with GI on: the traced light tells how much of a surface is indirect light, so sunlit surfaces stay bright.\n"
			"With GI off the whole pixel is darkened. World space: the rays only go through the world's geometry, the same length at any\n"
			"distance, so it doesn't change with where you look.");
		if (g_gi_mode != 0 && g_gi_scale >= 1.0f) ui::color(1.0f, 0.8f, 0.3f, "Redundant when GI is at 100%% resolution");
		else ui::dim("Redundant when GI is at 100%% resolution");
		if (taa != 4 && on) ui::color(1.0f, 0.8f, 0.3f, "Ambient occlusion needs DLSS or FSR (Upscaler above).");
		float v;
		v = g_ao_strength; if (ui::slider("AO strength", &v, 0.0f, 1.5f, "%.2f")) g_ao_strength = v;
		ui::tip("How much it darkens. FC6's own occlusion stays on, so 1 can look heavy.");
		v = g_ao_radius; if (ui::slider("AO radius", &v, 0.2f, 10.0f, "%.1f m")) g_ao_radius = v;
		ui::tip("How far a surface can be and still occlude. Small = contact shadows, large = whole rooms and alleys.");
		v = static_cast<float>(g_ao_rays); if (ui::slider("AO rays", &v, 1.0f, 8.0f, "%.0f per pixel")) g_ao_rays = static_cast<int>(v + 0.5f);
		ui::tip("More = cleaner in motion, costs more. 1 or 2 is enough with the denoiser.");
	}

	{
		bool fine = g_ao_fine != 0;
		if (ui::check("Small cracks", &fine)) { g_ao_fine = fine ? 1 : 0; logf("[settings] Small cracks: %s", fine ? "on" : "off"); }
		ui::tip("Darkens cracks and grooves a few cm wide, also those that exist only in a surface's bump texture: planks, bricks,\n"
			"rock, stitching. Short rays through the world find the first kind, so it doesn't change with where you look. No noise.\n"
			"Works on its own, and with the GI at any resolution. Fades out with distance.");
		float v = g_ao_fine_strength;
		if (fine) { if (ui::slider("Crack strength", &v, 0.0f, 1.5f, "%.2f")) g_ao_fine_strength = v; }
		if (taa != 4 && fine) ui::color(1.0f, 0.8f, 0.3f, "Small cracks need DLSS or FSR (Upscaler above).");
	}

	// ocean
	ui::section("Ocean reflections (ray traced)");
	{
		static const char *const items[] = { "Off", "On", "Reflection only (debug view)" };
		int wm = g_water_mode;
		if (ui::combo("Ocean, lakes and rivers", &wm, items, 3)) { g_water_mode = wm; logf("[settings] Ocean reflections: %s", items[wm]); }
		ui::tip("Traces the reflection of the sea, lakes and rivers against the game's ray tracing scene and blends it in by angle (Fresnel).\nNeeds Ray Reconstruction, DLSS or FSR. Hotkey: Shift+F10.");
		if (taa != 4 && g_water_mode != 0) ui::color(1.0f, 0.8f, 0.3f, "Ocean reflections need DLSS or FSR (Upscaler above).");
		water_stats ws;
		{ std::lock_guard<std::mutex> lock(rr.m); ws = g_wstat; }
		if (g_water_mode != 0)
		{
			if (ws.frame == 0 || g_present_count.load() > ws.frame + 30) ui::dim("Sea level: waiting for the first ocean pass");
			else if (!ws.valid) ui::color(1.0f, 0.8f, 0.3f, "Sea level: not found yet - look at a shoreline (%u water pixels, %u shore samples, needs 150)", ws.over, ws.peak);
			else ui::color(0.45f, 0.9f, 0.5f, "Sea level %.2f m (%s), %u ocean pixels", ws.level, g_sea_manual.load() ? "set by hand" : "detected", ws.pixels);
		}
		float v;
		v = g_water_strength; if (ui::slider("Ocean strength", &v, 0.0f, 1.0f, "%.2f")) g_water_strength = v;
		ui::tip("1 = the reflection is fully ray traced; lower keeps more of the game's own water reflection.");
		v = g_water_waves; if (ui::slider("Ocean waves", &v, 0.0f, 0.3f, "%.3f")) g_water_waves = v;
		ui::tip("How steep the animated waves are (they bend the reflection). 0 = flat.\nFar away, waves too small to see turn into blur instead of shimmering.");
		v = g_water_rough; if (ui::slider("Ocean roughness", &v, 0.0f, 0.3f, "%.3f")) g_water_rough = v;
		ui::tip("Extra blur from ripples smaller than the waves. 0 = a perfect mirror between waves.");
		v = g_water_ray; if (ui::slider("Ocean ray length", &v, 100.0f, 5000.0f, "%.0f m")) g_water_ray = v;
		ui::tip("How far reflected rays look for islands, boats and buildings. Past it: sky.");
		bool manual = g_sea_manual.load() != 0;
		if (ui::check("Set sea level by hand", &manual))
		{
			g_sea_manual = manual ? 1 : 0;
			if (manual && ws.valid) g_sea_level = ws.level;   // start from the detected level
			else if (manual && g_sea_level.load() < 250.0f) g_sea_level = 291.0f;   // FC6's sea (measured)
		}
		ui::tip("Normally found automatically from where the game draws water. Use this if detection fails.");
		if (manual) { v = g_sea_level; if (ui::slider("Sea level", &v, 250.0f, 330.0f, "%.2f m")) g_sea_level = v; }
		v = g_water_haze; if (ui::slider("Water haze distance", &v, 500.0f, 30000.0f, "%.0f m")) g_water_haze = v;
		ui::tip("Far water lies behind haze, so its reflection fades: to about a third at this distance. Lower it if water near the horizon looks too clear.");
		v = g_water_caus; if (ui::slider("Caustics", &v, 0.0f, 2.0f, "%.2f")) g_water_caus = v;
		ui::tip("Sunlight focused by the waves into bright lines on the ground of shallow water, where the sun reaches it. 0 = off.");
		v = g_water_murk; if (ui::slider("Underwater GI fade", &v, 0.0f, 4.0f, "%.2f")) g_water_murk = v;
		ui::tip("How quickly GI fades through water (red first, then green and blue): under the surface, and when\nyou're under water. 0 = no fade. Uses the sea level, so it needs Ocean on.");
		if (ui::button("Reset ocean")) { g_water_strength = 1.0f; g_water_waves = 0.05f; g_water_rough = 0.015f; g_water_ray = 1500.0f; g_water_murk = 1.0f; g_water_haze = 5000.0f; g_water_caus = 0.7f; }
	}

#ifndef FC6_RELEASE
	// debug
	if (g_ui->CollapsingHeader("Debug", 0))
	{
		static const char *views[MODE_COUNT];
		for (int i = 0; i < MODE_COUNT; ++i) views[i] = mode_name(i);
		int m = g_mode;
		if (ui::combo("Debug view", &m, views, MODE_COUNT)) { g_mode = m; logf("[settings] View: %s", mode_name(m)); }
		ui::tip("Hotkey: F9.");
		static const char *const masks[] = { "All (0xFF)", "0x01 only", "0x02 only", "Everything else (0xFC)" };
		int k = g_mask_idx;
		if (ui::combo("BVH instance mask", &k, masks, 4)) g_mask_idx = k;
		bool older = g_older != 0;
		if (ui::check("Use the older camera slot", &older)) g_older = older ? 1 : 0;
		if (ui::button("Dump G-buffer + reflections (F5)")) { g_refl_want = true; g_req_gbuf = true; g_req_masks = true; g_mask_wanted = true; logf("[settings] Dump requested."); }
		g_ui->SameLine(0.0f, -1.0f);
		if (ui::button("Trace one frame (F2)")) { g_trace_armed = true; logf("[settings] Tracing the next frame."); }
	}
#endif
	g_ui->Spacing();
	ui::dim("Saved to ReShade.ini [FC6_RTGI]. Hotkeys: F3 upscaler, F4 reflections, F10 GI, Shift+F10 ocean.");
}

// Call after reshade::register_addon. Without a matching ReShade (add-on build, ImGui 1.92.5), the window is
// skipped and the hotkeys still work.
static void settings_init()
{
	settings_load();
	const auto fn = reinterpret_cast<const void *(*)(uint32_t)>(GetProcAddress(reshade::internal::get_reshade_module_handle(), "ReShadeGetImGuiFunctionTable"));
	g_ui = fn ? static_cast<const imgui_function_table_19250 *>(fn(19250)) : nullptr;
	if (g_ui) reshade::register_overlay("FC6 RTGI", draw_settings);
	else logf("[settings] This ReShade has no ImGui 1.92.5 table: no settings window (hotkeys still work).");
}
static void settings_shutdown()
{
	if (g_ui) reshade::unregister_overlay("FC6 RTGI", draw_settings);
}
