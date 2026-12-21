// FC6 RTGI - Phase 1 add-on: debug ray tracing against Far Cry 6's own TLAS.
//
// Traces inline ray queries from the camera against the game's scene BVH and draws a debug view
// over the final image. It proves that the BVH is usable from outside the game, tells which
// coordinate space it is in, and shows what is (or isn't) inside it, foliage in particular.
//
// Hotkeys (in game):
//   F9  cycle view: off -> match -> instance colours -> AO -> hit distance -> hybrid AO -> G-buffer -> off
//   F8  TLAS space: absolute world <-> camera-relative
//   F7  camera slot: newest <-> older (in case FC6's CPU runs a frame ahead)
//   F6  BVH instance mask: all -> 0x01 only -> 0x02 only -> everything else
//   F5  G-buffer analysis (also runs automatically): logs which channels hold the normal, plus channel stats
//   View 5 (hybrid AO) adds a screen-space trace: the fallback for characters, vegetation and fences.
//
// All GPU work runs in this add-on's own D3D12 command list, submitted on the game's graphics queue
// at Present, so the game's own command lists and pipeline state are never touched.
// Output: fc6_rtgi.log next to this .addon64 file.

#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d12.h>
#include <reshade/reshade.hpp>
#include "matrix_scan.hpp"
#include "camera_dump.hpp"
#include "p1_trace_cs.h"
#include "p1_probe_cs.h"
#include "p1_copy_depth_cs.h"
#include "p1_gbuf_cs.h"
#include "p1_mv_clear_cs.h"
#include "p1_mv_snap_cs.h"
#include "p1_mv_moved_cs.h"
#include "p1_motion_cs.h"
#include "p1_refl_clean_cs.h"
#include "gbuffer_decode.hpp"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <string>
#include <unordered_map>
#include <vector>

#pragma comment(lib, "d3d12.lib")

using namespace reshade::api;

extern "C" __declspec(dllexport) const char *NAME = "FC6 RTGI Phase 1";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
	"Ray-traced global illumination, reflections, shadows and modern upscalers for Far Cry 6. Log: fc6_rtgi.log.";

// ---------------------------------------------------------------------------------------------------
// Logging
// ---------------------------------------------------------------------------------------------------
static std::mutex g_log_mutex;
static FILE *g_log = nullptr;

static std::wstring g_dir;   // folder of the add-on (the game's bin folder)

static void log_open(HMODULE module)
{
	wchar_t path[MAX_PATH] = {};
	GetModuleFileNameW(module, path, MAX_PATH);
	std::wstring p(path);
	g_dir = p.substr(0, p.find_last_of(L"\\/") + 1);
	p = g_dir + L"fc6_rtgi.log";
	g_log = _wfsopen(p.c_str(), L"w", _SH_DENYWR);
}

static bool g_log_hold = false;   // during the 5-second report: one write at its end instead of one per line
static void logf(const char *fmt, ...)
{
	if (g_log == nullptr)
		return;
	std::lock_guard<std::mutex> lock(g_log_mutex);
	va_list args;
	va_start(args, fmt);
	vfprintf(g_log, fmt, args);
	va_end(args);
	fputc('\n', g_log);
	if (!g_log_hold) fflush(g_log);
}

// ReShade usage flags mostly equal D3D12 states; the exceptions are handled here.
static D3D12_RESOURCE_STATES to_d3d12(resource_usage u)
{
	uint32_t v = static_cast<uint32_t>(u);
	if (v & 0x80000000u)
		return D3D12_RESOURCE_STATE_COMMON;   // general / present
	if (v & 0x8000u)
		v = (v & ~0x8000u) | D3D12_RESOURCE_STATE_VERTEX_AND_CONSTANT_BUFFER;
	return static_cast<D3D12_RESOURCE_STATES>(v);
}

// ---------------------------------------------------------------------------------------------------
// Game state tracked from events
// ---------------------------------------------------------------------------------------------------
struct tlas_build { uint64_t tlas_va = 0, inst_va = 0; uint32_t count = 0; uint64_t seq = 0, fence = 0, frame = 0; };

static std::mutex g_mutex;                                       // guards everything in this block
static std::unordered_map<uint64_t, std::vector<tlas_build>> g_pending_builds;   // per command list
// Tracked game resources: 0 = main depth, 1..4 = G-buffer targets. Their D3D12 state is followed in
// submission order (recorded per command list, committed when the list is executed).
static constexpr int TRACKED = 5;
struct pending_states { resource_usage u[TRACKED] = {}; uint8_t set = 0; };
static std::unordered_map<uint64_t, pending_states> g_pending_states;            // per command list
static std::deque<tlas_build> g_builds;                          // submitted, oldest first
static uint64_t g_build_seq = 0;
static ID3D12CommandQueue *g_compute_queue = nullptr;
static std::unordered_map<uint64_t, uint32_t> g_tlas_seen;        // va -> times built
static uint32_t g_tlas_freed_logged = 0;
// FC6's small TLASes (under 1000 instances): candidates for characters and vehicles, which the main one may lack
struct small_tlas { uint64_t inst_va = 0; uint32_t count = 0, builds = 0, builds_win = 0; bool gfx = false; uint64_t frame = 0; };
static std::unordered_map<uint64_t, small_tlas> g_small;           // va -> latest build
static std::unordered_map<uint64_t, std::vector<tlas_build>> g_pending_small;   // per command list
static uint32_t g_small_logged = 0;
static std::atomic<uint64_t> g_tracked[TRACKED];               // ID3D12Resource* handles
// FC6's render size, from its main depth buffer. Not always the output size: FC6 renders cutscenes (and
// sometimes the game after them) at 1.5x, e.g. 3840x2160 into a 2560x1440 swap chain.
static std::atomic<uint32_t> g_render_w{ 0 }, g_render_h{ 0 };
// Frames presented (g_frame without the lock) and the last frame Ray Reconstruction actually ran in.
static std::atomic<uint64_t> g_present_count{ 0 }, g_rr_eval_frame{ 0 };
static bool rr_running() { const uint64_t e = g_rr_eval_frame.load(std::memory_order_relaxed); return e != 0 && e + 3 >= g_present_count.load(std::memory_order_relaxed); }

// Early G-buffer copy. FC6 reuses some G-buffer memory after lighting (RT2 is garbage by Present), so the
// targets are copied into our own textures inside FC6's command list, right after the barrier that ends the
// G-buffer pass (render target -> shader read). Barriers and copies change no pipeline state, so this is safe.
static std::atomic<bool> g_early_wanted{ false };                  // only while a view is on or F5 is pending
static std::atomic<uint32_t> g_early_armed{ 0 };                 // bit i: target i not copied yet this frame
static std::unordered_map<uint64_t, uint32_t> g_pending_early;    // per command list: targets copied
static uint32_t g_early_done = 0;                                  // targets copied by submitted lists
static bool early_copy(command_list *cl, int i, uint64_t res, D3D12_RESOURCE_STATES now);   // defined after gpu_state
static std::atomic<uint32_t> g_rr_armed{ 0 };                    // Ray Reconstruction: RT0 / RT1 not copied yet this frame
static bool rr_gb_copy(command_list *cl, int i, uint64_t res, D3D12_RESOURCE_STATES now);   // rr.hpp
static bool rr_active();
static std::atomic<uint64_t> g_gbuf_frame{ ~0ull }, g_two_views_frame{ ~0ull };   // last frame with a G-buffer pass / with two
static void ent_on_execute(command_queue *queue, command_list *cl, uint64_t present);   // entities.hpp
static void gi_on_rays(command_list *cl);                          // rr.hpp
// Character-mask hunt: FC6's stencil, the TAA's R8 mask (2nd target of the forward pass) and the half-res RG8
// its TAA reads, copied into one buffer for F9 view 9 and the F5 mask dump.
static std::atomic<bool> g_mask_wanted{ false };
static std::atomic<uint64_t> g_mask_r8{ 0 };
static std::atomic<uint32_t> g_mask_seen{ 0 };     // bit 1: R8 copied, bit 2: RG8 copied (ever)
static std::atomic<bool> g_req_masks{ false };
static void mask_on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv);
static void mask_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *olds, const resource_usage *news);
static void pmask_on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv);   // after post_taa.hpp
static void pmask_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *news);
static std::atomic<bool> g_refl_want{ false };                    // F5: capture FC6's reflection chain this frame
// F4: what FC6's lighting gets as its reflection: 0 = FC6's denoised result (unchanged), 1 = the raw rays
// (FC6's denoiser bypassed: the input Ray Reconstruction will denoise), 2 = nothing (black, a test that we
// replace the right buffer).
static std::atomic<int> g_refl_mode{ 0 };   // F4: 0 FC6's denoiser, 1 raw, 2 black, 3 auto (raw while Ray Reconstruction runs)
// Upscaler for anti-aliasing mode 4: 0 DLSS Ray Reconstruction, 1 DLSS Super Resolution, 2 FSR
static std::atomic<int> g_upscaler{ 0 };
static int refl_mode_now();                    // the mode in effect (resolves 3); after post_taa.hpp
static std::atomic<uint32_t> g_refl_replaced{ 0 }, g_refl_missed{ 0 };
static bool refl_active() { return g_refl_want.load(std::memory_order_relaxed) || refl_mode_now() != 0; }
static void refl_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *olds, const resource_usage *news);
static void refl_on_reset(uint64_t cl);
static void refl_on_execute(uint64_t cl);
static void refl_on_destroy(uint64_t res);
static void taa_on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv);
static void taa_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *olds, const resource_usage *news);
static void taa_on_reset(command_list *cl);
static void taa_on_execute(command_queue *queue, command_list *cl);
static void taa_on_rays(command_list *cl, uint32_t w, uint32_t h);

static D3D12_RESOURCE_STATES g_tracked_state[TRACKED] = {};
static bool g_tracked_known[TRACKED] = {};
static uint64_t g_frame = 0;

static bool is_rgba8(format f) { return f == format::r8g8b8a8_typeless || f == format::r8g8b8a8_unorm || f == format::r8g8b8a8_unorm_srgb; }
static bool is_rg8(format f) { return f == format::r8g8_typeless || f == format::r8g8_unorm || f == format::r8g8_snorm || f == format::r8g8_uint; }

// G-buffer pass = 4 render targets RGBA8, RGBA8, RGBA8, RG8 plus depth. Its depth is the main depth.
static void on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv)
{
	taa_on_bind_rts(cl, count, rtvs, dsv);
#ifndef FC6_RELEASE
	if (g_mask_wanted.load(std::memory_order_relaxed)) mask_on_bind_rts(cl, count, rtvs, dsv);
#endif
	pmask_on_bind_rts(cl, count, rtvs, dsv);
	if (count != 4 || dsv.handle == 0)
		return;
	device *dev = cl->get_device();
	format f[4];
	for (uint32_t i = 0; i < 4; ++i)
	{
		if (rtvs[i].handle == 0) return;
		f[i] = dev->get_resource_desc(dev->get_resource_from_view(rtvs[i])).texture.format;
	}
	if (!(is_rgba8(f[0]) && is_rgba8(f[1]) && is_rgba8(f[2]) && is_rg8(f[3])))
		return;
	g_early_armed = g_early_wanted.load(std::memory_order_relaxed) ? 0xF : 0;
	g_rr_armed = rr_active() ? 3 : 0;
	resource r[TRACKED];
	r[0] = dev->get_resource_from_view(dsv);
	for (uint32_t i = 0; i < 4; ++i)
		r[i + 1] = dev->get_resource_from_view(rtvs[i]);
	bool changed = false;
	for (int i = 0; i < TRACKED; ++i)
		if (g_tracked[i].exchange(r[i].handle) != r[i].handle)
		{
			changed = true;
			std::lock_guard<std::mutex> lock(g_mutex);
			g_tracked_known[i] = false;
		}
	{
		// Two different full G-buffers in one frame = two views (opening a menu or the phone: the game and the 3D
		// menu scene). Depth and camera would be mixed up, so RR leaves such frames to FC6's TAA (rr_evaluate).
		const uint64_t f = g_present_count.load(std::memory_order_relaxed);
		if (g_gbuf_frame.exchange(f) == f && changed) g_two_views_frame = f;
	}
	if (changed)
	{
		const resource_desc d = dev->get_resource_desc(r[0]);
		if (d.texture.width != g_render_w.load() || d.texture.height != g_render_h.load())
		{
			if (g_render_w.load() != 0)
				logf("[gbuffer] Render size changed: %ux%u -> %ux%u.", g_render_w.load(), g_render_h.load(), d.texture.width, d.texture.height);
			g_render_w = d.texture.width; g_render_h = d.texture.height;
		}
		logf("[gbuffer] G-buffer pass found: depth res=%llx %ux%u, targets %llx %llx %llx %llx (formats %u %u %u %u).",
			static_cast<unsigned long long>(r[0].handle), d.texture.width, d.texture.height,
			static_cast<unsigned long long>(r[1].handle), static_cast<unsigned long long>(r[2].handle),
			static_cast<unsigned long long>(r[3].handle), static_cast<unsigned long long>(r[4].handle),
			static_cast<uint32_t>(f[0]), static_cast<uint32_t>(f[1]), static_cast<uint32_t>(f[2]), static_cast<uint32_t>(f[3]));
	}
}

static void on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *olds, const resource_usage *news)
{
	taa_on_barrier(cl, count, res, olds, news);
#ifndef FC6_RELEASE
	if (g_mask_wanted.load(std::memory_order_relaxed)) mask_on_barrier(cl, count, res, olds, news);
#endif
	pmask_on_barrier(cl, count, res, news);
	if (refl_active())
		refl_on_barrier(cl, count, res, olds, news);
	uint64_t h[TRACKED];
	bool any = false;
	for (int t = 0; t < TRACKED; ++t)
		any |= (h[t] = g_tracked[t].load(std::memory_order_relaxed)) != 0;
	if (!any)
		return;
	for (uint32_t i = 0; i < count; ++i)
		for (int t = 0; t < TRACKED; ++t)
			if (res[i].handle != 0 && res[i].handle == h[t])
			{
				std::lock_guard<std::mutex> lock(g_mutex);
				auto &p = g_pending_states[reinterpret_cast<uint64_t>(cl)];
				p.u[t] = news[i];
				p.set |= 1u << t;
			}
	// end of the G-buffer pass: a target leaves the render-target state
	if (g_rr_armed.load(std::memory_order_relaxed) != 0)
		for (uint32_t i = 0; i < count; ++i)
			for (int t = 1; t <= 2; ++t)
			{
				const uint32_t bit = 1u << (t - 1);
				if (res[i].handle == 0 || res[i].handle != h[t] || !(g_rr_armed.load() & bit)) continue;
				const D3D12_RESOURCE_STATES o = to_d3d12(olds[i]), n = to_d3d12(news[i]);
				if (!(o & D3D12_RESOURCE_STATE_RENDER_TARGET) || (n & D3D12_RESOURCE_STATE_RENDER_TARGET)) continue;
				if (rr_gb_copy(cl, t - 1, h[t], n)) g_rr_armed.fetch_and(~bit);
			}
	if (g_early_armed.load(std::memory_order_relaxed) == 0)
		return;
	for (uint32_t i = 0; i < count; ++i)
		for (int t = 1; t < TRACKED; ++t)
		{
			const uint32_t bit = 1u << (t - 1);
			if (res[i].handle == 0 || res[i].handle != h[t] || !(g_early_armed.load() & bit)) continue;
			const D3D12_RESOURCE_STATES o = to_d3d12(olds[i]), n = to_d3d12(news[i]);
			if (!(o & D3D12_RESOURCE_STATE_RENDER_TARGET) || (n & D3D12_RESOURCE_STATE_RENDER_TARGET)) continue;
			if (early_copy(cl, t - 1, h[t], n))
			{
				g_early_armed.fetch_and(~bit);
				std::lock_guard<std::mutex> lock(g_mutex);
				g_pending_early[reinterpret_cast<uint64_t>(cl)] |= bit;
			}
		}
}

static bool on_build_as(command_list *cl, acceleration_structure_type type, acceleration_structure_build_flags,
	uint32_t input_count, const acceleration_structure_build_input *inputs, resource, uint64_t,
	resource_view, resource_view dest, acceleration_structure_build_mode)
{
	if (type != acceleration_structure_type::top_level || input_count != 1 ||
		inputs[0].type != acceleration_structure_build_input_type::instances || inputs[0].instances.count < 1 ||
		inputs[0].instances.array_of_pointers)
		return false;
	const bool is_small = inputs[0].instances.count < 1000;
#ifdef FC6_RELEASE
	if (is_small) return false;   // only the debug build looks at those
#endif
	tlas_build b;
	b.tlas_va = dest.handle;    // D3D12: ReShade passes the acceleration structure's GPU address here
	b.count = inputs[0].instances.count;
	const auto &ins = inputs[0].instances;
	b.inst_va = ins.buffer.handle == 0 ? ins.offset
		: reinterpret_cast<ID3D12Resource *>(ins.buffer.handle)->GetGPUVirtualAddress() + ins.offset;
	std::lock_guard<std::mutex> lock(g_mutex);
	(is_small ? g_pending_small : g_pending_builds)[reinterpret_cast<uint64_t>(cl)].push_back(b);
	return false;
}

static void on_reset_cl(command_list *cl)
{
	taa_on_reset(cl);
	std::lock_guard<std::mutex> lock(g_mutex);
	g_pending_builds.erase(reinterpret_cast<uint64_t>(cl));
	g_pending_small.erase(reinterpret_cast<uint64_t>(cl));
	g_pending_states.erase(reinterpret_cast<uint64_t>(cl));
	g_pending_early.erase(reinterpret_cast<uint64_t>(cl));
	refl_on_reset(reinterpret_cast<uint64_t>(cl));
}

