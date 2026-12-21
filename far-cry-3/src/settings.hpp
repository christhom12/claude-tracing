// Settings: one table drives ReShade.ini (section [CLAUDETRACING_DX11]), the window and the defaults.
// To add an option, add a variable and one line in g_options. Same form as the Far Cry 6 and NMS add-ons.
#pragma once
#include <imgui.h>
#include <reshade.hpp>
#include <algorithm>
#include <atomic>
#include <cstring>
#include <string>

static const char *const CFG = "CLAUDETRACING_DX11";

struct cfg_t
{
	// HDR output
	int hdr_on = 1, hdr_format = 0, game_gamma = 0;
	float peak_nits = 1500, paper_white = 203;
	// memory log
	float log_interval = 5;
	int burst_mb = 64, spill_mb = 32;
	// frame capture
	int trace_frames = 1;
	// keys (virtual key codes)
	int key_trace = 0x71;
};
static cfg_t cfg;
static cfg_t cfg_default;   // the game's profile adjusts a few defaults before settings_load

enum opt_kind { OPT_CHECK, OPT_INT, OPT_FLOAT, OPT_KEY, OPT_LIST };   // OPT_LIST: fmt holds the choices, split by |
struct option
{
	const char *section, *key, *label;
	opt_kind kind; void *value; const void *def;
	float lo, hi; const char *fmt; const char *tip; bool restart;
};
#define OPT(sec, key, label, kind, member, lo, hi, fmt, tip, restart) { sec, key, label, kind, &cfg.member, &cfg_default.member, lo, hi, fmt, tip, restart }
static const option g_options[] = {
	OPT("HDR output", "HdrOn", "HDR output", OPT_CHECK, hdr_on, 0, 1, "", "Turns the game's swap chain into an HDR one. Until the game's own tonemap is replaced by ACES, the game's SDR picture is shown at paper white.", true),
	OPT("HDR output", "HdrFormat", "Signal", OPT_LIST, hdr_format, 0, 1, "HDR10 (PQ, 10-bit)|scRGB (16-bit float)", "HDR10: what most displays take. scRGB: Windows converts it; finer steps, more memory.", true),
	OPT("HDR output", "PeakNits", "Peak brightness", OPT_FLOAT, peak_nits, 400, 10000, "%.0f nits", "Of your display. Nothing is sent brighter than this.", false),
	OPT("HDR output", "PaperWhite", "Paper white", OPT_FLOAT, paper_white, 80, 500, "%.0f nits", "How bright SDR white (menus, the HUD, until ACES is in: the whole picture) is shown. 203 is the standard.", false),
	OPT("HDR output", "GameGamma", "The game's curve", OPT_LIST, game_gamma, 0, 1, "sRGB|Gamma 2.2", "How the game's SDR picture is decoded. Most PC games of the DX11 era were made on 2.2 displays: try both on dark scenes.", false),

	OPT("Memory log", "LogInterval", "Write a line every", OPT_FLOAT, log_interval, 1, 60, "%.0f s", "RAM, address space, video memory, what moved into system RAM, and what the game made and freed.", false),
	OPT("Memory log", "BurstMb", "Burst: the game makes more than", OPT_INT, burst_mb, 8, 1024, "%d MB in a second", "Then everything it made in that second is listed (size, format, use). Catches the map and cutscene bursts.", false),
	OPT("Memory log", "SpillMb", "Spill: system RAM use grows by", OPT_INT, spill_mb, 8, 1024, "%d MB in a second", "Video memory moved into system RAM because the card is full. Listed the same way.", false),

	OPT("Frame capture", "TraceFrames", "Frames per capture", OPT_INT, trace_frames, 1, 8, "%d", "Each frame's passes go into claudetracingdx11_frame_N.txt next to the add-on, with the tonemap candidates marked.", false),
	OPT("Frame capture", "KeyTrace", "Key", OPT_KEY, key_trace, 0, 0, "", nullptr, false),
};
#undef OPT

static std::atomic<bool> g_needs_restart{ false };

static void option_save(const option &o)
{
	if (o.kind == OPT_FLOAT) reshade::set_config_value(nullptr, CFG, o.key, *static_cast<float *>(o.value));
	else reshade::set_config_value(nullptr, CFG, o.key, *static_cast<int *>(o.value));
	if (o.restart) g_needs_restart = true;
}
static void settings_load()
{
	for (const option &o : g_options)
	{
		if (o.kind == OPT_FLOAT)
		{
			float v;
			if (reshade::get_config_value(nullptr, CFG, o.key, v) && v == v) *static_cast<float *>(o.value) = std::clamp(v, o.lo, o.hi);
		}
		else if (o.kind == OPT_KEY)
		{
			int v;
			if (reshade::get_config_value(nullptr, CFG, o.key, v) && v >= 0x70 && v <= 0x7B) *static_cast<int *>(o.value) = v;
		}
		else
		{
			int v;
			if (reshade::get_config_value(nullptr, CFG, o.key, v)) *static_cast<int *>(o.value) = std::clamp(v, static_cast<int>(o.lo), static_cast<int>(o.hi));
		}
	}
}
static void settings_reset()
{
	for (const option &o : g_options)
	{
		if (memcmp(o.value, o.def, 4) == 0) continue;
		memcpy(o.value, o.def, 4);
		option_save(o);
	}
}
static void settings_draw()
{
	const char *section = nullptr;
	bool open = false;
	for (const option &o : g_options)
	{
		if (section == nullptr || strcmp(section, o.section) != 0)
		{
			section = o.section;
			open = ImGui::CollapsingHeader(section, ImGuiTreeNodeFlags_DefaultOpen);
		}
		if (!open) continue;
		bool changed = false;
		switch (o.kind)
		{
		case OPT_CHECK: { bool b = *static_cast<int *>(o.value) != 0; changed = ImGui::Checkbox(o.label, &b); if (changed) *static_cast<int *>(o.value) = b; break; }
		case OPT_LIST: { std::string items = o.fmt; for (char &c : items) if (c == '|') c = 0; items += '\0'; changed = ImGui::Combo(o.label, static_cast<int *>(o.value), items.c_str()); break; }
		case OPT_INT: changed = ImGui::SliderInt(o.label, static_cast<int *>(o.value), static_cast<int>(o.lo), static_cast<int>(o.hi), o.fmt, ImGuiSliderFlags_AlwaysClamp); break;
		case OPT_FLOAT: changed = ImGui::SliderFloat(o.label, static_cast<float *>(o.value), o.lo, o.hi, o.fmt, ImGuiSliderFlags_AlwaysClamp); break;
		case OPT_KEY:
		{
			static const char *const keys[] = { "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12" };
			int k = *static_cast<int *>(o.value) - 0x70;
			changed = ImGui::Combo(o.label, &k, keys, 12);
			if (changed) *static_cast<int *>(o.value) = k + 0x70;
			break;
		}
		}
		if (o.tip != nullptr || o.restart) ImGui::SetItemTooltip("%s%s", o.tip ? o.tip : "", o.restart ? "\nTakes effect at the next start of the game." : "");
		if (changed) option_save(o);
	}
}
