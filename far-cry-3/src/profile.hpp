// Per-game profiles. The framework itself knows no game; a profile holds only what each game needs
// identified: which exe, what its frame looks like (found with the frame capture), and its fixes.
// Unknown games get the generic profile: memory log, HDR output and frame capture still work.
#pragma once
#include <cstdint>
#include <cwchar>

struct game_profile
{
	const wchar_t *exe;        // lower case file name; nullptr = generic
	const char *name;
	const char *notes;         // shown in the window
	float paper_white;         // default for this game
	int game_gamma;            // 0 sRGB, 1 gamma 2.2
	uint32_t tonemap_ps;       // CRC32 of the tonemap pixel shader; 0 = not found yet. [CLAUDETRACING_DX11] TonemapShader overrides it
	bool large_address_aware;  // the exe has the flag (more than 2 GB for a 32-bit game)
};

static const game_profile g_profiles[] = {
	{ L"farcry3_d3d11.exe", "Far Cry 3 (DX11)",
	  "32-bit Dunia engine. Known: VRAM bursts on the map and in cutscenes (cutscenes locked to 30 fps). Tonemap pass: not found yet, take a frame capture.",
	  203, 1, 0, false },
};
static const game_profile g_generic = { nullptr, "Any DX11 game", "No profile for this game yet: memory log, HDR output and frame capture work.", 203, 0, 0, false };

static const game_profile &profile_for(const wchar_t *exe_lower)
{
	for (const game_profile &p : g_profiles)
		if (wcscmp(p.exe, exe_lower) == 0) return p;
	return g_generic;
}