// Submission order: this is where recorded state becomes real queue state.
#include "framegen.hpp"
#include "framegen_dlss.hpp"
static void on_execute(command_queue *queue, command_list *cl)
{
	const uint64_t key = reinterpret_cast<uint64_t>(cl);
	taa_on_execute(queue, cl);
	fg_submitted(key);
	ent_on_execute(queue, cl, g_present_count.load(std::memory_order_relaxed));   // before FC6's lists of this batch run
	std::lock_guard<std::mutex> lock(g_mutex);
	if (auto it = g_pending_states.find(key); it != g_pending_states.end())
	{
		for (int t = 0; t < TRACKED; ++t)
			if (it->second.set & (1u << t))
			{
				g_tracked_state[t] = to_d3d12(it->second.u[t]);
				g_tracked_known[t] = true;
			}
		g_pending_states.erase(it);
	}
	refl_on_execute(key);
	if (auto it = g_pending_early.find(key); it != g_pending_early.end())
	{
		g_early_done |= it->second;
		g_pending_early.erase(it);
	}
	if (auto it = g_pending_small.find(key); it != g_pending_small.end())
	{
		const bool gfx = (static_cast<uint32_t>(queue->get_type()) & static_cast<uint32_t>(command_queue_type::graphics)) != 0;
		for (const tlas_build &b : it->second)
		{
			if (g_small.size() >= 64 && g_small.find(b.tlas_va) == g_small.end()) continue;
			small_tlas &t = g_small[b.tlas_va];
			if (t.builds == 0 && g_small_logged < 16)
			{
				++g_small_logged;
				logf("[tlas] Small TLAS va=%llx (%u instances, instance buffer va=%llx, %s queue)", static_cast<unsigned long long>(b.tlas_va),
					b.count, static_cast<unsigned long long>(b.inst_va), gfx ? "graphics" : "compute");
			}
			t.inst_va = b.inst_va; t.count = b.count; t.gfx = gfx; ++t.builds; ++t.builds_win; t.frame = g_frame;
		}
		g_pending_small.erase(it);
	}
	if (auto it = g_pending_builds.find(key); it != g_pending_builds.end())
	{
		for (tlas_build b : it->second)
		{
			b.seq = ++g_build_seq;
			b.frame = g_frame;
			if (g_tlas_seen[b.tlas_va]++ == 0)
			{
				logf("[tlas] New main TLAS va=%llx (%u instances, instance buffer va=%llx)",
					static_cast<unsigned long long>(b.tlas_va), b.count, static_cast<unsigned long long>(b.inst_va));
			}
			g_builds.push_back(b);
			if (g_builds.size() > 16) g_builds.pop_front();
		}
		g_pending_builds.erase(it);
		if ((static_cast<uint32_t>(queue->get_type()) & static_cast<uint32_t>(command_queue_type::graphics)) == 0)
		{
			auto *q = reinterpret_cast<ID3D12CommandQueue *>(queue->get_native());
			if (g_compute_queue != q)
			{
				g_compute_queue = q;
				logf("[tlas] Main TLAS is built on a compute queue (%p).", static_cast<void *>(q));
			}
		}
	}
}

// A TLAS is only traced if FC6 built it within the last 4 frames. In menus FC6 stops building and may free the
// acceleration-structure memory; tracing the last pre-menu TLAS afterwards was a GPU page fault (MMU fault).
static constexpr uint64_t TLAS_MAX_AGE = 4;
static bool tlas_fresh(uint64_t built_frame, uint64_t now_frame) { return built_frame + TLAS_MAX_AGE >= now_frame; }

static void on_destroy_resource(device *, resource res)
{
	refl_on_destroy(res.handle);
	if (res.handle != 0)
	{
		// a buffer holding a TLAS (or its instances) we know: forget those builds
		auto *r = reinterpret_cast<ID3D12Resource *>(res.handle);
		const D3D12_RESOURCE_DESC d = r->GetDesc();
		if (d.Dimension == D3D12_RESOURCE_DIMENSION_BUFFER)
		{
			const uint64_t lo = r->GetGPUVirtualAddress(), hi = lo + d.Width;
			const auto in = [&](uint64_t va) { return va >= lo && va < hi; };
			std::lock_guard<std::mutex> lock(g_mutex);
			size_t dropped = 0;
			for (auto it = g_builds.begin(); it != g_builds.end();)
				if (in(it->tlas_va) || in(it->inst_va)) { it = g_builds.erase(it); ++dropped; }
				else ++it;
			for (auto it = g_small.begin(); it != g_small.end();)
				if (in(it->first) || in(it->second.inst_va)) it = g_small.erase(it);
				else ++it;
			if (dropped && g_tlas_freed_logged < 8)
			{
				++g_tlas_freed_logged;
				logf("[tlas] FC6 freed a buffer holding %zu recent TLAS build(s); they won't be traced.", dropped);
			}
		}
	}
	for (int t = 0; t < TRACKED; ++t)
	{
		uint64_t expected = res.handle;
		if (res.handle != 0 && g_tracked[t].compare_exchange_strong(expected, 0) && t == 0)
			logf("[gbuffer] Main depth buffer destroyed (resize?). Waiting for the next G-buffer pass.");
	}
}

// ---------------------------------------------------------------------------------------------------
// Camera block (see README: 2-slot ring at +0x400 / +0x1400 of a persistently mapped upload buffer)
// ---------------------------------------------------------------------------------------------------
struct mapped_region { const uint8_t *ptr = nullptr; uint64_t size = 0; int ref = 0; };
static std::mutex g_map_mutex;
static std::unordered_map<uint64_t, mapped_region> g_regions;

static void on_map_buffer(device *dev, resource res, uint64_t, uint64_t, map_access, void **data)
{
	if (data == nullptr || *data == nullptr)
		return;
	const resource_desc d = dev->get_resource_desc(res);
	if (d.type != resource_type::buffer || d.heap != memory_heap::upload || d.buffer.size < 0x2000)
		return;
	std::lock_guard<std::mutex> lock(g_map_mutex);
	auto &r = g_regions[res.handle];
	if (r.ref == 0) { r.ptr = static_cast<const uint8_t *>(*data); r.size = d.buffer.size; }
	++r.ref;
}

static void on_unmap_buffer(device *, resource res)
{
	std::lock_guard<std::mutex> lock(g_map_mutex);
	auto it = g_regions.find(res.handle);
	if (it != g_regions.end() && --it->second.ref <= 0)
		g_regions.erase(it);
}

#include "camera_ring.hpp"   // get_camera

// ---------------------------------------------------------------------------------------------------
// Native D3D12 pass
//
// Per frame (slot k = frame % 3):
//   graphics queue, at Present: draw the newest FINISHED debug image onto the back buffer, then copy FC6's
//                               depth into depth_copy[k]; signal fence_g.
//   FC6's compute queue:        wait for fence_g, then trace into out[k]; signal fence_t.
// Running the trace on the queue that builds the TLAS means queue order guarantees the BVH is complete
// and that FC6's next rebuild starts only after the trace. The graphics queue never waits on compute,
// and the CPU only polls fences, so nothing can deadlock. Cost: the debug image is shown one frame late.
// ---------------------------------------------------------------------------------------------------
struct constants
{
	float inv_view[16], inv_proj[16], view_proj[16];
	float cam_pos[4], size[4];
	uint32_t mode[4];
	float params[4];
	uint32_t extra[4];   // x = instance probe stride, y/z = G-buffer sample grid
	float prev_view_proj[16];
	float jit[4];        // NDC jitter: xy now, zw last frame
	uint32_t motion[4];  // x = instances now, y = last frame, z = parity, w = bit 0 last frame valid
	uint32_t masks[4];   // mask buffer: x = full-res row pitch, y = R8 offset, z = RG8 offset, w = half-res row pitch
	uint32_t masks2[4];  // x = valid bits (1 stencil, 2 R8, 4 RG8)
};
static constexpr UINT CB_SLOT = 512;
static_assert(sizeof(constants) <= CB_SLOT, "constant slot");

static constexpr UINT RING = 3;
static constexpr UINT PROBE_MAX = 1024;          // instances read per probe (64 bytes each)
static constexpr UINT GB_GRID_W = 48, GB_GRID_H = 27;   // G-buffer samples (96 bytes each)
static constexpr UINT PROBE_BYTES = 128 * 1024;
static constexpr UINT MOTION_BYTES = 0x548000;   // see MOTION LAYOUT in p1_trace.hlsl
static constexpr UINT MOTION_STATS = 0x520000, MOTION_SNAP_MAX = 32768;
static constexpr int REFL_SLOTS = 6;   // 0 raw radiance, 1 hit distance (right after DispatchRays), 2..5 denoiser outputs
static constexpr UINT DESC_PER_SLOT = 9;         // game depth SRV, depth_copy UAV | depth_copy SRV, out UAV, 4 x G-buffer copy SRV

struct gpu_state
{
	bool ok = false, failed = false;
	ID3D12Device5 *dev = nullptr;
	ID3D12RootSignature *rs = nullptr;
	ID3D12PipelineState *pso_trace = nullptr, *pso_probe = nullptr, *pso_copy = nullptr, *pso_gbuf = nullptr;
	ID3D12PipelineState *pso_mv_clear = nullptr, *pso_mv_snap = nullptr, *pso_mv_moved = nullptr, *pso_motion = nullptr;
	// motion vectors: instance snapshots + match tables, per-slot motion textures, stats readback
	ID3D12Resource *motion_buf = nullptr, *mv[RING] = {}, *mv_rb = nullptr; uint32_t *mv_rb_ptr = nullptr;
	// small-TLAS probe: two reads of the same small TLAS a frame (or a few) apart
	ID3D12Resource *sp_buf = nullptr, *sp_rb = nullptr;
	// mask buffer: stencil (full res, 1 B) | R8 mask (full, 1 B) | RG8 (half, 2 B) | screen (full, 4 B), 256-byte rows
	ID3D12Resource *mask_buf = nullptr, *mask_rb = nullptr;
	UINT mk_pitch_f = 0, mk_pitch_h = 0, mk_pitch_s = 0; UINT64 mk_off_r8 = 0, mk_off_rg8 = 0, mk_off_scr = 0, mk_size = 0;
	bool mk_stencil = false; uint32_t mk_valid = 0; DXGI_FORMAT mk_scr_fmt = DXGI_FORMAT_UNKNOWN;
	UINT64 mk_fence = 0; bool mk_pending = false; uint64_t mk_req_frame = 0; uint32_t mk_count = 0, mk_rg8_logged = 0; float mk_cam[3] = {};
	int sp_phase = 0; UINT64 sp_fence = 0; uint64_t sp_va = 0; size_t sp_rr = 0;
	uint32_t sp_count[2] = {}, sp_builds[2] = {}; uint64_t sp_frame[2] = {}; float sp_cam[2][3] = {}; bool sp_gfx = false;
	bool mv_stats_pending[RING] = {};
	uint32_t mv_parity = 0, mv_prev_count = 0; uint64_t mv_prev_frame = 0; camera_slot mv_prev_cam = {};
	ID3D12DescriptorHeap *heap = nullptr;
	UINT inc = 0;
	ID3D12Resource *out[RING] = {}, *depth_copy[RING] = {};
	UINT w = 0, h = 0; DXGI_FORMAT out_fmt = DXGI_FORMAT_UNKNOWN;
	ID3D12Resource *depth_bound = nullptr;
	ID3D12Resource *gb[RING][4] = {};          // copies of FC6's G-buffer targets
	ID3D12Resource *gb_early[4] = {};          // written inside FC6's own command list at the end of the G-buffer pass
	std::mutex early_mutex;                    // guards gb_early / gb_src against the recording threads
	std::vector<std::pair<uint64_t, ID3D12Resource *>> graveyard;   // old gb_early, released once FC6's lists are done with them
	uint64_t early_frames = 0, late_frames = 0, late_streak = 0;
	ID3D12Resource *gb_src[4] = {};            // the game resources they were created for
	bool gb_ready = false;
	ID3D12Resource *cb = nullptr; uint8_t *cb_ptr = nullptr;
	ID3D12Resource *probe_buf = nullptr, *probe_rb = nullptr;
	ID3D12CommandAllocator *alloc_g[RING] = {}, *alloc_c[RING] = {};
	ID3D12GraphicsCommandList4 *list_g = nullptr, *list_c = nullptr;
	ID3D12Fence *fence_g = nullptr, *fence_t = nullptr;
	UINT64 g_val = 0, t_val = 0;
	UINT64 gf[RING] = {}, tf[RING] = {};     // fence values of the last use of each slot
	uint64_t out_frame[RING] = {};            // frame each out[k] was traced for (0 = never)
	HANDLE evt = nullptr;
	// F5 dump: full-resolution G-buffer copies + depth, read back once and written to the fc6_rtgi_dump folder
	ID3D12Resource *dump_rb = nullptr;
	D3D12_PLACED_SUBRESOURCE_FOOTPRINT dump_fp[5] = {};
	UINT dump_rows[5] = {}; UINT64 dump_row_bytes[5] = {};
	bool dump_this = false; int dump_count = 0;
	camera_slot dump_cam = {};
	// F5 reflection capture readback
	ID3D12Resource *refl_rb = nullptr; UINT64 refl_rb_size = 0, refl_fence = 0;
	D3D12_PLACED_SUBRESOURCE_FOOTPRINT refl_fp[REFL_SLOTS] = {};
	UINT refl_rows[REFL_SLOTS] = {}; UINT64 refl_row_bytes[REFL_SLOTS] = {};
	uint32_t refl_mask = 0, refl_wait = 0; uint64_t refl_src[REFL_SLOTS] = {}; int refl_count = 0;
	bool probe_pending = false; UINT64 probe_fence = 0; uint32_t probe_count = 0, probe_stride = 1, probe_total = 0; int probe_kind = 0; float probe_cam[3] = {};
};
static gpu_state g;

static bool early_copy(command_list *cl, int i, uint64_t res, D3D12_RESOURCE_STATES now)
{
	std::lock_guard<std::mutex> lock(g.early_mutex);
	auto *src = reinterpret_cast<ID3D12Resource *>(res);
	if (!g.gb_early[i] || g.gb_src[i] != src)
		return false;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	D3D12_RESOURCE_BARRIER b[2] = {};
	for (auto &x : b) { x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; }
	const D3D12_RESOURCE_STATES src_state = (now & D3D12_RESOURCE_STATE_COPY_SOURCE) ? now : D3D12_RESOURCE_STATE_COPY_SOURCE;
	b[0].Transition.pResource = src; b[0].Transition.StateBefore = now; b[0].Transition.StateAfter = src_state;
	b[1].Transition.pResource = g.gb_early[i]; b[1].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON; b[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
	l->ResourceBarrier(src_state == now ? 1 : 2, src_state == now ? &b[1] : b);
	l->CopyResource(g.gb_early[i], src);
	std::swap(b[0].Transition.StateBefore, b[0].Transition.StateAfter);
	std::swap(b[1].Transition.StateBefore, b[1].Transition.StateAfter);
	l->ResourceBarrier(src_state == now ? 1 : 2, src_state == now ? &b[1] : b);
	return true;
}

// Copy one of FC6's mask textures into the mask buffer, inside FC6's own command list, right where it is finished.
static void mask_copy(command_list *cl, uint64_t res, D3D12_RESOURCE_STATES now, int which)
{
	std::lock_guard<std::mutex> lock(g.early_mutex);
	if (!g.mask_buf) return;
	auto *src = reinterpret_cast<ID3D12Resource *>(res);
	const D3D12_RESOURCE_DESC d = src->GetDesc();
	const UINT w = which == 1 ? g.w : g.w / 2, h = which == 1 ? g.h : g.h / 2;
	if (d.Dimension != D3D12_RESOURCE_DIMENSION_TEXTURE2D || d.Width != w || d.Height != h || d.SampleDesc.Count != 1) return;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	D3D12_RESOURCE_BARRIER b = {};
	b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	b.Transition.pResource = src; b.Transition.StateBefore = now; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
	const bool move = (now & D3D12_RESOURCE_STATE_COPY_SOURCE) == 0;
	if (move) l->ResourceBarrier(1, &b);
	D3D12_TEXTURE_COPY_LOCATION dst = {}, sl = {};
	dst.pResource = g.mask_buf; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
	dst.PlacedFootprint.Offset = which == 1 ? g.mk_off_r8 : g.mk_off_rg8;
	dst.PlacedFootprint.Footprint = { d.Format, w, h, 1, which == 1 ? g.mk_pitch_f : g.mk_pitch_h };
	sl.pResource = src; sl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; sl.SubresourceIndex = 0;
	l->CopyTextureRegion(&dst, 0, 0, 0, &sl, nullptr);   // the buffer is promoted from COMMON implicitly
	if (move) { std::swap(b.Transition.StateBefore, b.Transition.StateAfter); l->ResourceBarrier(1, &b); }
	g_mask_seen.fetch_or(which == 1 ? 2u : 4u);
}

// ---------------------------------------------------------------------------------------------------
// Reflection capture (F5). FC6's reflection DispatchRays writes a half-res R11G11B10F radiance and an R16F
// hit distance; a chain of filter passes then denoises them. Right after the DispatchRays we copy the raw
// pair, then every half-res R11G11B10F target that leaves the UAV state later in that command list
// (the denoiser's intermediate and final results). Copies only: no pipeline state is touched.
// ---------------------------------------------------------------------------------------------------
struct refl_cl
{
	std::vector<uint64_t> uav;          // resources whose last barrier in this list made them UAVs
	bool after_rays = false;            // copy the raw outputs at the next barrier
	uint64_t raw = 0, hit = 0; uint32_t w = 0, h = 0;
	int next = 2; uint32_t mask = 0; uint64_t src[REFL_SLOTS] = {};
	bool replaced = false;   // F4: FC6's denoised reflection overwritten this frame
};
struct res_info { uint32_t fmt = 0, w = 0, h = 0; };
static std::mutex g_refl_mutex;                                 // guards everything below
static std::unordered_map<uint64_t, refl_cl> g_refl_cl;
static std::unordered_map<uint64_t, res_info> g_res_info;
static ID3D12Resource *g_refl_tex[REFL_SLOTS] = {};
static uint32_t g_refl_done = 0, g_refl_rays = 0;
static uint64_t g_refl_src[REFL_SLOTS] = {};

static res_info info_of(device *dev, uint64_t h)
{
	if (auto it = g_res_info.find(h); it != g_res_info.end()) return it->second;
	res_info r;
	const resource_desc d = dev->get_resource_desc(resource{ h });
	if (d.type == resource_type::texture_2d) { r.fmt = static_cast<uint32_t>(d.texture.format); r.w = d.texture.width; r.h = d.texture.height; }
	g_res_info[h] = r;
	return r;
}
static bool is_r16(uint32_t f) { return f == static_cast<uint32_t>(format::r16_float) || f == static_cast<uint32_t>(format::r16_typeless); }
static bool is_r11g11b10(uint32_t f) { return f == static_cast<uint32_t>(format::r11g11b10_float); }

static void refl_copy(command_list *cl, refl_cl &st, int slot, uint64_t res, D3D12_RESOURCE_STATES now)
{
	auto *src = reinterpret_cast<ID3D12Resource *>(res);
	const D3D12_RESOURCE_DESC sd = src->GetDesc();
	ID3D12Resource *&dst = g_refl_tex[slot];
	if (dst)
	{
		const D3D12_RESOURCE_DESC dd = dst->GetDesc();
		if (dd.Width != sd.Width || dd.Height != sd.Height || dd.Format != sd.Format)
		{
			std::lock_guard<std::mutex> lock(g.early_mutex);
			g.graveyard.push_back({ g_frame, dst });
			dst = nullptr;
		}
	}
	if (!dst)
	{
		if (!g.dev) return;
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = sd.Width; d.Height = sd.Height; d.DepthOrArraySize = 1; d.MipLevels = 1;
		d.Format = sd.Format; d.SampleDesc.Count = 1;
		if (FAILED(g.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&dst))))
		{ dst = nullptr; return; }
	}
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	const D3D12_RESOURCE_STATES src_state = (now & D3D12_RESOURCE_STATE_COPY_SOURCE) ? now : D3D12_RESOURCE_STATE_COPY_SOURCE;
	D3D12_RESOURCE_BARRIER b[2] = {};
	for (auto &x : b) { x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; }
	b[0].Transition.pResource = dst; b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON; b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
	b[1].Transition.pResource = src; b[1].Transition.StateBefore = now; b[1].Transition.StateAfter = src_state;
	l->ResourceBarrier(src_state == now ? 1 : 2, b);
	l->CopyResource(dst, src);
	for (auto &x : b) std::swap(x.Transition.StateBefore, x.Transition.StateAfter);
	l->ResourceBarrier(src_state == now ? 1 : 2, b);
	st.mask |= 1u << slot;
	st.src[slot] = res;
}

