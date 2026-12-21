// What the add-on needs to know about a shader of the game, read from the names No Man's Sky leaves in its SPIR-V:
// byte offsets of members in the uniform block, bindings of textures, whether it writes colours. No hashes: these survive game updates.
#pragma once
#include <cstdint>
#include <cstring>
#include <string>
#include <unordered_map>
#include <vector>

struct shader_facts
{
	int world = -1, flags = -1, skin_row = -1;               // offsets in set 0, binding 0; -1: not there
	int inv_proj = -1, inv_view = -1, view_pos = -1, clip = -1, sun_dir = -1, sun_col = -1, prev_vp = -1, vp = -1, dejitter = -1, aa = -1, offset = -1, probe_blend = -1, probe_near = -1, world_up = -1, planet = -1, planets = -1, fog_fade = -1;
	bool instanced = false, skinned = false, writes = false, ambient = false, sun = false, lamps = false, water = false; int8_t w_depth = -1, w_mask = -1, w_refl = -1;
	int8_t diffuse = -1, gbuf[7] = { -1, -1, -1, -1, -1, -1, -1 }, orig = -1, bins = -1, env[4] = { -1, -1, -1, -1 };   // bindings in set 1
};

static shader_facts spirv_facts(const uint32_t *w, size_t n)
{
	shader_facts f;
	if (n < 5 || w[0] != 0x07230203) return f;
	struct member { std::string name; uint32_t type = 0; int off = -1; };
	std::unordered_map<uint32_t, std::vector<member>> st; std::unordered_map<uint32_t, std::string> names; std::unordered_map<uint32_t, uint32_t> ptr, bind, set, loc;
	struct var { uint32_t id, type, cls; }; std::vector<var> vars;
	const auto mem = [&st](uint32_t s, uint32_t i) -> member & { auto &v = st[s]; if (v.size() <= i) v.resize(i + 1); return v[i]; };
	const auto str = [](const uint32_t *p, uint32_t words) { const char *c = reinterpret_cast<const char *>(p); return std::string(c, strnlen(c, words * 4)); };
	for (size_t i = 5; i < n; )
	{
		const uint32_t len = w[i] >> 16, op = w[i] & 0xFFFF; const uint32_t *a = w + i + 1;
		if (!len || i + len > n || op == 54) break;   // the functions aren't needed
		if (op == 5 && len > 2) names[a[0]] = str(a + 1, len - 2);
		else if (op == 6 && len > 3 && a[1] < 1024) mem(a[0], a[1]).name = str(a + 2, len - 3);
		else if (op == 71 && len == 4) { if (a[1] == 33) bind[a[0]] = a[2]; else if (a[1] == 34) set[a[0]] = a[2]; else if (a[1] == 30) loc[a[0]] = a[2]; }
		else if (op == 72 && len == 5 && a[2] == 35 && a[1] < 1024) mem(a[0], a[1]).off = static_cast<int>(a[3]);
		else if (op == 30) for (uint32_t k = 0; k + 2 < len && k < 1024; ++k) mem(a[0], k).type = a[1 + k];
		else if (op == 32) ptr[a[0]] = a[2];
		else if (op == 59) vars.push_back({ a[1], a[0], a[2] });
		i += len;
	}
	struct want { const char *name; int *to; };
	const want wants[] = { { "gWorldMat4", &f.world }, { "gDynamicFlags", &f.flags }, { "guSkinMatrixRowOffset", &f.skin_row }, { "gInverseProjectionMat4", &f.inv_proj }, { "gInverseViewMat4", &f.inv_view },
		{ "gViewPositionVec3", &f.view_pos }, { "gClipPlanesVec4", &f.clip }, { "gLightDirectionVec4", &f.sun_dir }, { "gLightColourVec4", &f.sun_col }, { "gPrevViewProjectionMat4", &f.prev_vp }, { "gViewProjectionMat4", &f.vp },
		{ "gDeJitterVec4", &f.dejitter }, { "giAntiAliasingIndex", &f.aa }, { "gRenderOffsetVec3", &f.offset },
		{ "gProbeBlendDataVec4", &f.probe_blend }, { "gProbeNearPosVec4", &f.probe_near }, { "gInverseWorldUpMat4", &f.world_up }, { "gPlanetPositionVec4", &f.planet }, { "gaPlanetPositionsVec4", &f.planets }, { "gFogFadeHeightsVec4", &f.fog_fade } };
	const auto walk = [&](auto &&self, uint32_t s, int base, int depth) -> void
	{
		const auto it = st.find(s);
		if (it == st.end() || depth > 4) return;
		for (const member &m : it->second)
		{
			if (m.off < 0) continue;
			for (const want &x : wants) if (*x.to < 0 && m.name == x.name) *x.to = base + m.off;
			self(self, m.type, base + m.off, depth + 1);
		}
	};
	bool spec_ao = false, near_env = false, shadow = false, g0u = false, g1u = false, buf0 = false, lamp_data = false, inst0 = false, inst1 = false;
	for (const var &v : vars)
	{
		const std::string &nm = names[v.id];
		const uint32_t b = bind.count(v.id) ? bind[v.id] : 99, s = set.count(v.id) ? set[v.id] : 99;
		if (v.cls == 3 && loc.count(v.id)) f.writes = true;
		if (v.cls == 2 && s == 0 && b == 0) walk(walk, ptr[v.type], 0, 0);
		if (nm.rfind("gaSkinMatrixRows", 0) == 0) f.skinned = true;
		if (nm.rfind("gaPerInstanceData", 0) == 0 && s == 3 && b == 0) inst0 = true;
		if (nm.rfind("gaInstanceIndirection", 0) == 0 && s == 3 && b == 1) inst1 = true;
		if (s == 3 && b == 0 && nm.rfind("gaSpotlightsData", 0) == 0) lamp_data = true;
		if (s != 1 || b > 100) continue;
		const int8_t k = static_cast<int8_t>(b);
		if (nm == "gWaterDepth") f.w_depth = k; else if (nm == "gWaterMask") f.w_mask = k; else if (nm == "gReflBlendedMap") f.w_refl = k; else if (nm == "gWaterPlanePosition") f.water = true;
		if (nm == "gDiffuseMap") f.diffuse = k;
		else if (nm == "gBufferMap") { f.gbuf[0] = k; buf0 = true; }
		else if (nm.size() == 11 && nm.rfind("gBuffer", 0) == 0 && nm[7] >= '1' && nm[7] <= '6' && nm.compare(8, 3, "Map") == 0) f.gbuf[nm[7] - '0'] = k;
		else if (nm == "gBuffer1uMap") { f.orig = k; g1u = true; }
		else if (nm == "gBuffer0uMap") g0u = true;
		else if (nm == "gLightBins") f.bins = k;
		else if (nm == "gSpecEnvMap") f.env[0] = k; else if (nm == "gSpecEnvNearMap") f.env[1] = k; else if (nm == "gDiffEnvMap") f.env[2] = k; else if (nm == "gDiffEnvNearMap") f.env[3] = k;
		spec_ao |= nm == "gSpecAoMap"; near_env |= nm == "gDiffEnvNearMap"; shadow |= nm == "gShadowMap";
	}
	f.instanced = inst0 && inst1;
	if (!(g0u && g1u && !buf0)) f.orig = -1;
	f.ambient = spec_ao && near_env && f.gbuf[6] >= 0 && f.inv_proj >= 0;
	f.lamps = lamp_data && f.bins >= 0 && f.gbuf[0] >= 0 && f.gbuf[2] >= 0 && f.gbuf[4] >= 0 && f.diffuse < 0 && !f.ambient;
	f.sun = shadow && f.gbuf[0] >= 0 && f.gbuf[4] >= 0 && f.diffuse < 0 && f.inv_proj >= 0;
	f.water = f.water && f.w_depth >= 0 && f.w_mask >= 0 && !shadow && !f.lamps;
	return f;
}