static bool on_dispatch_rays(command_list *cl, resource, uint64_t, uint64_t, resource, uint64_t, uint64_t, uint64_t,
	resource, uint64_t, uint64_t, uint64_t, resource, uint64_t, uint64_t, uint64_t, uint32_t width, uint32_t height, uint32_t)
{
	taa_on_rays(cl, width, height);
	gi_on_rays(cl);
	if (!refl_active())
		return false;
	std::lock_guard<std::mutex> lock(g_refl_mutex);
	refl_cl &st = g_refl_cl[reinterpret_cast<uint64_t>(cl)];
	device *dev = cl->get_device();
	uint64_t raw = 0, hit = 0;
	for (uint64_t h : st.uav)
	{
		const res_info r = info_of(dev, h);
		if (r.w != width || r.h != height) continue;
		if (is_r11g11b10(r.fmt) && !raw) raw = h;
		else if (is_r16(r.fmt) && !hit) hit = h;
	}
	if (raw)   // the shadow DispatchRays writes R8/R16F/R32 targets, no R11G11B10F: skipped
	{
		if (refl_mode_now() != 0 && st.raw && !st.replaced) ++g_refl_missed;   // previous dispatch in this list never got replaced
		st.after_rays = true; st.raw = raw; st.hit = hit; st.w = width; st.h = height; st.next = 2; st.replaced = false;
		++g_refl_rays;
	}
	return false;
}

static ID3D12Resource *g_refl_zero = nullptr;   // never written: committed resources start zeroed

// Reflection clean-up (shaders/p1_refl.hlsl): instead of a plain copy of the raw rays over FC6's denoised
// reflection, fill the pixels FC6 didn't trace from its denoised value, tame fireflies and mix in a little of
// the denoised value (g_refl_smooth). Falls back to the plain copy if it can't run.
static std::atomic<float> g_refl_smooth{ 0.25f };
// Hybrid reflections (p1_gi.hlsl refl_trace, recorded by gi_on_rays in rr.hpp): our rays' hits coloured from last
// frame's image; refl_clean swaps them in for FC6's flat-shaded rays
static std::atomic<int> g_refl_hybrid{ 0 }, g_refl_res{ 0 };   // res: 0 = FC6's size (half), 1 = half of all pixels, 2 = every pixel
// F9 debug views: brightness of what they draw into the swap chain (0 = by its format: HDR10 0.6, scRGB 2.5, SDR 1)
static std::atomic<float> g_dbg_bright{ 0.0f };
static std::atomic<ID3D12Resource *> g_rhit_res{ nullptr }, g_rcal_res{ nullptr }, g_rmask_res{ nullptr };
static std::atomic<uint64_t> g_rhit_frame{ 0 };
static std::atomic<uint32_t> g_rhit_used{ 0 };
static struct
{
	ID3D12RootSignature *rs = nullptr; ID3D12PipelineState *pso = nullptr; ID3D12DescriptorHeap *heap = nullptr;
	ID3D12Resource *den = nullptr; UINT inc = 0, ring = 0; bool failed = false; uint32_t runs = 0, fallbacks = 0;
} g_rc;
static void refl_restore(command_list *cl);   // restore_state, after post_taa.hpp

static bool refl_clean_init()
{
	if (g_rc.pso) return true;
	if (g_rc.failed || !g.dev) return false;
	g_rc.failed = true;
	D3D12_DESCRIPTOR_RANGE r[2] = {};
	r[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r[0].NumDescriptors = 2; r[0].OffsetInDescriptorsFromTableStart = 0;
	r[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; r[1].NumDescriptors = 4; r[1].OffsetInDescriptorsFromTableStart = 2;
	D3D12_ROOT_PARAMETER p[2] = {};
	p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.ShaderRegister = 0; p[0].Constants.Num32BitValues = 8;
	p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable.NumDescriptorRanges = 2; p[1].DescriptorTable.pDescriptorRanges = r;
	D3D12_ROOT_SIGNATURE_DESC rsd = {}; rsd.NumParameters = 2; rsd.pParameters = p;
	ID3DBlob *blob = nullptr, *err = nullptr;
	if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { if (err) err->Release(); logf("[refl] Clean-up root signature failed."); return false; }
	const HRESULT hr = g.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&g_rc.rs));
	blob->Release();
	if (FAILED(hr)) { logf("[refl] Clean-up root signature failed."); return false; }
	D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = g_rc.rs; pd.CS = { g_cs_refl_clean, sizeof(g_cs_refl_clean) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g_rc.pso)))) { logf("[refl] Clean-up pipeline failed."); return false; }
	D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = 8 * 6; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	if (FAILED(g.dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g_rc.heap)))) { g_rc.pso->Release(); g_rc.pso = nullptr; logf("[refl] Clean-up heap failed."); return false; }
	g_rc.inc = g.dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	g_rc.failed = false;
	logf("[refl] Reflection clean-up pass ready (fills untraced pixels, tames fireflies, noise filter %.2f).", g_refl_smooth.load());
	return true;
}

static bool refl_clean(command_list *cl, ID3D12Resource *raw, ID3D12Resource *dst, D3D12_RESOURCE_STATES now)
{
	if (!refl_clean_init()) return false;
	const D3D12_RESOURCE_DESC dd = dst->GetDesc();
	if (!(dd.Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS) || now == D3D12_RESOURCE_STATE_UNORDERED_ACCESS) return false;
	if (g_rc.den)
	{
		const D3D12_RESOURCE_DESC d = g_rc.den->GetDesc();
		if (d.Width != dd.Width || d.Height != dd.Height || d.Format != dd.Format)
		{ std::lock_guard<std::mutex> lock(g.early_mutex); g.graveyard.push_back({ g_frame, g_rc.den }); g_rc.den = nullptr; }
	}
	if (!g_rc.den)
	{
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC d = dd; d.Flags = D3D12_RESOURCE_FLAG_NONE; d.MipLevels = 1; d.DepthOrArraySize = 1;
		if (FAILED(g.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&g_rc.den)))) { g_rc.den = nullptr; return false; }
	}
	const UINT slot = (g_rc.ring++ % 8) * 6;
	D3D12_CPU_DESCRIPTOR_HANDLE h = g_rc.heap->GetCPUDescriptorHandleForHeapStart(); h.ptr += static_cast<SIZE_T>(slot) * g_rc.inc;
	D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1;
	sd.Format = raw->GetDesc().Format; g.dev->CreateShaderResourceView(raw, &sd, h); h.ptr += g_rc.inc;
	sd.Format = dd.Format; g.dev->CreateShaderResourceView(g_rc.den, &sd, h); h.ptr += g_rc.inc;
	D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; ud.Format = dd.Format;
	g.dev->CreateUnorderedAccessView(dst, nullptr, &ud, h); h.ptr += g_rc.inc;
	// hybrid reflections: this frame's hits, if refl_trace ran this frame (else null views, flag off)
	ID3D12Resource *rhit = g_rhit_res.load(), *rcal = g_rcal_res.load(), *rmask = g_rmask_res.load();
	const bool hyb = g_refl_hybrid.load() && rhit && rcal && rmask && g_rhit_frame.load() == g_frame + 1;
	const D3D12_RESOURCE_DESC hd = hyb ? rhit->GetDesc() : D3D12_RESOURCE_DESC{};
	ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; g.dev->CreateUnorderedAccessView(hyb ? rhit : nullptr, nullptr, &ud, h); h.ptr += g_rc.inc;
	D3D12_UNORDERED_ACCESS_VIEW_DESC bd = {}; bd.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; bd.Format = DXGI_FORMAT_R32_TYPELESS;
	bd.Buffer.NumElements = 64; bd.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
	g.dev->CreateUnorderedAccessView(hyb ? rcal : nullptr, nullptr, &bd, h); h.ptr += g_rc.inc;
	ud.Format = DXGI_FORMAT_R8_UNORM; g.dev->CreateUnorderedAccessView(hyb ? rmask : nullptr, nullptr, &ud, h);

	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	const D3D12_RESOURCE_STATES C0 = D3D12_RESOURCE_STATE_COMMON, CS = D3D12_RESOURCE_STATE_COPY_SOURCE, CD = D3D12_RESOURCE_STATE_COPY_DEST,
		R = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	D3D12_RESOURCE_BARRIER b[4] = {}; UINT n = 0;
	auto tr = [&](ID3D12Resource *t, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
	{
		if (from == to) return;
		D3D12_RESOURCE_BARRIER &x = b[n++];
		x = {}; x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		x.Transition.pResource = t; x.Transition.StateBefore = from; x.Transition.StateAfter = to;
	};
	tr(dst, now, CS); tr(g_rc.den, C0, CD);
	l->ResourceBarrier(n, b); n = 0;
	l->CopyResource(g_rc.den, dst);
	tr(dst, CS, U); tr(g_rc.den, CD, R); tr(raw, C0, R);
	if (hyb) { D3D12_RESOURCE_BARRIER &x = b[n++]; x = {}; x.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; x.UAV.pResource = nullptr; }   // rhit, rcal, rmask
	l->ResourceBarrier(n, b); n = 0;
	ID3D12DescriptorHeap *heaps[] = { g_rc.heap };
	l->SetDescriptorHeaps(1, heaps);
	l->SetComputeRootSignature(g_rc.rs);
	const float smooth = std::min(1.0f, std::max(0.0f, g_refl_smooth.load()));
	uint32_t cb[8] = { static_cast<uint32_t>(dd.Width), dd.Height, 0, hyb ? 1u : 0u, hyb ? static_cast<uint32_t>(hd.Width) : 0u, hyb ? hd.Height : 0u, 0, 0 };
	memcpy(&cb[2], &smooth, 4);
	l->SetComputeRoot32BitConstants(0, 8, cb, 0);
	if (hyb) ++g_rhit_used;
	D3D12_GPU_DESCRIPTOR_HANDLE gh = g_rc.heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += static_cast<UINT64>(slot) * g_rc.inc;
	l->SetComputeRootDescriptorTable(1, gh);
	l->SetPipelineState(g_rc.pso);
	l->Dispatch(static_cast<UINT>((dd.Width + 7) / 8), (dd.Height + 7) / 8, 1);
	tr(dst, U, now); tr(g_rc.den, R, C0); tr(raw, R, C0);
	l->ResourceBarrier(n, b); n = 0;
	refl_restore(cl);
	++g_rc.runs;
	return true;
}

static void refl_overwrite(command_list *cl, uint64_t res, D3D12_RESOURCE_STATES now, bool black)
{
	ID3D12Resource *src = g_refl_tex[0];
	auto *dst = reinterpret_cast<ID3D12Resource *>(res);
	if (black)
	{
		const D3D12_RESOURCE_DESC dd = dst->GetDesc();
		if (g_refl_zero)
		{
			const D3D12_RESOURCE_DESC zd = g_refl_zero->GetDesc();
			if (zd.Width != dd.Width || zd.Height != dd.Height || zd.Format != dd.Format)
			{ std::lock_guard<std::mutex> lock(g.early_mutex); g.graveyard.push_back({ g_frame, g_refl_zero }); g_refl_zero = nullptr; }
		}
		if (!g_refl_zero && g.dev)
		{
			D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
			D3D12_RESOURCE_DESC d = dd; d.Flags = D3D12_RESOURCE_FLAG_NONE; d.MipLevels = 1; d.DepthOrArraySize = 1;
			if (FAILED(g.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&g_refl_zero)))) g_refl_zero = nullptr;
		}
		src = g_refl_zero;
	}
	if (!src) return;
	const D3D12_RESOURCE_DESC sd = src->GetDesc(), dd = dst->GetDesc();
	if (sd.Width != dd.Width || sd.Height != dd.Height || sd.Format != dd.Format) return;
	if (!black)
	{
		if (refl_clean(cl, src, dst, now)) return;
		++g_rc.fallbacks;
	}
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	D3D12_RESOURCE_BARRIER b[2] = {};
	for (auto &x : b) { x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; }
	b[0].Transition.pResource = src; b[0].Transition.StateBefore = D3D12_RESOURCE_STATE_COMMON; b[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
	b[1].Transition.pResource = dst; b[1].Transition.StateBefore = now; b[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
	l->ResourceBarrier(2, b);
	l->CopyResource(dst, src);
	for (auto &x : b) std::swap(x.Transition.StateBefore, x.Transition.StateAfter);
	l->ResourceBarrier(2, b);
}

static void refl_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *olds, const resource_usage *news)
{
	std::lock_guard<std::mutex> lock(g_refl_mutex);
	refl_cl &st = g_refl_cl[reinterpret_cast<uint64_t>(cl)];
	device *dev = cl->get_device();
	const auto uav = static_cast<uint32_t>(resource_usage::unordered_access);
	if (st.after_rays)
	{
		st.after_rays = false;
		D3D12_RESOURCE_STATES raw_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, hit_state = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
		for (uint32_t i = 0; i < count; ++i)
		{
			if (res[i].handle == st.raw) raw_state = to_d3d12(news[i]);
			if (res[i].handle == st.hit) hit_state = to_d3d12(news[i]);
		}
		refl_copy(cl, st, 0, st.raw, raw_state);
		if (st.hit) refl_copy(cl, st, 1, st.hit, hit_state);
	}
	for (uint32_t i = 0; i < count; ++i)
	{
		const uint64_t h = res[i].handle;
		if (h == 0) continue;
		const bool was_uav = (static_cast<uint32_t>(olds[i]) & uav) != 0, is_uav = (static_cast<uint32_t>(news[i]) & uav) != 0;
		auto it = std::find(st.uav.begin(), st.uav.end(), h);
		if (is_uav) { if (it == st.uav.end() && st.uav.size() < 64) st.uav.push_back(h); }
		else if (it != st.uav.end()) st.uav.erase(it);
		// after the reflection rays: each half-res R11G11B10F result that becomes readable
		if (st.raw && was_uav && !is_uav && (st.next < REFL_SLOTS || !st.replaced))
		{
			const res_info r = info_of(dev, h);
			if (!is_r11g11b10(r.fmt) || r.w != st.w || r.h != st.h) continue;
			bool seen = false;
			for (int k = 2; k < st.next; ++k) seen |= st.src[k] == h;
			if (!seen && st.next < REFL_SLOTS && g_refl_want)
				refl_copy(cl, st, st.next++, h, to_d3d12(news[i]));
			// F4: the first result that isn't the raw buffer is FC6's denoised reflection: overwrite it
			const int mode = refl_mode_now();
			if (mode != 0 && !st.replaced && h != st.raw)
			{
				refl_overwrite(cl, h, to_d3d12(news[i]), mode == 2);
				st.replaced = true;
				++g_refl_replaced;
			}
		}
	}
}

static void refl_on_reset(uint64_t cl)
{
	std::lock_guard<std::mutex> lock(g_refl_mutex);
	g_refl_cl.erase(cl);
}

static void refl_on_execute(uint64_t cl)
{
	std::lock_guard<std::mutex> lock(g_refl_mutex);
	auto it = g_refl_cl.find(cl);
	if (it == g_refl_cl.end() || it->second.mask == 0) return;
	if (g_refl_want) g_refl_done |= it->second.mask;
	for (int k = 0; k < REFL_SLOTS; ++k)
		if (it->second.mask & (1u << k)) g_refl_src[k] = it->second.src[k];
	it->second.mask = 0;
}

static void refl_on_destroy(uint64_t res)
{
	std::lock_guard<std::mutex> lock(g_refl_mutex);
	g_res_info.erase(res);
}

#include "post_taa.hpp"

static void refl_restore(command_list *cl) { restore_state(cl, taa_state(cl)); }

static int refl_mode_now()
{
	const int m = g_refl_mode.load(std::memory_order_relaxed);
	// auto: raw only while Ray Reconstruction is really running (it is the only denoiser then); if RR is
	// selected but can't run (e.g. while it re-creates for a new render size), FC6's denoiser stays on
	return m == 3 ? (g_taa_mode.load(std::memory_order_relaxed) == 4 && g_upscaler.load(std::memory_order_relaxed) == 0 && rr_running() ? 1 : 0) : m;
}

static bool is_r8(format f) { return f == format::r8_typeless || f == format::r8_unorm || f == format::r8_uint; }

static void pmask_on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv)
{
	// FC6's forward (transparent / particle) pass: RGBA16F + R8 at the render size. The R8 marks rain, particles
	// and other things without history; its TAA rejects history there, and RR gets it as the bias mask.
	if (count == 2 && dsv.handle != 0 && rtvs[0].handle != 0 && rtvs[1].handle != 0 && rr_active())
	{
		device *dev = cl->get_device();
		const resource r1 = dev->get_resource_from_view(rtvs[1]);
		if (r1.handle != g_rr_pmask.load(std::memory_order_relaxed))
		{
			const resource_desc d1 = dev->get_resource_desc(r1), d0 = dev->get_resource_desc(dev->get_resource_from_view(rtvs[0]));
			if (is_r8(d1.texture.format) && d1.texture.width == taa_size_w() && d1.texture.height == taa_size_h() &&
				(d0.texture.format == format::r16g16b16a16_float || d0.texture.format == format::r16g16b16a16_typeless))
			{
				g_rr_pmask = r1.handle;
				static std::atomic<int> logged{ 0 };
				if (logged.fetch_add(1) < 4)
					logf("[rr] Particle mask found (R8 target of FC6's forward pass): res=%llx %ux%u format %u.", static_cast<unsigned long long>(r1.handle),
						d1.texture.width, d1.texture.height, static_cast<unsigned>(d1.texture.format));
			}
		}
	}
}

static void pmask_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *news)
{
	if (const uint64_t pm = g_rr_pmask.load(std::memory_order_relaxed))
		for (uint32_t i = 0; i < count; ++i)
			if (res[i].handle == pm)
			{
				taa_cl *ts = taa_state(cl);
				ts->pmask_state = to_d3d12(news[i]); ts->pmask_known = true;
			}
}

// the forward pass: RGBA16F + R8 full-res targets and a depth buffer; the R8 is the mask FC6's TAA reads
static void mask_on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv)
{
	if (count != 2 || dsv.handle == 0 || rtvs[0].handle == 0 || rtvs[1].handle == 0 || g.w == 0) return;
	device *dev = cl->get_device();
	const resource r1 = dev->get_resource_from_view(rtvs[1]);
	const resource_desc d1 = dev->get_resource_desc(r1), d0 = dev->get_resource_desc(dev->get_resource_from_view(rtvs[0]));
	if (!is_r8(d1.texture.format) || d1.texture.width != g.w || d1.texture.height != g.h) return;
	if (d0.texture.format != format::r16g16b16a16_float && d0.texture.format != format::r16g16b16a16_typeless) return;
	static std::atomic<int> logged{ 0 };
	if (g_mask_r8.exchange(r1.handle) != r1.handle && logged.fetch_add(1) < 2)
		logf("[mask] TAA mask candidate (R8 target of the forward pass): res=%llx", static_cast<unsigned long long>(r1.handle));
}

static void mask_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *olds, const resource_usage *news)
{
	if (g.w == 0) return;
	const uint64_t r8 = g_mask_r8.load(std::memory_order_relaxed);
	for (uint32_t i = 0; i < count; ++i)
	{
		if (res[i].handle == 0) continue;
		const D3D12_RESOURCE_STATES o = to_d3d12(olds[i]), n = to_d3d12(news[i]);
		if (res[i].handle == r8)
		{
			if ((o & D3D12_RESOURCE_STATE_RENDER_TARGET) && !(n & D3D12_RESOURCE_STATE_RENDER_TARGET)) mask_copy(cl, r8, n, 1);
			continue;
		}
		// half-res RG8 finished by FC6's classification pass (cs 9d9b2e52fc654db3: reads depth + stencil, RT0, RT2
		// and an R16F; its TAA reads this frame's and last frame's)
		if (!(o & D3D12_RESOURCE_STATE_UNORDERED_ACCESS) || (n & D3D12_RESOURCE_STATE_UNORDERED_ACCESS) || n == D3D12_RESOURCE_STATE_COMMON) continue;
		const taa_cl *ts = cl->get_private_data<taa_cl>();
		if (!ts || pipe_of(ts->cs).hash != 0x9d9b2e52fc654db3ull) continue;
		const resource_desc d = cl->get_device()->get_resource_desc(res[i]);
		if (d.type != resource_type::texture_2d || !is_rg8(d.texture.format) || d.texture.width != g.w / 2 || d.texture.height != g.h / 2) continue;
		if (g.mk_rg8_logged < 4) { ++g.mk_rg8_logged; logf("[mask] Half-res RG8 written by a compute pass: res=%llx", static_cast<unsigned long long>(res[i].handle)); }
		mask_copy(cl, res[i].handle, n, 2);
	}
}


static std::atomic<uint32_t> g_resizes{ 0 };
static void fg_on_finish_present(command_queue *, swapchain *) { fg_after_present(); }
static void rr_on_resize();   // rr.hpp
static void on_destroy_swapchain(swapchain *, bool) { fg_before_resize(); rr_on_resize(); }
static void on_init_device(device *dev) { if (dev->get_api() == device_api::d3d12) fg_install(g_dir); }
static void on_init_swapchain(swapchain *sc, bool resize)
{
	if (fg.live)
	{
		uint64_t bb[16] = {}; const uint32_t n = std::min(16u, sc->get_back_buffer_count()); for (uint32_t i = 0; i < n; ++i) bb[i] = sc->get_back_buffer(i).handle;
		fg_swapchain(reinterpret_cast<IDXGISwapChain *>(sc->get_native()), bb, n, sc->get_color_space() == color_space::hdr10_st2084);
		if (static bool late = false; !late) { late = true; reshade::register_event<reshade::addon_event::draw>(fg_on_draw); reshade::register_event<reshade::addon_event::finish_present>(fg_on_finish_present); }   // after every other add-on's
	}
	if (resize && g_resizes++ == 0) logf("[swapchain] Swap chain resized (fullscreen switch or resolution change).");
}

// File layout: "FC6REFL1", uint32 count, then per image: uint32 slot, dxgi format, width, height, bytes per row,
// uint64 source resource, then the rows without padding.
static void write_refl()
{
	const uint8_t *p = nullptr;
	D3D12_RANGE r = { 0, static_cast<SIZE_T>(g.refl_rb_size) };
	if (FAILED(g.refl_rb->Map(0, &r, reinterpret_cast<void **>(const_cast<uint8_t **>(&p)))) || !p)
	{ logf("[refl] Readback map failed."); return; }
	CreateDirectoryW((g_dir + L"fc6_rtgi_dump").c_str(), nullptr);
	wchar_t name[64];
	swprintf(name, 64, L"fc6_rtgi_dump\\refl_%02d.bin", g.refl_count);
	FILE *f = _wfopen((g_dir + name).c_str(), L"wb");
	if (f)
	{
		uint32_t n = 0;
		for (int k = 0; k < REFL_SLOTS; ++k) n += (g.refl_mask >> k) & 1;
		fwrite("FC6REFL1", 8, 1, f); fwrite(&n, 4, 1, f);
		for (int k = 0; k < REFL_SLOTS; ++k)
		{
			if (!(g.refl_mask & (1u << k))) continue;
			const auto &fp = g.refl_fp[k];
			const uint32_t hd[5] = { static_cast<uint32_t>(k), static_cast<uint32_t>(fp.Footprint.Format), fp.Footprint.Width, fp.Footprint.Height, static_cast<uint32_t>(g.refl_row_bytes[k]) };
			fwrite(hd, sizeof(hd), 1, f); fwrite(&g.refl_src[k], 8, 1, f);
			for (UINT y = 0; y < g.refl_rows[k]; ++y)
				fwrite(p + fp.Offset + static_cast<UINT64>(y) * fp.Footprint.RowPitch, 1, static_cast<size_t>(g.refl_row_bytes[k]), f);
		}
		fclose(f);
		logf("[refl] Wrote fc6_rtgi_dump\\refl_%02d.bin (%u images).", g.refl_count, n);
		++g.refl_count;
	}
	D3D12_RANGE none = { 0, 0 };
	g.refl_rb->Unmap(0, &none);
}



template <class T> static void release(T *&p) { if (p) { p->Release(); p = nullptr; } }

static bool wait_fence(ID3D12Fence *f, UINT64 value, DWORD ms)
{
	if (f->GetCompletedValue() >= value)
		return true;
	f->SetEventOnCompletion(value, g.evt);
	return WaitForSingleObject(g.evt, ms) == WAIT_OBJECT_0;
}
static bool wait_idle(DWORD ms) { return wait_fence(g.fence_g, g.g_val, ms) && wait_fence(g.fence_t, g.t_val, ms); }

static ID3D12Resource *make_buffer(UINT64 size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES state, D3D12_RESOURCE_FLAGS flags)
{
	D3D12_HEAP_PROPERTIES hp = {}; hp.Type = heap;
	D3D12_RESOURCE_DESC d = {};
	d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = size; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1;
	d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = flags;
	ID3D12Resource *r = nullptr;
	return SUCCEEDED(g.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r))) ? r : nullptr;
}

static ID3D12Resource *make_texture(UINT w, UINT h, DXGI_FORMAT f)
{
	D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
	D3D12_RESOURCE_DESC d = {};
	d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1;
	d.Format = f; d.SampleDesc.Count = 1; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
	ID3D12Resource *r = nullptr;
	// COMMON at rest: our textures move between the graphics and compute queues.
	return SUCCEEDED(g.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&r))) ? r : nullptr;
}

static bool gpu_init(ID3D12Device *base)
{
	if (FAILED(base->QueryInterface(IID_PPV_ARGS(&g.dev))))
	{ logf("[gpu] ID3D12Device5 not available."); return false; }
	D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5 = {};
	g.dev->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5));
	if (o5.RaytracingTier < D3D12_RAYTRACING_TIER_1_1)
	{ logf("[gpu] Inline ray tracing (tier 1.1) not supported (tier %d).", o5.RaytracingTier); return false; }

	D3D12_DESCRIPTOR_RANGE ranges[4] = {};
	ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[0].NumDescriptors = 1; ranges[0].BaseShaderRegister = 1; ranges[0].OffsetInDescriptorsFromTableStart = 0;
	ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; ranges[1].NumDescriptors = 1; ranges[1].BaseShaderRegister = 0; ranges[1].OffsetInDescriptorsFromTableStart = 1;
	ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[2].NumDescriptors = 4; ranges[2].BaseShaderRegister = 3; ranges[2].OffsetInDescriptorsFromTableStart = 2;
	ranges[3].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; ranges[3].NumDescriptors = 1; ranges[3].BaseShaderRegister = 3; ranges[3].OffsetInDescriptorsFromTableStart = 6;   // motion vectors
	D3D12_ROOT_PARAMETER p[7] = {};
	p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p[0].Descriptor.ShaderRegister = 0;
	p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; p[1].Descriptor.ShaderRegister = 0;          // TLAS
	p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[2].DescriptorTable.NumDescriptorRanges = 4; p[2].DescriptorTable.pDescriptorRanges = ranges;
	p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; p[3].Descriptor.ShaderRegister = 2;          // instance buffer
	p[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; p[4].Descriptor.ShaderRegister = 1;          // probe output
	p[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; p[5].Descriptor.ShaderRegister = 2;          // motion buffer
	p[6].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; p[6].Descriptor.ShaderRegister = 7;          // mask buffer
	D3D12_ROOT_SIGNATURE_DESC rsd = {}; rsd.NumParameters = 7; rsd.pParameters = p;
	ID3DBlob *blob = nullptr, *err = nullptr;
	if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err)))
	{ logf("[gpu] Root signature: %s", err ? static_cast<const char *>(err->GetBufferPointer()) : "?"); release(err); return false; }
	const HRESULT hr = g.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&g.rs));
	release(blob);
	if (FAILED(hr)) { logf("[gpu] CreateRootSignature failed 0x%08x", static_cast<unsigned>(hr)); return false; }

	D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = g.rs;
	pd.CS = { g_cs_trace, sizeof(g_cs_trace) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_trace)))) { logf("[gpu] Trace pipeline failed."); return false; }
	pd.CS = { g_cs_probe, sizeof(g_cs_probe) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_probe)))) { logf("[gpu] Probe pipeline failed."); return false; }
	pd.CS = { g_cs_copy_depth, sizeof(g_cs_copy_depth) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_copy)))) { logf("[gpu] Depth-copy pipeline failed."); return false; }
	pd.CS = { g_cs_gbuf, sizeof(g_cs_gbuf) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_gbuf)))) { logf("[gpu] G-buffer sampler pipeline failed."); return false; }
	pd.CS = { g_cs_mv_clear, sizeof(g_cs_mv_clear) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_mv_clear)))) { logf("[gpu] Motion clear pipeline failed."); return false; }
	pd.CS = { g_cs_mv_snap, sizeof(g_cs_mv_snap) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_mv_snap)))) { logf("[gpu] Motion snapshot pipeline failed."); return false; }
	pd.CS = { g_cs_mv_moved, sizeof(g_cs_mv_moved) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_mv_moved)))) { logf("[gpu] Motion match pipeline failed."); return false; }
	pd.CS = { g_cs_motion, sizeof(g_cs_motion) };
	if (FAILED(g.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&g.pso_motion)))) { logf("[gpu] Motion pipeline failed."); return false; }

	D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = RING * DESC_PER_SLOT; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	if (FAILED(g.dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&g.heap)))) return false;
	g.inc = g.dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

	g.cb = make_buffer(CB_SLOT * RING, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, D3D12_RESOURCE_FLAG_NONE);
	g.probe_buf = make_buffer(PROBE_BYTES, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	g.probe_rb = make_buffer(PROBE_BYTES, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
	g.sp_buf = make_buffer(2 * 65536, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	g.sp_rb = make_buffer(2 * 65536, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
	g.motion_buf = make_buffer(MOTION_BYTES, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS);
	g.mv_rb = make_buffer(256 * RING, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
	if (!g.cb || !g.probe_buf || !g.probe_rb || !g.motion_buf || !g.mv_rb || !g.sp_buf || !g.sp_rb) { logf("[gpu] Buffer creation failed."); return false; }
	g.mv_rb->Map(0, nullptr, reinterpret_cast<void **>(&g.mv_rb_ptr));
	D3D12_RANGE none = { 0, 0 };
	g.cb->Map(0, &none, reinterpret_cast<void **>(&g.cb_ptr));

	for (UINT i = 0; i < RING; ++i)
	{
		if (FAILED(g.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&g.alloc_g[i])))) return false;
		if (FAILED(g.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_COMPUTE, IID_PPV_ARGS(&g.alloc_c[i])))) return false;
	}
	if (FAILED(g.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, g.alloc_g[0], nullptr, IID_PPV_ARGS(&g.list_g)))) return false;
	if (FAILED(g.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_COMPUTE, g.alloc_c[0], nullptr, IID_PPV_ARGS(&g.list_c)))) return false;
	g.list_g->Close();
	g.list_c->Close();
	if (FAILED(g.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence_g)))) return false;
	if (FAILED(g.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&g.fence_t)))) return false;
	g.evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);
	logf("[gpu] Ready: inline ray tracing supported, pipelines built.");
	return true;
}

static void gpu_shutdown()
{
	if (g.fence_g && g.fence_t) wait_idle(2000);
	if (g.cb && g.cb_ptr) { g.cb->Unmap(0, nullptr); g.cb_ptr = nullptr; }
	release(g.list_g); release(g.list_c);
	for (auto &a : g.alloc_g) release(a);
	for (auto &a : g.alloc_c) release(a);
	release(g.fence_g); release(g.fence_t);
	for (auto &t : g.out) release(t);
	for (auto &t : g.depth_copy) release(t);
	for (auto &slot : g.gb) for (auto &t : slot) release(t);
	{
		std::lock_guard<std::mutex> lock(g.early_mutex);
		for (auto &t : g.gb_early) release(t);
		for (auto &e : g.graveyard) release(e.second);
		g.graveyard.clear();
	}
	release(g.cb); release(g.probe_buf); release(g.probe_rb); release(g.dump_rb); release(g.refl_rb);
	if (g.mv_rb && g.mv_rb_ptr) { g.mv_rb->Unmap(0, nullptr); g.mv_rb_ptr = nullptr; }
	release(g.motion_buf); release(g.mv_rb); release(g.sp_buf); release(g.sp_rb); release(g.mask_buf); release(g.mask_rb);
	for (auto &t : g.mv) release(t);
	release(g.pso_mv_clear); release(g.pso_mv_snap); release(g.pso_mv_moved); release(g.pso_motion);
	release(g.heap); release(g.pso_trace); release(g.pso_probe); release(g.pso_copy); release(g.pso_gbuf); release(g.rs); release(g.dev);
	if (g.evt) { CloseHandle(g.evt); g.evt = nullptr; }
	g.ok = false;
}

static DXGI_FORMAT depth_srv_format(DXGI_FORMAT f)
{
	switch (f)
	{
	case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_R32_FLOAT_X8X24_TYPELESS;
	case DXGI_FORMAT_R32_TYPELESS: case DXGI_FORMAT_D32_FLOAT: return DXGI_FORMAT_R32_FLOAT;
	case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_R24_UNORM_X8_TYPELESS;
	default: return DXGI_FORMAT_UNKNOWN;
	}
}

static D3D12_GPU_DESCRIPTOR_HANDLE table(UINT slot, UINT offset)
{
	D3D12_GPU_DESCRIPTOR_HANDLE h = g.heap->GetGPUDescriptorHandleForHeapStart();
	h.ptr += static_cast<UINT64>(slot * DESC_PER_SLOT + offset) * g.inc;
	return h;
}

// (Re)creates textures and descriptors when the back buffer or depth buffer changes.
static DXGI_FORMAT typed_unorm(DXGI_FORMAT f)
{
	switch (f)
	{
	case DXGI_FORMAT_R8G8B8A8_TYPELESS: case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return DXGI_FORMAT_R8G8B8A8_UNORM;
	case DXGI_FORMAT_R8G8_TYPELESS: return DXGI_FORMAT_R8G8_UNORM;
	default: return f;
	}
}

static bool gpu_prepare(ID3D12Resource *bb, ID3D12Resource *depth, ID3D12Resource *const gb_src[4])
{
	const D3D12_RESOURCE_DESC bd = bb->GetDesc();
	DXGI_FORMAT fmt = bd.Format;
	if (fmt == DXGI_FORMAT_R10G10B10A2_TYPELESS) fmt = DXGI_FORMAT_R10G10B10A2_UNORM;
	if (fmt == DXGI_FORMAT_R16G16B16A16_TYPELESS) fmt = DXGI_FORMAT_R16G16B16A16_FLOAT;
	if (fmt == DXGI_FORMAT_R8G8B8A8_TYPELESS || fmt == DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) fmt = DXGI_FORMAT_R8G8B8A8_UNORM;
	const bool tex_changed = !g.out[0] || g.w != bd.Width || g.h != bd.Height || g.out_fmt != fmt;
	bool gb_changed = false;
	for (int i = 0; i < 4; ++i) gb_changed |= g.gb_src[i] != gb_src[i];
	if (!tex_changed && g.depth_bound == depth && !gb_changed)
		return true;
	if (fmt != DXGI_FORMAT_R10G10B10A2_UNORM && fmt != DXGI_FORMAT_R16G16B16A16_FLOAT && fmt != DXGI_FORMAT_R8G8B8A8_UNORM)
	{
		static bool once = false;
		if (!once) { once = true; logf("[gpu] Back buffer format %d not supported for the debug view.", static_cast<int>(bd.Format)); }
		return false;
	}
	const DXGI_FORMAT dsrv = depth_srv_format(depth->GetDesc().Format);
	if (dsrv == DXGI_FORMAT_UNKNOWN)
	{
		static bool once = false;
		if (!once) { once = true; logf("[gpu] Depth format %d cannot be sampled.", static_cast<int>(depth->GetDesc().Format)); }
		return false;
	}
	if (!wait_idle(1000))   // descriptors and textures may still be in use
		return false;
	if (tex_changed)
	{
		for (UINT k = 0; k < RING; ++k)
		{
			release(g.out[k]); release(g.depth_copy[k]); release(g.mv[k]);
			g.out[k] = make_texture(static_cast<UINT>(bd.Width), bd.Height, fmt);
			g.depth_copy[k] = make_texture(static_cast<UINT>(bd.Width), bd.Height, DXGI_FORMAT_R32_FLOAT);
			g.mv[k] = make_texture(static_cast<UINT>(bd.Width), bd.Height, DXGI_FORMAT_R16G16B16A16_FLOAT);
			g.out_frame[k] = 0; g.mv_stats_pending[k] = false;
			if (!g.out[k] || !g.depth_copy[k] || !g.mv[k]) { logf("[gpu] Texture creation failed."); return false; }
		}
		{
			// mask buffer (see gpu_state): FC6's lists may still hold the old one
			const UINT W = static_cast<UINT>(bd.Width), H = bd.Height;
			auto al = [](UINT64 v, UINT64 a) { return (v + a - 1) & ~(a - 1); };
			std::lock_guard<std::mutex> lock(g.early_mutex);
			if (g.mask_buf) g.graveyard.push_back({ g_frame, g.mask_buf });
			g.mask_buf = nullptr; release(g.mask_rb);
			g.mk_pitch_f = static_cast<UINT>(al(W, 256)); g.mk_pitch_h = static_cast<UINT>(al((W / 2) * 2, 256)); g.mk_pitch_s = static_cast<UINT>(al(W * 4, 256));
			g.mk_off_r8 = al(static_cast<UINT64>(g.mk_pitch_f) * H, 512);
			g.mk_off_rg8 = g.mk_off_r8 + al(static_cast<UINT64>(g.mk_pitch_f) * H, 512);
			g.mk_off_scr = g.mk_off_rg8 + al(static_cast<UINT64>(g.mk_pitch_h) * (H / 2), 512);
			g.mk_size = g.mk_off_scr + static_cast<UINT64>(g.mk_pitch_s) * H;
			g.mask_buf = make_buffer(g.mk_size, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_FLAG_NONE);
			if (!g.mask_buf) { logf("[gpu] Mask buffer creation failed."); return false; }
		}
		g.w = static_cast<UINT>(bd.Width); g.h = bd.Height; g.out_fmt = fmt;
		gb_changed = true;
		logf("[gpu] Output %ux%u format %d.", g.w, g.h, static_cast<int>(fmt));
	}
	if (gb_changed)
	{
		g.gb_ready = gb_src[0] && gb_src[1] && gb_src[2] && gb_src[3];
		release(g.dump_rb);   // footprints depend on the size; rebuilt on the next F5
		for (int i = 0; i < 4; ++i)
		{
			const D3D12_RESOURCE_DESC gd = gb_src[i] ? gb_src[i]->GetDesc() : D3D12_RESOURCE_DESC{};
			if (gb_src[i] && (gd.Width != bd.Width || gd.Height != bd.Height)) g.gb_ready = false;
			for (UINT k = 0; k < RING; ++k)
			{
				release(g.gb[k][i]);
				// same format family as the game's target, so CopyResource is legal
				g.gb[k][i] = make_texture(static_cast<UINT>(bd.Width), bd.Height, gb_src[i] ? typed_unorm(gd.Format) : DXGI_FORMAT_R8G8B8A8_UNORM);
				if (!g.gb[k][i]) { logf("[gpu] G-buffer copy creation failed."); return false; }
			}
			std::lock_guard<std::mutex> lock(g.early_mutex);
			if (g.gb_early[i]) g.graveyard.push_back({ g_frame, g.gb_early[i] });   // may still be in a pending FC6 list
			g.gb_early[i] = nullptr;
			g.gb_early[i] = make_texture(static_cast<UINT>(bd.Width), bd.Height, gb_src[i] ? typed_unorm(gd.Format) : DXGI_FORMAT_R8G8B8A8_UNORM);
			if (!g.gb_early[i]) { logf("[gpu] G-buffer copy creation failed."); return false; }
			g.gb_src[i] = gb_src[i];
		}
		logf("[gpu] G-buffer copies %s.", g.gb_ready ? "ready" : "not available (targets missing or a different size)");
	}
	for (UINT k = 0; k < RING; ++k)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE h = g.heap->GetCPUDescriptorHandleForHeapStart();
		h.ptr += static_cast<SIZE_T>(k * DESC_PER_SLOT) * g.inc;
		D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
		sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
		sd.Texture2D.MipLevels = 1;
		D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		sd.Format = dsrv;                 g.dev->CreateShaderResourceView(depth, &sd, h);              h.ptr += g.inc;   // copy pass: t1
		ud.Format = DXGI_FORMAT_R32_FLOAT; g.dev->CreateUnorderedAccessView(g.depth_copy[k], nullptr, &ud, h); h.ptr += g.inc;   // copy pass: u0
		sd.Format = DXGI_FORMAT_R32_FLOAT; g.dev->CreateShaderResourceView(g.depth_copy[k], &sd, h);     h.ptr += g.inc;   // trace: t1
		ud.Format = fmt;                  g.dev->CreateUnorderedAccessView(g.out[k], nullptr, &ud, h);    h.ptr += g.inc;   // trace: u0
		for (int i = 0; i < 4; ++i)                                                                                           // trace: t3..t6
		{
			sd.Format = g.gb[k][i]->GetDesc().Format;
			g.dev->CreateShaderResourceView(g.gb[k][i], &sd, h); h.ptr += g.inc;
		}
		ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; g.dev->CreateUnorderedAccessView(g.mv[k], nullptr, &ud, h); h.ptr += g.inc;   // trace: u3
	}
	g.depth_bound = depth;
	return true;
}

static void transition(ID3D12GraphicsCommandList4 *l, ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
{
	if (from == to) return;
	D3D12_RESOURCE_BARRIER b = {};
	b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	b.Transition.pResource = r; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	b.Transition.StateBefore = from; b.Transition.StateAfter = to;
	l->ResourceBarrier(1, &b);
}
static void uav_barrier(ID3D12GraphicsCommandList4 *l)
{
	D3D12_RESOURCE_BARRIER b = {};
	b.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;   // all UAV accesses
	l->ResourceBarrier(1, &b);
}
static uint64_t g_mv_acc[19] = {};
static uint32_t g_mv_acc_frames = 0;

// ---------------------------------------------------------------------------------------------------
// Probe readback: logs where FC6's TLAS instances are, their masks and flags
// ---------------------------------------------------------------------------------------------------
static void gbuffer_report(const uint8_t *p)
{
	const auto *smp = reinterpret_cast<const gb_sample *>(p);
	const size_t n = GB_GRID_W * GB_GRID_H;
	size_t valid = 0, sky = 0;
	for (size_t i = 0; i < n; ++i) { valid += smp[i].valid > 0.5f; sky += smp[i].depth <= 0; }
	logf("[gbuffer] %zu pixels sampled: %zu with a reliable depth normal, %zu sky.", n, valid, sky);
	if (valid < 50) { logf("    Too few flat surfaces in view for a reliable answer; look at open ground and walls and press F5."); return; }
	logf("    Normal encoding, best first (mean cos to the true normal; 'good' = within ~25 degrees):");
	for (const auto &c : rank_normal_encodings(smp, n, 8))
		logf("      %-62s mean cos %.4f  good %5.1f%%", c.name.c_str(), c.mean_dot, c.frac_good * 100);
	logf("    Channel statistics (non-sky pixels):");
	for (const auto &l : channel_stats(smp, n))
		logf("      %s", l.c_str());
}

// File layout (little endian): header, then 5 images row by row without padding (RT0, RT1, RT2 as RGBA8,
// RT3 as RG8, depth copy as R32F), then the sample grid (gb_sample each).
struct dump_header
{
	char magic[8];                 // "FC6GBUF1"
	uint32_t w, h, samples, grid_w, grid_h, bpp[5];
	float inv_view[16], inv_proj[16], view_proj[16], cam_pos[4], near_z, jx, jy, pad;
};

static void write_dump(const uint8_t *samples)
{
	const uint8_t *p = nullptr;
	D3D12_RANGE r = { 0, static_cast<SIZE_T>(g.dump_rb->GetDesc().Width) };
	if (FAILED(g.dump_rb->Map(0, &r, reinterpret_cast<void **>(const_cast<uint8_t **>(&p)))) || !p)
	{ logf("[dump] Readback map failed."); return; }
	CreateDirectoryW((g_dir + L"fc6_rtgi_dump").c_str(), nullptr);
	wchar_t name[64];
	swprintf(name, 64, L"fc6_rtgi_dump\\gbuf_%02d.bin", g.dump_count);
	FILE *f = _wfopen((g_dir + name).c_str(), L"wb");
	if (f)
	{
		dump_header hd = {};
		memcpy(hd.magic, "FC6GBUF1", 8);
		hd.w = g.w; hd.h = g.h; hd.samples = GB_GRID_W * GB_GRID_H; hd.grid_w = GB_GRID_W; hd.grid_h = GB_GRID_H;
		for (int i = 0; i < 5; ++i) hd.bpp[i] = static_cast<uint32_t>(g.dump_row_bytes[i] / g.w);
		memcpy(hd.inv_view, g.dump_cam.inv_view, 64); memcpy(hd.inv_proj, g.dump_cam.inv_proj, 64); memcpy(hd.view_proj, g.dump_cam.view_proj, 64);
		memcpy(hd.cam_pos, g.dump_cam.pos, 12); hd.near_z = g.dump_cam.near_z; hd.jx = g.dump_cam.jx; hd.jy = g.dump_cam.jy;
		fwrite(&hd, sizeof(hd), 1, f);
		for (int i = 0; i < 5; ++i)
			for (UINT y = 0; y < g.dump_rows[i]; ++y)
				fwrite(p + g.dump_fp[i].Offset + static_cast<UINT64>(y) * g.dump_fp[i].Footprint.RowPitch, 1, static_cast<size_t>(g.dump_row_bytes[i]), f);
		fwrite(samples, sizeof(gb_sample), GB_GRID_W * GB_GRID_H, f);
		fclose(f);
		logf("[dump] Wrote fc6_rtgi_dump\\gbuf_%02d.bin (%ux%u G-buffer, depth, %u samples).", g.dump_count, g.w, g.h, GB_GRID_W * GB_GRID_H);
		++g.dump_count;
	}
	else
		logf("[dump] Could not create the dump file in the game's bin folder.");
	D3D12_RANGE none = { 0, 0 };
	g.dump_rb->Unmap(0, &none);
}

// Readback buffer and footprints for the 4 G-buffer copies + the depth copy (all ring slots are alike).
static bool dump_prepare()
{
	if (g.dump_rb) return true;
	UINT64 off = 0;
	ID3D12Resource *src[5] = { g.gb[0][0], g.gb[0][1], g.gb[0][2], g.gb[0][3], g.depth_copy[0] };
	for (int i = 0; i < 5; ++i)
	{
		const D3D12_RESOURCE_DESC d = src[i]->GetDesc();
		UINT64 total = 0;
		g.dev->GetCopyableFootprints(&d, 0, 1, off, &g.dump_fp[i], &g.dump_rows[i], &g.dump_row_bytes[i], &total);
		off = (g.dump_fp[i].Offset + total + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) & ~static_cast<UINT64>(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
	}
	g.dump_rb = make_buffer(off, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
	if (!g.dump_rb) { logf("[dump] Could not allocate %.0f MB of readback memory.", off / 1048576.0); return false; }
	logf("[dump] Readback buffer: %.0f MB.", off / 1048576.0);
	return true;
}

static void probe_report()
{
	if (!g.probe_pending || g.probe_fence == 0 || g.fence_t->GetCompletedValue() < g.probe_fence)
		return;
	g.probe_pending = false;
	g.probe_fence = 0;
	if (g.probe_kind == 1)
	{
		const uint8_t *gp = nullptr;
		D3D12_RANGE gr = { 0, GB_GRID_W * GB_GRID_H * sizeof(gb_sample) };
		if (SUCCEEDED(g.probe_rb->Map(0, &gr, reinterpret_cast<void **>(const_cast<uint8_t **>(&gp)))) && gp)
		{
			gbuffer_report(gp);
			if (g.dump_this) { g.dump_this = false; write_dump(gp); }
			D3D12_RANGE none = { 0, 0 };
			g.probe_rb->Unmap(0, &none);
		}
		return;
	}
	const uint8_t *p = nullptr;
	D3D12_RANGE r = { 0, static_cast<SIZE_T>(g.probe_count) * 64 };
	if (FAILED(g.probe_rb->Map(0, &r, reinterpret_cast<void **>(const_cast<uint8_t **>(&p)))) || !p)
		return;
	std::vector<float> dcam, dorg;
	std::unordered_map<uint32_t, uint32_t> masks, flags;
	uint32_t zero = 0, rot = 0;
	struct near_inst { float d, t[3]; uint32_t mask, flags, id; };
	std::vector<near_inst> nears;
	for (uint32_t i = 0; i < g.probe_count; ++i)
	{
		const uint8_t *e = p + i * 64;
		float m[12]; uint32_t idmask, contrib; uint64_t blas;
		memcpy(m, e, 48); memcpy(&idmask, e + 48, 4); memcpy(&contrib, e + 52, 4); memcpy(&blas, e + 56, 8);
		if (blas == 0) { ++zero; continue; }
		const float t[3] = { m[3], m[7], m[11] };
		const float dc = dist3(t, g.probe_cam), o[3] = { 0, 0, 0 }, dn = dist3(t, o);
		dcam.push_back(dc); dorg.push_back(dn);
		++masks[idmask >> 24]; ++flags[contrib >> 24];
		const float r0 = std::sqrt(m[0] * m[0] + m[1] * m[1] + m[2] * m[2]);
		if (std::fabs(r0 - 1.0f) < 0.01f) ++rot;
		nears.push_back({ dc, { t[0], t[1], t[2] }, idmask >> 24, contrib >> 24, idmask & 0xffffff });
	}
	D3D12_RANGE w = { 0, 0 };
	g.probe_rb->Unmap(0, &w);
	if (dcam.empty()) { logf("[probe] %u instances read, all empty.", g.probe_count); return; }
	auto med = [](std::vector<float> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
	auto mn = [](const std::vector<float> &v) { return *std::min_element(v.begin(), v.end()); };
	auto mx = [](const std::vector<float> &v) { return *std::max_element(v.begin(), v.end()); };
	logf("[probe] %u of %u TLAS instances (every %u%s, %u empty). Camera at (%.1f, %.1f, %.1f).", g.probe_count, g.probe_total, g.probe_stride,
		g.probe_stride == 1 ? "st" : g.probe_stride == 2 ? "nd" : g.probe_stride == 3 ? "rd" : "th", zero, g.probe_cam[0], g.probe_cam[1], g.probe_cam[2]);
	logf("    distance of instance origin to CAMERA: min %.1f  median %.1f  max %.1f m", mn(dcam), med(dcam), mx(dcam));
	logf("    distance of instance origin to WORLD ORIGIN: min %.1f  median %.1f  max %.1f m", mn(dorg), med(dorg), mx(dorg));
	logf("    -> %s", med(dorg) < med(dcam) * 0.5f ? "instances look CAMERA-RELATIVE (press F8 to switch space)" :
		med(dcam) < med(dorg) * 0.5f ? "instances look ABSOLUTE world space (default)" : "inconclusive");
	logf("    unscaled rotation in %u of %zu instances", rot, dcam.size());
	std::string ms, fs;
	for (const auto &[k, v] : masks) { char b[32]; snprintf(b, sizeof(b), " 0x%02x:%u", k, v); ms += b; }
	for (const auto &[k, v] : flags) { char b[32]; snprintf(b, sizeof(b), " 0x%02x:%u", k, v); fs += b; }
	logf("    instance masks:%s", ms.c_str());
	logf("    instance flags:%s  (1 = cull disable, 2 = front CCW, 4 = force opaque, 8 = force non-opaque)", fs.c_str());
	std::sort(nears.begin(), nears.end(), [](const near_inst &a, const near_inst &b) { return a.d < b.d; });
	for (size_t i = 0; i < nears.size() && i < 5; ++i)
		logf("    nearest #%zu: %.1f m  at (%.1f, %.1f, %.1f)  mask 0x%02x flags 0x%02x id %u", i, nears[i].d,
			nears[i].t[0], nears[i].t[1], nears[i].t[2], nears[i].mask, nears[i].flags, nears[i].id);
}

// ---------------------------------------------------------------------------------------------------
// Per-frame
// ---------------------------------------------------------------------------------------------------
static std::atomic<int> g_mode{ 0 }, g_space{ 0 }, g_older{ 0 }, g_mask_idx{ 0 };
#include "entities.hpp"
#include "effects.hpp"
#include "rr.hpp"
static constexpr int MODE_COUNT = 10;
static std::atomic<bool> g_req_gbuf{ false };
static uint64_t g_gbuf_auto_at = 0;
static const uint8_t g_masks[] = { 0xFF, 0x01, 0x02, 0xFC };   // F6: all, mask 1 only, mask 2 only, everything else
static const char *mode_name(int m)
{
	static const char *n[] = { "off", "match (green = BVH matches image)", "instance colours", "ambient occlusion (BVH only)", "hit distance",
		"hybrid AO (red = found only by the screen-space fallback)", "G-buffer (RT0 | RT1 / RT2 | RT3, alpha strip at the top)",
		"motion vectors (hue = direction, brightness = speed)",
		"motion sources (blue = camera only, green = still object, white = moving object, red = new object, orange = character)",
		"mask candidates (stencil | TAA R8 mask / half-res RG8 red | green)" };
	return n[m];
}

static void settings_autosave();   // settings_ui.hpp
static void on_reshade_present(effect_runtime *runtime)
{
#ifdef FC6_RELEASE
	if (runtime->is_key_pressed(VK_F3))
	{
		const int t = g_taa_mode == 4 ? 0 : 4;
		g_taa_mode = t;
		logf("[F3] Upscaler: %s", t ? upscaler_name(g_upscaler) : "off (FC6's TAA)");
	}
#else
	if (runtime->is_key_pressed(VK_F9))
	{
		const int m = (g_mode + 1) % MODE_COUNT;
		g_mode = m;
		logf("[F9] View: %s", mode_name(m));
	}
	if (runtime->is_key_pressed(VK_F8))
	{
		g_space = g_space ^ 1;
		logf("[F8] TLAS space: %s", g_space ? "camera-relative" : "absolute world");
	}
	if (runtime->is_key_pressed(VK_F2))
	{
		g_trace_armed = true;
		logf("[F2] Tracing the next frame.");
	}
	if (runtime->is_key_pressed(VK_F3) && runtime->is_key_down(VK_SHIFT))
	{
		const int j = (g_rr_jit + 1) % 4;
		g_rr_jit = j;
		logf("[Shift+F3] RR jitter signs: x %s, y %s", (j & 1) ? "flipped" : "normal", (j & 2) ? "flipped" : "normal");
	}
	else if (runtime->is_key_pressed(VK_F3) && runtime->is_key_down(VK_CONTROL))
	{
		static const char *names[] = { "row-vector (transposed)", "as FC6 stores them", "none" };
		const int m = (g_rr_mats + 1) % 3;
		g_rr_mats = m;
		logf("[Ctrl+F3] RR camera matrices: %s", names[m]);
	}
	else if (runtime->is_key_pressed(VK_F3))
	{
		static const char *names[] = { "ON (FC6's TAA unchanged)", "OFF (all detected temporal passes skipped)", "only temporal pass #1 skipped", "only temporal pass #2 skipped",
			"DLSS Ray Reconstruction in place of FC6's TAA resolve" };
		static const int next[5] = { 4, 2, 3, 0, 1 };   // on -> RR -> off -> pass 1 off -> pass 2 off -> on
		const int m = next[g_taa_mode % 5];
		g_taa_mode = m; g_taa_skipped = 0; g_taa_failed = 0;
		logf("[F3] TAA: %s", names[m]);
	}
#endif
	if (runtime->is_key_pressed(VK_F4))
	{
		static const char *names[] = { "FC6's denoiser (always)", "RAW rays, FC6's denoiser bypassed (always)", "OFF (black: test that the right buffer is replaced)",
			"AUTO: raw rays into Ray Reconstruction while F3 RR is on, FC6's denoiser otherwise" };
#ifdef FC6_RELEASE
		const int m = g_refl_mode == 3 ? 0 : g_refl_mode == 0 ? 1 : 3;   // without the black test picture
#else
		const int m = (g_refl_mode + 1) % 4;
#endif
		g_refl_mode = m;
		g_refl_replaced = 0; g_refl_missed = 0;
		logf("[F4] Reflections: %s", names[m]);
	}
	const bool shift = runtime->is_key_down(VK_SHIFT);
	if (shift && runtime->is_key_pressed(VK_F10))
	{
		const int m = g_water_mode.load() ? 0 : 1;
		g_water_mode = m;
		logf("[Shift+F10] Ocean reflections: %s%s", m ? "ON" : "OFF", m && g_taa_mode != 4 ? " - needs F3 Ray Reconstruction on" : "");
	}
	else if (runtime->is_key_pressed(VK_F10))
	{
		static const char *names[] = { "OFF", "ON (added to FC6's lighting)", "GI ONLY (debug: albedo x indirect, nothing else)" };
		const int m = (g_gi_mode + 1) % 3;
		g_gi_mode = m;
		logf("[F10] ReSTIR GI: %s%s", names[m], m != 0 && g_taa_mode != 4 ? " - needs F3 Ray Reconstruction on" : "");
	}
#ifndef FC6_RELEASE
	if (runtime->is_key_pressed(VK_F5))
	{
		g_refl_want = true;
		if (!g_req_gbuf.exchange(true))
			logf("[F5] G-buffer analysis + dump requested (runs at the next traced frame, view on or off).");
		g_req_masks = true; g_mask_wanted = true;
	}
	if (runtime->is_key_pressed(VK_F6))
	{
		g_mask_idx = (g_mask_idx + 1) % 4;
		logf("[F6] BVH instance mask: 0x%02X%s", g_masks[g_mask_idx], g_mask_idx == 0 ? " (all)" : g_mask_idx == 3 ? " (everything except 0x01 and 0x02)" : " only");
	}
	if (runtime->is_key_pressed(VK_F7))
	{
		g_older = g_older ^ 1;
		logf("[F7] Camera slot: %s", g_older ? "older" : "newest");
	}
#endif
	settings_autosave();
}

struct stats { uint32_t shown = 0, traced = 0, no_tlas = 0, no_depth = 0, no_cam = 0, busy = 0; };
static stats g_stats;
static ULONGLONG g_last_report = 0;

// Called while recording our graphics list at Present: reads the captured images back once all arrived.
static void refl_schedule(ID3D12GraphicsCommandList4 *l)
{
	if (!g_refl_want || g.refl_fence != 0) return;
	std::lock_guard<std::mutex> lock(g_refl_mutex);
	if ((g_refl_done & 3) != 3)
	{
		if (++g.refl_wait == 300)
		{
			logf("[refl] No reflection DispatchRays output captured in 300 frames (%u reflection dispatches seen). Are DXR reflections on?", g_refl_rays);
			g_refl_want = false; g.refl_wait = 0; g_refl_done = 0;
		}
		return;
	}
	UINT64 off = 0;
	for (int k = 0; k < REFL_SLOTS; ++k)
	{
		if (!(g_refl_done & (1u << k)) || !g_refl_tex[k]) continue;
		const D3D12_RESOURCE_DESC d = g_refl_tex[k]->GetDesc();
		UINT64 total = 0;
		g.dev->GetCopyableFootprints(&d, 0, 1, off, &g.refl_fp[k], &g.refl_rows[k], &g.refl_row_bytes[k], &total);
		off = (g.refl_fp[k].Offset + total + D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1) & ~static_cast<UINT64>(D3D12_TEXTURE_DATA_PLACEMENT_ALIGNMENT - 1);
	}
	if (off > g.refl_rb_size)
	{
		release(g.refl_rb);
		g.refl_rb = make_buffer(off, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
		g.refl_rb_size = g.refl_rb ? off : 0;
		if (!g.refl_rb) { logf("[refl] Readback allocation failed."); g_refl_want = false; return; }
	}
	g.refl_mask = 0;
	for (int k = 0; k < REFL_SLOTS; ++k)
	{
		if (!(g_refl_done & (1u << k)) || !g_refl_tex[k]) continue;
		transition(l, g_refl_tex[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
		D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
		dst.pResource = g.refl_rb; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = g.refl_fp[k];
		src.pResource = g_refl_tex[k]; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
		l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
		transition(l, g_refl_tex[k], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
		g.refl_mask |= 1u << k;
		g.refl_src[k] = g_refl_src[k];
	}
	g.refl_fence = ~0ull;   // set to the real fence value after this list is submitted
	g_refl_want = false; g_refl_done = 0; g.refl_wait = 0;
	logf("[refl] Captured raw radiance res=%llx, hit distance res=%llx, %d denoiser outputs.",
		static_cast<unsigned long long>(g.refl_src[0]), static_cast<unsigned long long>(g.refl_src[1]),
		__popcnt(g.refl_mask >> 2));
}

// Two reads of one small TLAS: where its instances are relative to the camera, and how they move.
// F5 mask dump: header + the whole mask buffer, for tools/mask_dump.py
struct mask_header
{
	char magic[8]; uint32_t w, h, pitch_f, pitch_h, pitch_s, scr_fmt, valid, pad;
	uint64_t off_r8, off_rg8, off_scr, size; float cam[3], pad2;
};
static void mask_report()
{
	if (!g.mk_pending || g.fence_t->GetCompletedValue() < g.mk_fence) return;
	g.mk_pending = false;
	const uint8_t *p = nullptr;
	D3D12_RANGE r = { 0, static_cast<SIZE_T>(g.mk_size) };
	if (FAILED(g.mask_rb->Map(0, &r, reinterpret_cast<void **>(const_cast<uint8_t **>(&p)))) || !p) { logf("[mask] Readback map failed."); return; }
	CreateDirectoryW((g_dir + L"fc6_rtgi_dump").c_str(), nullptr);
	wchar_t name[64];
	swprintf(name, 64, L"fc6_rtgi_dump\\masks_%02u.bin", g.mk_count);
	if (FILE *f = _wfopen((g_dir + name).c_str(), L"wb"))
	{
		mask_header hd = {};
		memcpy(hd.magic, "FC6MASK1", 8);
		hd.w = g.w; hd.h = g.h; hd.pitch_f = g.mk_pitch_f; hd.pitch_h = g.mk_pitch_h; hd.pitch_s = g.mk_pitch_s;
		hd.scr_fmt = static_cast<uint32_t>(g.mk_scr_fmt); hd.valid = g.mk_valid;
		hd.off_r8 = g.mk_off_r8; hd.off_rg8 = g.mk_off_rg8; hd.off_scr = g.mk_off_scr; hd.size = g.mk_size; memcpy(hd.cam, g.mk_cam, 12);
		fwrite(&hd, sizeof(hd), 1, f);
		fwrite(p, 1, static_cast<size_t>(g.mk_size), f);
		fclose(f);
		logf("[mask] Wrote fc6_rtgi_dump\\masks_%02u.bin (stencil %s, TAA R8 mask %s, half-res RG8 %s, screenshot %s).", g.mk_count,
			g.mk_valid & 1 ? "yes" : "NO", g.mk_valid & 2 ? "yes" : "NO", g.mk_valid & 4 ? "yes" : "NO", g.mk_scr_fmt ? "yes" : "NO");
		++g.mk_count;
	}
	else
		logf("[mask] Could not create the dump file.");
	D3D12_RANGE none = { 0, 0 };
	g.mask_rb->Unmap(0, &none);
}

static void small_report()
{
	if (g.sp_phase != 2 || g.fence_t->GetCompletedValue() < g.sp_fence) return;
	g.sp_phase = 0;
	const uint8_t *p = nullptr;
	D3D12_RANGE r = { 0, 2 * 65536 };
	if (FAILED(g.sp_rb->Map(0, &r, reinterpret_cast<void **>(const_cast<uint8_t **>(&p)))) || !p) return;
	struct inst { float m[12]; uint32_t idmask, contrib; uint64_t blas; };
	auto get = [&](int s, uint32_t i) { inst x; memcpy(&x, p + s * 65536 + i * 64, 64); return x; };
	const float *cam = g.sp_cam[0];
	const float cam_move = dist3(g.sp_cam[1], g.sp_cam[0]);
	const uint32_t n = std::min(g.sp_count[0], g.sp_count[1]);
	std::vector<float> dcam, disp;
	uint32_t empty = 0, moved = 0, blas_changed = 0, near10 = 0;
	std::unordered_map<uint64_t, uint32_t> blases; std::unordered_map<uint32_t, uint32_t> masks, ids;
	struct row { float d, t[3], mv; uint32_t mask, flags, id; bool blas_changed; };
	std::vector<row> rows;
	for (uint32_t i = 0; i < g.sp_count[0]; ++i)
	{
		const inst a = get(0, i);
		if (a.blas == 0) { ++empty; continue; }
		const float t[3] = { a.m[3], a.m[7], a.m[11] };
		const float d = dist3(t, cam);
		dcam.push_back(d); if (d < 10) ++near10;
		++blases[a.blas]; ++masks[a.idmask >> 24]; ++ids[a.idmask & 0xffffff];
		float mvd = -1; bool bc = false;
		if (i < n)
		{
			const inst b = get(1, i);
			const float tb[3] = { b.m[3], b.m[7], b.m[11] };
			mvd = dist3(tb, t); bc = b.blas != a.blas;
			if (bc) ++blas_changed;
			if (memcmp(a.m, b.m, 48) != 0) { ++moved; disp.push_back(mvd); }
		}
		rows.push_back({ d, { t[0], t[1], t[2] }, mvd, a.idmask >> 24, a.contrib >> 24, a.idmask & 0xffffff, bc });
	}
	D3D12_RANGE w = { 0, 0 };
	g.sp_rb->Unmap(0, &w);
	logf("[small] TLAS va=%llx (%s queue): %u instances, then %u; %u builds and %llu frames between the two reads; camera moved %.2f m. Camera at (%.1f, %.1f, %.1f).",
		static_cast<unsigned long long>(g.sp_va), g.sp_gfx ? "graphics" : "compute", g.sp_count[0], g.sp_count[1], g.sp_builds[1] - g.sp_builds[0],
		static_cast<unsigned long long>(g.sp_frame[1] - g.sp_frame[0]), cam_move, cam[0], cam[1], cam[2]);
	if (dcam.empty()) { logf("[small]   all %u instances empty.", empty); return; }
	auto med = [](std::vector<float> v) { std::sort(v.begin(), v.end()); return v[v.size() / 2]; };
	logf("[small]   %zu used (%u empty), %zu distinct meshes, %zu distinct IDs; within 10 m of the camera: %u; distance to camera min %.1f median %.1f max %.1f m",
		dcam.size(), empty, blases.size(), ids.size(), near10, *std::min_element(dcam.begin(), dcam.end()), med(dcam), *std::max_element(dcam.begin(), dcam.end()));
	logf("[small]   between the reads: %u transforms changed (median %.3f m, max %.3f m), %u mesh (BLAS) addresses changed",
		moved, disp.empty() ? 0.0f : med(disp), disp.empty() ? 0.0f : *std::max_element(disp.begin(), disp.end()), blas_changed);
	std::string ms;
	for (const auto &[k, v] : masks) { char b[32]; snprintf(b, sizeof(b), " 0x%02x:%u", k, v); ms += b; }
	logf("[small]   instance masks:%s", ms.c_str());
	std::sort(rows.begin(), rows.end(), [](const row &a, const row &b) { return a.d < b.d; });
	for (size_t i = 0; i < rows.size() && i < 8; ++i)
		logf("[small]   nearest #%zu: %.1f m at (%.1f, %.1f, %.1f), moved %.3f m%s, mask 0x%02x flags 0x%02x id %u", i, rows[i].d,
			rows[i].t[0], rows[i].t[1], rows[i].t[2], rows[i].mv, rows[i].blas_changed ? " (new mesh address)" : "", rows[i].mask, rows[i].flags, rows[i].id);
}

#ifdef FC6_RELEASE
static constexpr ULONGLONG REPORT_MS = 60000;
#else
static constexpr ULONGLONG REPORT_MS = 5000;
#endif
static void on_present(command_queue *queue, swapchain *sc, const rect *, const rect *, uint32_t, const rect *)
{
	uint64_t frame;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		frame = ++g_frame;
		g_present_count = frame;
	}
	if (static bool asked = false; !asked)
	{
		asked = true;
		uint32_t v = 0;
		if (sc->get_device()->get_property(device_properties::vendor_id, &v)) g_vendor = v;
		uint32_t id = 0; if (sc->get_device()->get_property(device_properties::device_id, &id)) g_device_id = id;
		if (g_first_start && v == AMD) g_denoiser = 3;   // Ray Regeneration where the card has it, RELAX elsewhere
		logf("[gpu] Graphics card maker: %s (%04x:%04x), GI candidates: %s.", vendor_name(), v, id, gi_light() ? "light" : "full");
	}
	{	// cutscene: a 3D scene, and the camera not the player's eyes for half a second (the phone, menus and the map have no frames in between anyway)
		static int away = 0; away = g_ent_here.load() ? 0 : std::min(away + 1, 1000); g_fg_cutscene = away > 30;
	}
	if (fg.live) { fg.hdr_pq = sc->get_color_space() == color_space::hdr10_st2084; fg_on_present(); }
	taa_on_present(sc, frame);
	rr_on_present(reinterpret_cast<ID3D12Device *>(sc->get_device()->get_native()), reinterpret_cast<ID3D12CommandQueue *>(queue->get_native()), frame);
	const ULONGLONG now = GetTickCount64();
	if (now - g_last_report > REPORT_MS)
	{
		g_log_hold = true;
		if (g_last_report != 0 && (g_mode != 0 || g_stats.traced))
			logf("[status] view=%s mask=0x%02X space=%s slot=%s | lately: shown %u, traced %u, skipped: no TLAS %u, no depth %u, no camera %u, busy %u",
				mode_name(g_mode), g_masks[g_mask_idx], g_space ? "relative" : "absolute", g_older ? "older" : "newest",
				g_stats.shown, g_stats.traced, g_stats.no_tlas, g_stats.no_depth, g_stats.no_cam, g_stats.busy);
		if (g_mv_acc_frames)
		{
			const uint64_t *a = g_mv_acc; const double f = static_cast<double>(g_mv_acc_frames);
			const double px = static_cast<double>(std::max<uint64_t>(1, a[8] - a[16])), in = static_cast<double>(std::max<uint64_t>(1, a[0]));
			logf("[motion] %u frames: %.0f instances/frame: unmoved, same slot %.1f%%, unmoved, elsewhere in the list %.1f%%, moved %.1f%% (%.0f/frame), new %.1f%%",
				g_mv_acc_frames, a[0] / f, 100 * a[1] / in, 100 * a[2] / in, 100 * a[3] / in, a[5] / f, 100 * a[4] / in);
			logf("[motion]   pixels: sky %.1f%%, camera only %.1f%%, still objects %.1f%%, moving objects %.1f%%, new objects %.1f%%, characters %.1f%% (BVH surface there: %.1f%% of them), no last frame %.1f%% | mean motion %.2f px, mean object motion %.3f px",
				100 * a[9] / px, 100 * a[10] / px, 100 * a[11] / px, 100 * a[12] / px, 100 * a[13] / px, 100 * a[14] / px,
				100.0 * a[18] / std::max<uint64_t>(1, a[14]),
				100.0 * a[16] / std::max<uint64_t>(1, a[8]), a[15] / 16.0 / px, a[17] / 16.0 / px);
			memset(g_mv_acc, 0, sizeof(g_mv_acc)); g_mv_acc_frames = 0;
		}
		{
			std::lock_guard<std::mutex> lock(g_mutex);
			std::string list;
			for (auto it = g_small.begin(); it != g_small.end();)
			{
				if (it->second.builds_win == 0) { it = g_small.erase(it); continue; }
				char b[96]; snprintf(b, sizeof(b), " %u inst x%u (%s)", it->second.count, it->second.builds_win, it->second.gfx ? "gfx" : "cs");
				list += b; it->second.builds_win = 0; ++it;
			}
			if (g_last_report != 0 && !list.empty() && list.size() < 900) logf("[tlas] Small TLASes built lately:%s", list.c_str());
		}
		if (const uint32_t r = g_resizes.exchange(0); g_last_report != 0 && r > 1)
			logf("[swapchain] %u swap chain resizes lately: the game keeps switching fullscreen (focus lost?).", r);
		if (g_last_report != 0) { rr_report(); camera_report(); fg_report(); }
		if (g_last_report != 0 && g_taa_mode != 0)
			logf("[status] TAA mode %d: passes skipped %u, could not skip %u", static_cast<int>(g_taa_mode), g_taa_skipped.exchange(0), g_taa_failed.exchange(0));
		if (g_last_report != 0 && refl_mode_now() != 0)
			if (refl_mode_now() == 1) { logf("[refl] lately: clean-up pass %u times (hybrid reflections in %u%s), plain copy %u (noise filter %.2f)", g_rc.runs, g_rhit_used.exchange(0), g_refl_hybrid.load() ? "" : ", off in settings", g_rc.fallbacks, g_refl_smooth.load()); g_rc.runs = g_rc.fallbacks = 0; }
			logf("[status] reflections %s%s: replaced in %u frames, not found %u", refl_mode_now() == 1 ? "RAW" : "OFF", g_refl_mode == 3 ? " (auto, RR on)" : "",
				g_refl_replaced.exchange(0), g_refl_missed.exchange(0));
		g_stats = {};
		g_last_report = now;
		g_log_hold = false;
		if (g_log) fflush(g_log);
	}

#ifdef FC6_RELEASE
	// the reflection clean-up needs the device; the debug views below are left out
	if (refl_mode_now() != 0 && !g.dev && !g.failed && FAILED(reinterpret_cast<ID3D12Device *>(sc->get_device()->get_native())->QueryInterface(IID_PPV_ARGS(&g.dev))))
	{ g.failed = true; logf("[refl] This device has no ray tracing interface."); }
	std::lock_guard<std::mutex> old(g.early_mutex);
	for (size_t i = 0; i < g.graveyard.size();)
		if (frame > g.graveyard[i].first + 8) { g.graveyard[i].second->Release(); g.graveyard.erase(g.graveyard.begin() + i); }
		else ++i;
}
#else
	const int mode = g_mode;
	if (refl_mode_now() != 0 && !g.ok && !g.failed)   // F4 needs our device objects, even with the debug view off
	{
		g.ok = gpu_init(reinterpret_cast<ID3D12Device *>(sc->get_device()->get_native()));
		if (!g.ok) { gpu_shutdown(); g.failed = true; logf("[gpu] Phase 1 disabled."); return; }
	}
	// With the view off, nothing runs, except an F5 request (or a probe still in flight): that traces in the
	// background without showing anything.
	const bool background = mode == 0 && (g_req_gbuf || g.probe_pending || g_refl_want || g.refl_fence != 0 || g_req_masks || g.mk_pending);
	if (g.refl_fence != 0 && g.refl_fence != ~0ull && g.fence_g->GetCompletedValue() >= g.refl_fence)
	{
		write_refl();
		g.refl_fence = 0;
	}
	g_early_wanted = !g.failed && (mode != 0 || background);
	g_mask_wanted = !g.failed && (mode == 9 || g_req_masks);
	{
		// release old early-copy textures once FC6's command lists that used them have certainly finished
		std::lock_guard<std::mutex> lock(g.early_mutex);
		for (size_t i = 0; i < g.graveyard.size();)
			if (frame > g.graveyard[i].first + 8) { g.graveyard[i].second->Release(); g.graveyard.erase(g.graveyard.begin() + i); }
			else ++i;
	}
	if ((mode == 0 && !background) || g.failed)
	{
		for (auto &f : g.out_frame) f = 0;   // never show a stale image when the view is switched back on
		return;
	}
	if (!g.ok)
	{
		g.ok = gpu_init(reinterpret_cast<ID3D12Device *>(sc->get_device()->get_native()));
		if (!g.ok) { gpu_shutdown(); g.failed = true; logf("[gpu] Phase 1 disabled."); return; }
	}
	probe_report();
	small_report();
	mask_report();

	auto *gq = reinterpret_cast<ID3D12CommandQueue *>(queue->get_native());
	auto *bb = reinterpret_cast<ID3D12Resource *>(sc->get_current_back_buffer().handle);
	const D3D12_RESOURCE_DESC bd = bb->GetDesc();

	// Inputs for a new trace.
	tlas_build tl;
	small_tlas sm = {}; uint64_t sm_va = 0;
	bool have_tlas;
	ID3D12CommandQueue *cq;
	D3D12_RESOURCE_STATES st[TRACKED];
	bool known[TRACKED];
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		cq = g_compute_queue;
		have_tlas = !g_builds.empty() && tlas_fresh(g_builds.back().frame, frame);
		if (have_tlas) tl = g_builds.back();     // latest SUBMITTED build: the trace runs after it on the same queue
		if (g.sp_phase == 0 && frame % 300 == 150 && !g_small.empty())
		{
			std::vector<uint64_t> keys;
			for (const auto &kv : g_small) if (tlas_fresh(kv.second.frame, frame)) keys.push_back(kv.first);
			std::sort(keys.begin(), keys.end());
			if (!keys.empty()) { sm_va = keys[g.sp_rr++ % keys.size()]; sm = g_small[sm_va]; }
		}
		else if (g.sp_phase == 1)
		{
			if (auto it = g_small.find(g.sp_va); it != g_small.end() && it->second.builds > g.sp_builds[0]) { sm_va = g.sp_va; sm = it->second; }
			else if (frame > g.sp_frame[0] + 60) g.sp_phase = 0;   // gone or no longer rebuilt
		}
		for (int t = 0; t < TRACKED; ++t) { st[t] = g_tracked_state[t]; known[t] = g_tracked_known[t]; }
	}
	ID3D12Resource *res[TRACKED];
	for (int t = 0; t < TRACKED; ++t) res[t] = reinterpret_cast<ID3D12Resource *>(g_tracked[t].load());
	ID3D12Resource *depth = res[0];
	const D3D12_RESOURCE_STATES depth_state = st[0];
	const bool depth_known = known[0];
	uint32_t early_done;
	{
		std::lock_guard<std::mutex> lock(g_mutex);
		early_done = g_early_done;
		g_early_done = 0;
	}
	ID3D12Resource *gb_src[4];
	bool gb_known = true;
	for (int i = 0; i < 4; ++i) { gb_src[i] = res[i + 1]; gb_known &= res[i + 1] != nullptr && known[i + 1]; }
	camera_slot cam = {};
	const float aspect = static_cast<float>(bd.Width) / static_cast<float>(bd.Height);
	bool can_trace = true;
	if (!have_tlas || cq == nullptr) { ++g_stats.no_tlas; can_trace = false; }
	else if (!depth || !depth_known) { ++g_stats.no_depth; can_trace = false; }
	else if (!get_camera(aspect, g_older != 0, cam)) { ++g_stats.no_cam; can_trace = false; }
	if (can_trace && !gpu_prepare(bb, depth, gb_src)) { ++g_stats.busy; can_trace = false; }
	const bool copy_gb = can_trace && g.gb_ready && gb_known;
	if (!g.out[0])
		return;

	const UINT64 done_g = g.fence_g->GetCompletedValue(), done_t = g.fence_t->GetCompletedValue();
	const UINT k = static_cast<UINT>(frame % RING);
	if (g.gf[k] > done_g)
	{ ++g_stats.busy; return; }                         // graphics allocator k still in use
	if (g.tf[k] > done_t)
	{ ++g_stats.busy; can_trace = false; }              // slot k still being traced

	// Newest finished debug image (not slot k if we are about to overwrite it).
	int show = -1;
	uint64_t best = 0;
	for (UINT i = 0; i < RING; ++i)
		if (g.out_frame[i] != 0 && g.tf[i] <= done_t && g.out_frame[i] > best && !(can_trace && i == k))
		{ best = g.out_frame[i]; show = static_cast<int>(i); }

	if (background) show = -1;
	if (show < 0 && !can_trace)
		return;

	const bool want_motion = can_trace && (mode == 7 || mode == 8) && tl.inst_va != 0;
	if (g.mv_stats_pending[k] && g.tf[k] <= done_t && g.mv_rb_ptr)
	{
		// stats of the last frame traced in slot k (finished): accumulate for the 5-second report
		const uint32_t *v = g.mv_rb_ptr + k * 64;
		for (int i = 0; i < 19; ++i) g_mv_acc[i] += v[i];
		++g_mv_acc_frames;
		g.mv_stats_pending[k] = false;
	}
	bool do_small = false;
	if (can_trace)
	{
		constants c = {};
		memcpy(c.inv_view, cam.inv_view, 64);
		memcpy(c.inv_proj, cam.inv_proj, 64);
		memcpy(c.view_proj, cam.view_proj, 64);
		memcpy(c.cam_pos, cam.pos, 12);
		c.size[0] = static_cast<float>(bd.Width); c.size[1] = static_cast<float>(bd.Height);
		c.size[2] = 1.0f / c.size[0]; c.size[3] = 1.0f / c.size[1];
		c.mode[0] = static_cast<uint32_t>(mode) | (static_cast<uint32_t>(g_masks[g_mask_idx]) << 8); c.mode[1] = static_cast<uint32_t>(g_space.load()); c.mode[2] = static_cast<uint32_t>(frame);
		c.params[0] = g_dbg_bright.load() > 0 ? g_dbg_bright.load() : g.out_fmt == DXGI_FORMAT_R10G10B10A2_UNORM ? 0.6f : g.out_fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? 2.5f : 1.0f;
		c.params[1] = 2.0f;      // AO radius in metres
		c.params[2] = 5000.0f;   // max primary ray length
		c.params[3] = cam.near_z;
		// Probes (one at a time): G-buffer analysis on F5 and automatically 2 s after tracing starts and then every
		// ~30 s; otherwise the TLAS instance probe every 300 frames, sampled across the whole instance list.
		if (g_gbuf_auto_at == 0) g_gbuf_auto_at = frame + 120;
		// wait for an early copy (the Present-time copy has an overwritten RT2), unless they keep failing
		const bool gb_good = early_done == 0xF || g.late_streak > 120;
		const bool gb_probe = !g.probe_pending && copy_gb && gb_good && (g_req_gbuf || frame >= g_gbuf_auto_at);
		const bool inst_probe = !g.probe_pending && !gb_probe && tl.inst_va != 0 && frame % 300 == 0;
		const uint32_t stride = std::max<uint32_t>(1, (tl.count + PROBE_MAX - 1) / PROBE_MAX);
		const uint32_t probe_count = std::min<uint32_t>(PROBE_MAX, tl.count / stride);
		c.mode[3] = inst_probe ? probe_count * 16 : 0;
		c.extra[0] = stride; c.extra[1] = GB_GRID_W; c.extra[2] = GB_GRID_H;
		c.masks[0] = g.mk_pitch_f; c.masks[1] = static_cast<uint32_t>(g.mk_off_r8); c.masks[2] = static_cast<uint32_t>(g.mk_off_rg8); c.masks[3] = g.mk_pitch_h;
		c.masks2[0] = (g.mk_stencil ? 1u : 0u) | g_mask_seen.load();
		do_small = sm_va != 0 && sm.inst_va != 0 && sm.count != 0 && !inst_probe;
		if (do_small) { c.mode[3] = std::min<uint32_t>(sm.count, 1000) * 16; c.extra[0] = 1; }
		// motion vectors: only for the motion views for now (Ray Reconstruction will need them every frame)
		if (want_motion)
		{
			const bool prev_ok = g.mv_prev_frame != 0 && g.mv_prev_frame + 1 == frame;
			memcpy(c.prev_view_proj, prev_ok ? g.mv_prev_cam.view_proj : cam.view_proj, 64);
			c.jit[0] = cam.jx * cam.wsign; c.jit[1] = cam.jy * cam.wsign;
			c.jit[2] = prev_ok ? g.mv_prev_cam.jx * g.mv_prev_cam.wsign : c.jit[0];
			c.jit[3] = prev_ok ? g.mv_prev_cam.jy * g.mv_prev_cam.wsign : c.jit[1];
			c.motion[0] = std::min<uint32_t>(tl.inst_va ? tl.count : 0, MOTION_SNAP_MAX);
			c.motion[1] = g.mv_prev_count;
			c.motion[2] = g.mv_parity;
			c.motion[3] = (prev_ok ? 1u : 0u) | (copy_gb ? 2u : 0u);   // bit 1: this frame's G-buffer copy (character mask)
		}
		memcpy(g.cb_ptr + k * CB_SLOT, &c, sizeof(c));
		if (gb_probe)
		{
			// F5 runs also dump the full images (at most 8 per session; ~65 MB each at 1440p)
			g.dump_this = g_req_gbuf && g.dump_count < 8 && dump_prepare();
			logf("[gbuffer] Running the analysis%s.", g.dump_this ? " + image dump" : g.dump_count >= 8 ? " (dump limit of 8 reached)" : "");
			if (g.dump_this) g.dump_cam = cam;
			g_req_gbuf = false;
			g_gbuf_auto_at = frame + 1800;
			g.probe_pending = true; g.probe_kind = 1;
		}
		else if (inst_probe)
		{
			g.probe_pending = true; g.probe_kind = 0; g.probe_count = probe_count; g.probe_stride = stride; g.probe_total = tl.count;
			memcpy(g.probe_cam, cam.pos, 12);
		}
	}

	// ---- graphics queue: show the newest finished image, copy this frame's depth ----
	ID3D12GraphicsCommandList4 *l = g.list_g;
	g.alloc_g[k]->Reset();
	l->Reset(g.alloc_g[k], nullptr);
	// F5 mask dump: wait 3 frames so FC6's lists of the dumped frame already carry the mask copies
	bool mk_dump = false;
	if (can_trace && g_req_masks && !g.mk_pending && g.mask_buf)
	{
		if (g.mk_req_frame == 0) g.mk_req_frame = frame + 3;
		else if (frame >= g.mk_req_frame)
		{
			g_req_masks = false; g.mk_req_frame = 0;
			if (g.mk_count >= 8) logf("[mask] Dump limit of 8 reached.");
			else
			{
				if (!g.mask_rb) g.mask_rb = make_buffer(g.mk_size, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_FLAG_NONE);
				mk_dump = g.mask_rb != nullptr;
			}
		}
	}
	if (mk_dump)
	{
		// FC6's finished frame (before our view replaces it), to see where the characters are
		const UINT bpp = bd.Format == DXGI_FORMAT_R16G16B16A16_FLOAT || bd.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS ? 8 : 4;
		g.mk_scr_fmt = DXGI_FORMAT_UNKNOWN;
		if (bpp == 4 && bd.Width == g.w && bd.Height == g.h)
		{
			transition(l, bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_SOURCE);
			D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
			dst.pResource = g.mask_buf; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT;
			dst.PlacedFootprint.Offset = g.mk_off_scr; dst.PlacedFootprint.Footprint = { bd.Format, g.w, g.h, 1, g.mk_pitch_s };
			src.pResource = bb; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; src.SubresourceIndex = 0;
			l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
			transition(l, bb, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_PRESENT);
			g.mk_scr_fmt = bd.Format;
		}
	}
	if (show >= 0)
	{
		transition(l, g.out[show], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
		transition(l, bb, D3D12_RESOURCE_STATE_PRESENT, D3D12_RESOURCE_STATE_COPY_DEST);
		l->CopyResource(bb, g.out[show]);
		transition(l, bb, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_PRESENT);
		transition(l, g.out[show], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
		++g_stats.shown;
	}
	if (can_trace)
	{
		// Make FC6's depth readable, copy it, and put it back exactly as the game left it.
		D3D12_RESOURCE_STATES read_state = depth_state;
		if (!(depth_state & D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE))
			read_state = (depth_state & (D3D12_RESOURCE_STATE_DEPTH_WRITE | D3D12_RESOURCE_STATE_DEPTH_READ))
				? (D3D12_RESOURCE_STATE_DEPTH_READ | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE)
				: D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
		l->SetDescriptorHeaps(1, &g.heap);
		l->SetComputeRootSignature(g.rs);
		l->SetComputeRootConstantBufferView(0, g.cb->GetGPUVirtualAddress() + k * CB_SLOT);
		l->SetComputeRootDescriptorTable(2, table(k, 0));
		transition(l, depth, depth_state, read_state);
		transition(l, g.depth_copy[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		l->SetPipelineState(g.pso_copy);
		l->Dispatch((g.w + 7) / 8, (g.h + 7) / 8, 1);
		transition(l, g.depth_copy[k], D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
		transition(l, depth, read_state, depth_state);
		if (g_mask_wanted && g.mask_buf)
		{
			// the stencil plane of FC6's depth buffer -> mask buffer (1 byte per pixel)
			static ID3D12Resource *checked = nullptr; static bool has_stencil = false;
			const D3D12_RESOURCE_DESC dd = depth->GetDesc();
			if (checked != depth)
			{
				checked = depth;
				D3D12_FEATURE_DATA_FORMAT_INFO fi = { dd.Format, 0 };
				has_stencil = SUCCEEDED(g.dev->CheckFeatureSupport(D3D12_FEATURE_FORMAT_INFO, &fi, sizeof(fi))) && fi.PlaneCount == 2;
				D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp = {}; UINT rows = 0; UINT64 row = 0, total = 0;
				if (has_stencil) g.dev->GetCopyableFootprints(&dd, 1, 1, 0, &fp, &rows, &row, &total);
				if (has_stencil && (row != g.w || dd.Width != g.w || dd.Height != g.h)) has_stencil = false;
				logf("[mask] Depth format %d: %s (stencil footprint format %d, %llu bytes per row).", static_cast<int>(dd.Format),
					has_stencil ? "stencil plane copied" : "no usable stencil plane", static_cast<int>(fp.Footprint.Format), static_cast<unsigned long long>(row));
			}
			if (has_stencil)
			{
				D3D12_PLACED_SUBRESOURCE_FOOTPRINT fp = {}; UINT rows = 0; UINT64 row = 0, total = 0;
				g.dev->GetCopyableFootprints(&dd, 1, 1, 0, &fp, &rows, &row, &total);
				fp.Offset = 0; fp.Footprint.RowPitch = g.mk_pitch_f;
				const bool move = (depth_state & D3D12_RESOURCE_STATE_COPY_SOURCE) == 0;
				if (move) transition(l, depth, depth_state, D3D12_RESOURCE_STATE_COPY_SOURCE);
				D3D12_TEXTURE_COPY_LOCATION dst = {}, src = {};
				dst.pResource = g.mask_buf; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = fp;
				src.pResource = depth; src.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; src.SubresourceIndex = 1;
				l->CopyTextureRegion(&dst, 0, 0, 0, &src, nullptr);
				if (move) transition(l, depth, D3D12_RESOURCE_STATE_COPY_SOURCE, depth_state);
				g.mk_stencil = true;
			}
		}
		if (copy_gb) g.late_streak = early_done == 0xF ? 0 : g.late_streak + 1;
		if (copy_gb && early_done == 0xF)
		{
			// this frame's G-buffer, saved at the end of its pass
			for (int i = 0; i < 4; ++i)
			{
				transition(l, g.gb_early[i], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE);
				transition(l, g.gb[k][i], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
				l->CopyResource(g.gb[k][i], g.gb_early[i]);
				transition(l, g.gb[k][i], D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
				transition(l, g.gb_early[i], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
			}
			if (g.early_frames++ == 0) logf("[gbuffer] Using early copies (taken at the end of the G-buffer pass).");
		}
		else if (copy_gb)
			for (int i = 0; i < 4; ++i)
			{
				if (i == 0 && g.late_frames++ % 600 == 0)
					logf("[gbuffer] Early copy missing (targets copied: 0x%x); falling back to copying at Present (RT2 may be overwritten).", early_done);
				const D3D12_RESOURCE_STATES gs = st[i + 1];
				const D3D12_RESOURCE_STATES src_state = (gs & D3D12_RESOURCE_STATE_COPY_SOURCE) ? gs : D3D12_RESOURCE_STATE_COPY_SOURCE;
				transition(l, gb_src[i], gs, src_state);
				transition(l, g.gb[k][i], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST);
				l->CopyResource(g.gb[k][i], gb_src[i]);
				transition(l, g.gb[k][i], D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_COMMON);
				transition(l, gb_src[i], src_state, gs);
			}
	}
	refl_schedule(l);
	if (FAILED(l->Close()))
	{ logf("[gpu] Graphics command list close failed; Phase 1 disabled."); g.failed = true; return; }
	ID3D12CommandList *gl[] = { l };
	gq->ExecuteCommandLists(1, gl);
	gq->Signal(g.fence_g, ++g.g_val);
	g.gf[k] = g.g_val;
	if (g.refl_fence == ~0ull) g.refl_fence = g.g_val;
	if (!can_trace)
		return;

	// ---- FC6's compute queue: trace after everything FC6 submitted there (its TLAS/BLAS builds) ----
	ID3D12GraphicsCommandList4 *lc = g.list_c;
	g.alloc_c[k]->Reset();
	lc->Reset(g.alloc_c[k], nullptr);
	lc->SetDescriptorHeaps(1, &g.heap);
	lc->SetComputeRootSignature(g.rs);
	lc->SetComputeRootConstantBufferView(0, g.cb->GetGPUVirtualAddress() + k * CB_SLOT);
	lc->SetComputeRootShaderResourceView(1, tl.tlas_va);
	lc->SetComputeRootDescriptorTable(2, table(k, 2));
	lc->SetComputeRootShaderResourceView(3, tl.inst_va ? tl.inst_va : g.probe_buf->GetGPUVirtualAddress());
	lc->SetComputeRootUnorderedAccessView(4, g.probe_buf->GetGPUVirtualAddress());
	lc->SetComputeRootUnorderedAccessView(5, g.motion_buf->GetGPUVirtualAddress());
	lc->SetComputeRootShaderResourceView(6, (g.mask_buf ? g.mask_buf : g.probe_buf)->GetGPUVirtualAddress());
	transition(lc, g.depth_copy[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	transition(lc, g.out[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
	for (int i = 0; i < 4; ++i)
		transition(lc, g.gb[k][i], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
	const uint32_t mv_count = std::min<uint32_t>(tl.count, MOTION_SNAP_MAX);
	if (want_motion)
	{
		// motion vectors: clear this frame's tables, snapshot + match the instances, then per pixel
		transition(lc, g.motion_buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		transition(lc, g.mv[k], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		lc->SetPipelineState(g.pso_mv_clear);
		lc->Dispatch(65536 / 64, 1, 1);
		uav_barrier(lc);
		lc->SetPipelineState(g.pso_mv_snap);
		lc->Dispatch((mv_count + 63) / 64, 1, 1);
		uav_barrier(lc);
		lc->SetPipelineState(g.pso_mv_moved);
		lc->Dispatch((mv_count + 63) / 64, 1, 1);
		uav_barrier(lc);
		lc->SetPipelineState(g.pso_motion);
		lc->Dispatch((g.w + 7) / 8, (g.h + 7) / 8, 1);
		uav_barrier(lc);
	}
	lc->SetPipelineState(g.pso_trace);
	lc->Dispatch((g.w + 7) / 8, (g.h + 7) / 8, 1);
	transition(lc, g.out[k], D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
	if (mk_dump) lc->CopyBufferRegion(g.mask_rb, 0, g.mask_buf, 0, g.mk_size);   // buffer promoted from COMMON
	if (want_motion)
	{
		transition(lc, g.mv[k], D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON);
		transition(lc, g.motion_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
		lc->CopyBufferRegion(g.mv_rb, static_cast<UINT64>(k) * 256, g.motion_buf, MOTION_STATS, 256);
		transition(lc, g.motion_buf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
	}
	const bool probing = g.probe_pending && g.probe_fence == 0;
	if (probing && g.probe_kind == 1)
	{
		const UINT bytes = GB_GRID_W * GB_GRID_H * static_cast<UINT>(sizeof(gb_sample));
		transition(lc, g.probe_buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		lc->SetPipelineState(g.pso_gbuf);
		lc->Dispatch((GB_GRID_W * GB_GRID_H + 63) / 64, 1, 1);
		if (g.dump_this)
		{
			ID3D12Resource *src[5] = { g.gb[k][0], g.gb[k][1], g.gb[k][2], g.gb[k][3], g.depth_copy[k] };
			for (int i = 0; i < 5; ++i)
			{
				transition(lc, src[i], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COPY_SOURCE);
				D3D12_TEXTURE_COPY_LOCATION dst = {}, srcl = {};
				dst.pResource = g.dump_rb; dst.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; dst.PlacedFootprint = g.dump_fp[i];
				srcl.pResource = src[i]; srcl.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX; srcl.SubresourceIndex = 0;
				lc->CopyTextureRegion(&dst, 0, 0, 0, &srcl, nullptr);
				transition(lc, src[i], D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE);
			}
		}
		transition(lc, g.probe_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
		lc->CopyBufferRegion(g.probe_rb, 0, g.probe_buf, 0, bytes);
		transition(lc, g.probe_buf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
	}
	else if (probing)
	{
		transition(lc, g.probe_buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		lc->SetPipelineState(g.pso_probe);
		lc->Dispatch((g.probe_count * 4 + 63) / 64, 1, 1);
		transition(lc, g.probe_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
		lc->CopyBufferRegion(g.probe_rb, 0, g.probe_buf, 0, static_cast<UINT64>(g.probe_count) * 64);
		transition(lc, g.probe_buf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
	}
	const uint32_t sp_n = std::min<uint32_t>(sm.count, 1000);
	if (do_small)
	{
		// read a small TLAS's instance list (the probe entry, all instances, into half sp_phase of sp_buf)
		const UINT64 off = static_cast<UINT64>(g.sp_phase) * 65536;
		lc->SetComputeRootShaderResourceView(3, sm.inst_va);
		lc->SetComputeRootUnorderedAccessView(4, g.sp_buf->GetGPUVirtualAddress() + off);
		transition(lc, g.sp_buf, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS);
		lc->SetPipelineState(g.pso_probe);
		lc->Dispatch((sp_n * 4 + 63) / 64, 1, 1);
		transition(lc, g.sp_buf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE);
		lc->CopyBufferRegion(g.sp_rb, off, g.sp_buf, off, static_cast<UINT64>(sp_n) * 64);
		transition(lc, g.sp_buf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON);
	}
	transition(lc, g.depth_copy[k], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
	for (int i = 0; i < 4; ++i)
		transition(lc, g.gb[k][i], D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON);
	if (FAILED(lc->Close()))
	{ logf("[gpu] Compute command list close failed; Phase 1 disabled."); g.failed = true; return; }
	ID3D12CommandList *cl[] = { lc };
	cq->Wait(g.fence_g, g.g_val);            // depth copy finished
	cq->ExecuteCommandLists(1, cl);
	cq->Signal(g.fence_t, ++g.t_val);
	g.tf[k] = g.t_val;
	g.out_frame[k] = background ? 0 : frame;
	if (probing) g.probe_fence = g.t_val;
	if (mk_dump)
	{
		g.mk_pending = true; g.mk_fence = g.t_val; memcpy(g.mk_cam, cam.pos, 12);
		g.mk_valid = (g.mk_stencil ? 1u : 0u) | g_mask_seen.load();
	}
	if (do_small)
	{
		const int ph = g.sp_phase;
		g.sp_count[ph] = sp_n; g.sp_builds[ph] = sm.builds; g.sp_frame[ph] = frame; memcpy(g.sp_cam[ph], cam.pos, 12);
		if (ph == 0) { g.sp_va = sm_va; g.sp_gfx = sm.gfx; g.sp_phase = 1; }
		else { g.sp_phase = 2; g.sp_fence = g.t_val; }
	}
	if (want_motion)
	{
		// this frame becomes "last frame" for the next one
		g.mv_stats_pending[k] = true;
		g.mv_prev_cam = cam; g.mv_prev_count = mv_count; g.mv_prev_frame = frame;
		g.mv_parity ^= 1;
	}

	if (g_stats.traced++ == 0)
	{
		static bool first = true;
		if (first)
		{
			first = false;
			logf("[trace] First traced frame: TLAS va=%llx (%u instances), depth state 0x%x, camera at (%.1f, %.1f, %.1f), jitter NDC (%+.6f, %+.6f).",
				static_cast<unsigned long long>(tl.tlas_va), tl.count, static_cast<unsigned>(depth_state), cam.pos[0], cam.pos[1], cam.pos[2], cam.jx, cam.jy);
		}
	}
}
#endif

static void on_destroy_device(device *)
{
	fx_shutdown();
	rr_shutdown();
	ent_shutdown();
	gpu_shutdown();
}

#ifndef FC6_RELEASE
#include "research.hpp"   // entity-injection research: logging only, left out of release builds
#endif
#include "settings_ui.hpp"

static const char *const VERSION_NAME = "1.0";
#ifdef FC6_RELEASE
#define HOTKEY_HELP "Settings: the FC6 RTGI tab in ReShade. F3 upscaler, F4 reflections, F10 GI, Shift+F10 ocean."
#else
#define HOTKEY_HELP "Debug build. F9 debug view, F6 BVH instance mask, F5 dump, F2 trace one frame, F3 TAA / upscaler, F4 reflections, F10 GI, Shift+F10 ocean."
#endif

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	switch (reason)
	{
	case DLL_PROCESS_ATTACH:
		if (!reshade::register_addon(module))
			return FALSE;
		log_open(module);
		logf("FC6 RTGI %s add-on loaded. " HOTKEY_HELP, VERSION_NAME); // = debug view (off / match / instances / AO / distance / hybrid AO), F6 = BVH instance mask, F5 = G-buffer + reflection dump, F4 = reflections FC6 / raw / off, F3 = TAA on / Ray Reconstruction / off / pass 1 off / pass 2 off, F10 = ReSTIR GI off / on / GI only (with RR), Shift+F10 = ocean reflections; settings panel in the ReShade overlay, F2 = trace one frame, F8 = TLAS space, F7 = camera slot.");
		settings_init();
		reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(on_bind_rts);
		reshade::register_event<reshade::addon_event::barrier>(on_barrier);
		reshade::register_event<reshade::addon_event::build_acceleration_structure>(on_build_as);
		reshade::register_event<reshade::addon_event::dispatch_rays>(on_dispatch_rays);
		reshade::register_event<reshade::addon_event::reset_command_list>(on_reset_cl);
		reshade::register_event<reshade::addon_event::execute_command_list>(on_execute);
		reshade::register_event<reshade::addon_event::destroy_resource>(on_destroy_resource);
		reshade::register_event<reshade::addon_event::map_buffer_region>(on_map_buffer);
		reshade::register_event<reshade::addon_event::unmap_buffer_region>(on_unmap_buffer);
		reshade::register_event<reshade::addon_event::present>(on_present);
		reshade::register_event<reshade::addon_event::reshade_present>(on_reshade_present);
		reshade::register_event<reshade::addon_event::destroy_device>(on_destroy_device);
		reshade::register_event<reshade::addon_event::init_pipeline>(on_init_pipeline);
		reshade::register_event<reshade::addon_event::destroy_pipeline>(on_destroy_pipeline);
		reshade::register_event<reshade::addon_event::bind_pipeline>(on_bind_pipeline);
		reshade::register_event<reshade::addon_event::draw>(on_draw);
		{   // per-draw callbacks: for the characters and moving things (entities.hpp); debug builds' F2 trace uses them too
			// always, so that switching those effects on works at once; while they're off the callbacks return right away
			reshade::register_event<reshade::addon_event::bind_vertex_buffers>(on_bind_vbs);
			reshade::register_event<reshade::addon_event::bind_index_buffer>(on_bind_ib);
			reshade::register_event<reshade::addon_event::bind_scissor_rects>(on_bind_scissors);
			reshade::register_event<reshade::addon_event::draw_or_dispatch_indirect>(on_draw_indirect);
			reshade::register_event<reshade::addon_event::bind_viewports>(on_bind_viewports);
			reshade::register_event<reshade::addon_event::bind_pipeline_states>(on_bind_states);
			g_ent_hooked = g_fx_hooked = true;
			reshade::register_event<reshade::addon_event::dispatch>(on_dispatch);   // FC6's lamps (and the F2 trace)
			reshade::register_event<reshade::addon_event::draw_indexed>(on_draw_indexed);
		}
		reshade::register_event<reshade::addon_event::destroy_command_list>(on_destroy_cl);
		reshade::register_event<reshade::addon_event::init_pipeline_layout>(on_init_layout);
		reshade::register_event<reshade::addon_event::destroy_pipeline_layout>(on_destroy_layout);
		reshade::register_event<reshade::addon_event::bind_descriptor_tables>(on_bind_tables);
		reshade::register_event<reshade::addon_event::push_constants>(on_push_constants);
		reshade::register_event<reshade::addon_event::push_descriptors>(on_push_descriptors);
#ifndef FC6_RELEASE
		reshade::register_event<reshade::addon_event::update_descriptor_tables>(on_update_tables);   // F2 trace only
		reshade::register_event<reshade::addon_event::copy_descriptor_tables>(on_copy_tables);   // F2 trace only
		{   // entity-injection research hooks: slow (per-draw work), only with Research=1 under [FC6_RTGI] in ReShade.ini
			bool research = false;
			reshade::get_config_value(nullptr, "FC6_RTGI", "Research", research);
			int dump = 0; reshade::get_config_value(nullptr, "FC6_RTGI", "DumpShaders", dump);
			if (dump) { dump_register(g_dir); logf("[research] Dumping shaders to fc6_rtgi_dump\\shaders (DumpShaders=1)."); }
			if (research) { research_register(g_dir); logf("[research] Research logging on (Research=1): expect a lower frame rate."); }
		}
#endif
		reshade::register_event<reshade::addon_event::init_device>(on_init_device);
		reshade::register_event<reshade::addon_event::destroy_swapchain>(on_destroy_swapchain);
		reshade::register_event<reshade::addon_event::init_swapchain>(on_init_swapchain);
		break;
	case DLL_PROCESS_DETACH:
		settings_shutdown();
		reshade::unregister_addon(module);
		fx_unhook(); fg_unhook();
		if (g_log) { fclose(g_log); g_log = nullptr; }
		break;
	}
	return TRUE;
}
