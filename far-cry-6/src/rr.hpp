// FC6 RTGI: DLSS Ray Reconstruction in place of FC6's TAA (F3 mode 4). Included by rtgi_p1.cpp after the
// GPU helpers.
//
// Where: inside FC6's own graphics command list, at the TAA resolve draw (temporal pass #2), which is skipped.
//   colour  FC6's composite before SMAA and TAA (temporal pass #1's input), HDR, jittered
//   guides  written by p1_rr.hlsl in the same list just before: depth (R32F), motion (camera, RG16F),
//           diffuse albedo, normals + roughness, specular albedo, from copies of G-buffer RT0/RT1 taken at the
//           end of FC6's G-buffer pass
//   output  our RGBA16F texture, copied into the resolve's target; FC6's tonemap, HDR10 and HUD follow as usual
// After it: FC6's descriptor heaps, root signatures, root arguments and pipeline are put back (restore_state).
// The RR feature is created at Present, on our own command list, once F3 reaches mode 4.
#include <psapi.h>
#include "nvsdk_ngx.h"
#include "nvsdk_ngx_helpers.h"
#include "nvsdk_ngx_helpers_dlssd_d3d.h"
#include "nvsdk_ngx_defs_dlssd.h"
#include "p1_rr_prep_cs.h"
#include "p1_gi_initial_cs.h"
#include "p1_gi_temporal_cs.h"
#include "p1_gi_spatial_cs.h"
#include "p1_gi_upsample_cs.h"
#include "p1_rr_down_cs.h"
#include "p1_rr_meter_cs.h"
#include "nr.hpp"
#include "p1_water_level_cs.h"
#include "p1_water_trace_cs.h"
#include "p1_refl_trace_cs.h"
#include "p1_ao_trace_cs.h"
#include "p1_detail_write_cs.h"
#include "p1_ent_motion_cs.h"
#include "p1_sun_trace_cs.h"
#include "p1_sun_dir_cs.h"
#include "p1_rr_resize_cs.h"
#include "p1_rr_guard_cs.h"
#include "p1_lamps_copy_cs.h"
#include "p1_lamps_expo_cs.h"
#include "p1_fog_copy_cs.h"
#include "p1_sky_copy_cs.h"
#include "p1_sun_apply_cs.h"
#include "p1_gi_tiles_cs.h"
#include "p1_gi_cdf_cs.h"
#include "p1_gi_pick_cs.h"
#include "p1_fx_cells_cs.h"
#include "p1_fx_mean_cs.h"
#include "p1_fx_cdf_cs.h"
#include "nrd_run.hpp"
#include "fsr.hpp"
#include "rreg.hpp"
#include "p1_gi_light_cs.h"
#include "p1_rr_plain_cs.h"
#include "p1_gi_light_ao_cs.h"
#include "p1_gi_initial_ao_cs.h"
#include "p1_ent_motion_fast_cs.h"
#include "p1_pt_initial_cs.h"
#include "p1_pt_light_cs.h"
#include "p1_pt_initial_ao_cs.h"
#include "p1_pt_light_ao_cs.h"
#include "p1_pt_temporal_cs.h"
#include "p1_pt_shift_cs.h"
#include "p1_pt_combine_cs.h"
#include "p1_pt_dup_cs.h"
#include "reuse.hpp"

// Per ring slot: descriptors [0, RR_DESC) for rr_prep, [RR_DESC, SLOT_DESC) for the GI passes; constants
// [0, 512) rr_prep, [512, 1024) GI.
static constexpr UINT RR_RING = 4, RR_DESC = 28, GI_DESC = 40, DOWN_DESC = 9, SUN_DESC = 2, FX_DESC = 7, WATCH_DESC = 4, SLOT_DESC = RR_DESC + GI_DESC + DOWN_DESC + SUN_DESC + FX_DESC + WATCH_DESC, SLOT_CB = 1024, GI_CB_OFF = 512;
static constexpr UINT GI_CELLS = 1u << 20, DETAIL_SLOTS = 1u << 22;   // the detail map lies behind the radiance cache (p1_detail.hlsli)
static const char *RR_PROJECT_ID = "a3c1e7f0-6b2d-4e59-9f3a-0fc6a7d10001";

struct rr_constants
{
	float inv_view[16], inv_proj[16], prev_view_proj[16];
	float cam_pos[4], size[4], jit[4];
	uint32_t flags[4];   // x bit 0 = last frame valid, bit 3 = lamp shadows valid, y = GI mode (0 off, 1 add, 2 GI only; +4 = added by light_apply), z = ocean mode, w = ocean traced this frame
	float gi[4];         // x = GI strength, y = ocean strength, z = sea level tolerance, w = 1 if level set by hand
	float crack[4];      // small cracks: x strength (0 = off), y reach (m); water: z distance over which haze takes its reflection (m), w caustics
	float ento[4], time[4];   // the entity scene's origin, w = 1; x seconds since the last frame
	float eye[4];        // the water's surface: x last frame's eye height, y sea level, z 1 = both known
};
static_assert(sizeof(rr_constants) <= GI_CB_OFF, "RR constant slot");

struct gi_constants
{
	float inv_view[16], inv_proj[16], view_proj[16], prev_view_proj[16];
	float cam_pos[4], size[4];
	uint32_t info[4];    // x frame, y parity, z bit 0 = last frame's reservoirs valid, bit 1 = last frame's image valid
	float params[4];     // x ray length, y spatial radius (px), z M cap, w cache cell size at 1 m
	float water[4];      // x time (s), y roughness, z ray length, w sea level set by hand
	uint32_t winfo[4];   // x water mode, y 1 = sea level set by hand, z wave slope (float bits), w 1 = its shapes were drawn this frame (effects.hpp)
	float grid[4];       // GI resolution: x, y grid size, z scale, w 1 / scale
	float aop[4];        // ambient occlusion: x radius, y radius per metre of distance, z rays, w flags: 1 = the player blocks light, 2 = visibility ray for reused GI samples,
	                     // 4 = GI samples bright surfaces in last frame's image, 8 = last frame had glowing effects, 16 = those light the scene
	float ento[4];       // the entity scene (entities.hpp): its origin, w = 1 once it has been built this frame (2 = with the player's body)
	float prev_inv[16];  // ReSTIR PT: last frame's picture back to the world
	float pt[4];         // x partners per pixel, y 1 = duplication map; z FC6's lamps: 1 = shadows, 2 = light for the GI, 4 = sun shadows on; w strength for the GI
};
static_assert(offsetof(gi_constants, ento) == 24 * 16, "GI_ENTO in p1_rr.hlsl");
static_assert(sizeof(gi_constants) <= SLOT_CB - GI_CB_OFF, "GI constant slot");

#include "watch.hpp"
// Cutscenes jump from one view to another between two frames: what is remembered of the last picture has nothing to do with the new one. A jump
// is a big turn or a big step out of a calm movement; looking around or driving fast speeds up over several frames.
struct cut_watch
{
	float turn = 1e9f, step = 1e9f;   // the last frame's, degrees and metres
	bool next(const camera_slot *was, const camera_slot &now)
	{
		if (!was) { turn = step = 1e9f; return false; }
		float d = 0, s = 0; for (int i = 0; i < 3; ++i) { d += was->inv_view[i * 4 + 2] * now.inv_view[i * 4 + 2]; s += (was->pos[i] - now.pos[i]) * (was->pos[i] - now.pos[i]); }
		const float t = std::acos(std::min(1.0f, std::max(-1.0f, d))) * 57.29578f; s = std::sqrt(s);
		const bool cut = (t > 20 && turn < t * 0.2f) || (s > 0.8f && step < s * 0.2f);
		turn = t; step = s; return cut;
	}
};

struct rr_state
{
	std::mutex m;                               // guards everything here, NGX calls included
	bool dead = false, failed[3] = {};          // no device objects at all / per upscaler: it could not start
	bool ngx = false, ready = false, has_rr = false, has_sr = false;
	int backend = 0;                            // what the current textures and feature were made for: 0 Ray Reconstruction, 1 DLSS, 2 FSR
	int fsr3 = 0;                               // FSR: made with "FSR 3 only"
	fsr_runner fsr; std::vector<std::pair<uint64_t, ffxContext>> old_fsr;
	// RELAX / REBLUR (p1_nrd.hlsl) and the pass that adds their results (p1_light.hlsl)
	nrd_runner nrd_gi, nrd_ao; light_pass light; bool nrd_failed[4] = {};
	rreg_runner rreg; bool rreg_failed = false; int rreg_offered = -1;   // AMD Ray Regeneration: -1 = not asked yet
	nr_runner nr; std::vector<std::pair<uint64_t, std::pair<NVSDK_NGX_Handle *, NVSDK_NGX_Parameter *>>> old_nr; nr_settings nr_want, nr_seen; int nr_calm = 0; bool nr_failed = false; uint64_t nr_frame = 0; uint32_t n_nr = 0, n_swap = 0;   // neural rendering; FC6's new screen textures
	ID3D12PipelineState *pso_meter = nullptr;
	ID3D12PipelineState *pso_plain = nullptr;                            // rr_prep without what only Ray Reconstruction reads
	ID3D12PipelineState *pso_first[4] = {};                              // the GI's ray pass: +1 = half the light candidates, +2 = writes the occlusion too
	ID3D12Resource *giw = nullptr, *ao = nullptr;   // weights from rr_prep; the traced occlusion (always in the UAV state)
	ID3D12PipelineState *pso_ao = nullptr, *pso_detail = nullptr; uint64_t ao_frame = 0;
	uint32_t n_ao = 0, n_nrd = 0, n_nrd_bad = 0; uint32_t n_views = 0; bool ao_logged = false, nrd_logged = false;
	ID3D12Device *dev = nullptr;
	NVSDK_NGX_Parameter *params = nullptr;
	NVSDK_NGX_Handle *handle = nullptr;
	ID3D12RootSignature *rs = nullptr;
	ID3D12PipelineState *pso = nullptr;
	ID3D12DescriptorHeap *heap = nullptr; UINT inc = 0;
	ID3D12Resource *cb = nullptr; uint8_t *cb_ptr = nullptr;
	ID3D12CommandAllocator *alloc = nullptr; ID3D12GraphicsCommandList *list = nullptr;
	ID3D12Fence *fence = nullptr; UINT64 fval = 0; HANDLE evt = nullptr;
	UINT w = 0, h = 0;                          // render size (RR's input)
	UINT ow = 0, oh = 0;                        // RR's output size: the screen when FC6 renders below it (upscaling), else w x h
	const char *quality = "DLAA";
	ID3D12RootSignature *down_rs = nullptr; ID3D12PipelineState *pso_down = nullptr, *pso_resize = nullptr, *pso_guard = nullptr; ID3D12Resource *full = nullptr; UINT sw = 0, sh = 0;   // full: rr.out at the screen's size, when that is larger
	   // output -> render size (p1_down.hlsl)
	ID3D12Resource *depth = nullptr, *mv = nullptr, *albedo = nullptr, *normal = nullptr, *spec = nullptr, *out = nullptr;
	ID3D12Resource *gb[2] = {};                 // copies of G-buffer RT0 / RT1, taken at the end of the G-buffer pass
	ID3D12Resource *color_in = nullptr;         // RR's colour input: FC6's composite + GI
	ID3D12Resource *prev_lit = nullptr;         // copy of RR's output, read by next frame's GI hit shading
	// ReSTIR GI (always in the UAV state, except the cache buffer, which is promoted implicitly)
	ID3D12Resource *res_a[2] = {}, *res_b[2] = {}, *geo[2] = {}, *tmp_a = nullptr, *tmp_b = nullptr, *gi = nullptr, *cache = nullptr;
	ID3D12RootSignature *gi_rs = nullptr;
	ID3D12PipelineState *pso_gi[4] = {};   // initial, temporal, spatial (on the GI grid), upsample
	// the "ReSTIR PT Enhanced" option (p1_pt.hlsl): textures made when it is chosen. pt: 2 x path data, 3 x shifted paths, duplication map
	ID3D12PipelineState *pso_pt[8] = {}; ID3D12Resource *pt[6] = {}, *reuse = nullptr, *reuse_up = nullptr; float reuse_sigma = 0, reuse_want = 0; uint32_t reuse_wait = 0; bool gi_pt = false;
	ID3D12PipelineState *pso_ent = nullptr; ID3D12Resource *entmv = nullptr, *estat = nullptr, *eread = nullptr;   // entities.hpp: where they are and how they moved
	const uint32_t *eread_ptr = nullptr; uint64_t eread_frame[RR_RING] = {}, ent_frame = 0, e_sum[5] = {}, e_frames = 0; uint32_t e_last[5] = {}; bool e_fast = false;
	// sun shadows of entities and the player (p1_sun.hlsl, sun_trace); bright surfaces for the GI (gi_tiles, gi_cdf)
	ID3D12RootSignature *sun_rs = nullptr; ID3D12PipelineState *pso_sun[3] = {}, *pso_tiles[3] = {}; ID3D12Resource *pdepth = nullptr, *specmv = nullptr, *uncov = nullptr;   // RR: last frame's depth, reflection motion, uncovered pixels
	ID3D12Resource *sun = nullptr, *tiles = nullptr;
	// FC6's lamps (p1_lamps.hlsl): its list, copied where FC6 uses it; the light the player and entities take from them
	// FC6's fog and sky (p1_fog.hlsl): a buffer our passes write with FC6's heap bound, two textures of fog (even and odd frames), the sky with its clouds
	ID3D12RootSignature *fog_rs = nullptr; ID3D12PipelineState *pso_fog[2] = {}; ID3D12Resource *fogbuf = nullptr, *fog[2] = {}, *skymap = nullptr;
	uint64_t fog_frame[2] = {}, sky_frame = 0; uint32_t n_fog = 0, n_fog_said = 0, n_sky = 0; bool fog_logged = false;
	ID3D12RootSignature *lamp_rs = nullptr; ID3D12PipelineState *pso_lamps[2] = {}; ID3D12Resource *lamps = nullptr, *lampd = nullptr;
	uint64_t lamp_frame = 0, expo_frame = 0, lampd_frame = 0, lamp_dark = 0; uint32_t n_lamps = 0, lamp_dark_last = 0, lamp_head[6] = {}; bool lamps_logged = false;
	uint32_t n_sun = 0, n_sun_applied = 0, n_sun_unbound = 0, sun_dark_last = 0; uint64_t sun_dark = 0, sun_valid = 0; float sun_dir[4] = {}; bool sun_logged = false;
	uint64_t e_fp[2] = {}; uint32_t e_fp_last[2] = {}; LARGE_INTEGER gi_t = {};
	// fire and explosions (effects.hpp, p1_fx.hlsl): sprite depths, FC6's picture without them, the list of glowing spots
	ID3D12RootSignature *fx_rs = nullptr; ID3D12PipelineState *pso_fx[3] = {}; ID3D12Resource *fxd[2] = {}, *fxbefore = nullptr, *fx = nullptr, *fxread = nullptr;
	const uint32_t *fxread_ptr = nullptr; uint64_t fxread_frame[RR_RING] = {}, fx_frame = 0; uint32_t n_fx = 0, n_fx_lost = 0, fx_spots = 0; float fx_power = 0, fx_mean = 0; bool fx_logged = false;
	uint64_t gi_frame = 0, gi_prev_frame = 0, lit_frame = 0; uint32_t gi_parity = 0; float gi_scale = 0;
	// ocean (water + opaque always in the UAV state; wstats promoted implicitly; wread = readback ring)
	ID3D12Resource *water = nullptr, *opaque = nullptr, *wstats = nullptr, *wread = nullptr; const uint8_t *wread_ptr = nullptr;
	ID3D12PipelineState *pso_water[2] = {};
	ID3D12Resource *wdepth = nullptr, *caus = nullptr, *rmo = nullptr;   // the water FC6 drew, as depth; caustics; motion of reflected things
	struct { D3D12_GPU_VIRTUAL_ADDRESS tlas, ent, pos, prev, reuse; } wbind = {};   // what the GI passes had bound: water_trace runs later in the frame
	uint32_t n_wshape = 0;
	uint64_t gi_res_frame = 0, water_frame = 0, wread_frame[RR_RING] = {};
	uint32_t n_water = 0; bool water_logged = false;
	camera_slot gi_prev_cam = {};
	uint32_t n_gi = 0, n_gi_bound = 0, n_gi_skip = 0, n_gi_stale = 0; bool gi_logged = false;
	uint64_t gb_src[2] = {};
	uint64_t slot = 0;
	camera_slot prev_cam = {}; uint64_t prev_frame = 0, evals = 0;
	LARGE_INTEGER last_t = {};
	float w2v[16] = {}, v2c[16] = {};
	bool asleep = false, waited = false, pt_short = false; uint64_t made_frame = 0;
	std::vector<std::pair<uint64_t, IUnknown *>> graveyard;
	std::vector<std::pair<uint64_t, NVSDK_NGX_Handle *>> old_handles;
	// 5 s counters
	uint32_t n_ok = 0, n_not_ready = 0, n_no_color = 0, n_size = 0, n_no_depth = 0, n_no_cam = 0, n_ngx = 0, n_gb = 0;
	uint64_t leaf_px = 0; uint32_t n_over = 0; uint32_t leaf_last = 0; float low_sun = 0, dark = 0, mood_e = 0; bool mood = false;   // light_mood
	cut_watch cut_rr, cut_gi; uint32_t n_cut = 0, n_dive = 0; bool under = false;   // the upscaler's, the entity scene's
	uint32_t n_reset = 0; int last_err = 0;
	uint32_t n_up = 0, n_up_missed = 0; bool up_logged = false;   // FC6's upscale pass replaced by RR's output / not found
	uint32_t n_pmask = 0;                                         // evaluations with FC6's particle mask
	// hybrid reflections (rhit always in the UAV state; rcal promoted implicitly)
	ID3D12Resource *rhit = nullptr, *rcal = nullptr, *rmask = nullptr; ID3D12PipelineState *pso_refl = nullptr; uint32_t n_refl = 0; bool refl_logged = false;
};
static rr_state rr;
static std::atomic<bool> g_rr_ready{ false };
static std::atomic<int> g_rr_jit{ 0 };     // Shift+F3: bit 0 flips the jitter's x sign, bit 1 its y sign
static std::atomic<int> g_rr_mats{ 0 };    // Ctrl+F3: matrices passed to RR: 0 row-vector (transposed), 1 as FC6 stores them, 2 none
static std::atomic<int> g_out_size{ 100 };   // how much of the screen's width DLSS / FSR make, in %: 0 = automatic
// Measured (tests/test_frame.cpp, RTX 5080, to 5120x2160): Ray Reconstruction's cost follows the render size (7.8, 5.2, 3.7 ms from
// 67, 50, 37%), a smaller output saves 0.3 to 0.8 ms; plain DLSS follows the output (3.0 to 2.0 ms from 50%). The whole screen is the default;
// a smaller output with p1_resize.hlsl behind it is for who wants the last bit of speed at low Resolution Scales.
static float rr_out_share(UINT w, UINT bw)
{
	const int set = g_out_size.load(); const float r = static_cast<float>(w) / bw;
	const float f = set ? set / 100.0f : std::max(0.5f, 1.6f * r);
	return f > 0.95f || f <= r * 1.05f ? 1.0f : f;
}
static std::atomic<int> g_rr_upscale{ 1 };   // settings: RR upscales to the screen when FC6's Resolution Scale is below 100%
// Denoiser for the GI when the upscaler isn't Ray Reconstruction: 0 none, 1 RELAX, 2 REBLUR, 3 AMD Ray Regeneration. FSR: 1 = skip FSR 4
static std::atomic<int> g_denoiser{ 1 }, g_fsr3{ 0 };
// Path-traced ambient occlusion: off / on, rays per pixel, strength, radius in metres
static std::atomic<int> g_refl_fine{ 0 }, g_leaves{ 1 }, g_sky_sun{ 1 }; static std::atomic<float> g_night{ 0.25f }, g_sunset{ 0.5f };   // reflections find near things in the detail map; the sky's light in the GI at night
static std::atomic<int> g_nr{ 0 }, g_nr_place{ 0 };   // neural rendering: on; 0 where it fits the upscaler, 1 before it, 2 after it
static std::atomic<int> g_ao_mode{ 0 }, g_ao_rays{ 1 };
static std::atomic<int> g_ao_fine{ 0 };                 // small cracks (rr_prep): its own switch, also without the traced AO
static std::atomic<float> g_ao_fine_strength{ 0.6f };
static std::atomic<float> g_ao_strength{ 0.8f }, g_ao_radius{ 2.0f };
static std::atomic<int> g_fog_rays{ 1 };   // light on our rays goes through FC6's fog, and through its clouds where the sky isn't in the picture
static std::atomic<int> g_lamp_shadow{ 0 }; static std::atomic<float> g_lamp_gi{ 0.0f };   // FC6's lamps: the player and entities block their light; strength of what the GI adds of it
static std::atomic<int> g_player_body{ 0 }, g_gi_vis{ 1 }, g_sun_shadow{ 0 }, g_gi_bright{ 1 };   // GI / AO: the player blocks light; reused samples get a visibility ray
static constexpr float AO_RADIUS_GROW = 0.0f;   // the same length in metres at any distance
// Which GPU this is (PCI vendor), and how hard the GI works on it: 0 automatic, 1 full, 2 light
static constexpr uint32_t NVIDIA = 0x10DE, AMD = 0x1002, INTEL = 0x8086;
static std::atomic<uint32_t> g_vendor{ 0 }, g_device_id{ 0 };
static bool g_first_start = false;   // no denoiser chosen yet
static std::atomic<int> g_gi_quality{ 0 }, g_gi_method{ 0 };   // method: 0 ReSTIR GI, 1 ReSTIR PT Enhanced
static const char *vendor_name() { const uint32_t v = g_vendor.load(); return v == NVIDIA ? "NVIDIA" : v == AMD ? "AMD" : v == INTEL ? "Intel" : "unknown"; }
static const char *denoiser_name(int i) { static const char *const n[] = { "nothing", "RELAX", "REBLUR", "Ray Regeneration" }; return n[i & 3]; }
static const char *upscaler_name(int i) { static const char *const n[] = { "Ray Reconstruction", "DLSS", "FSR" }; return n[i == 1 || i == 2 ? i : 0]; }
static std::atomic<int> g_gi_mode{ 0 };    // F10: 0 off, 1 GI added to FC6's lighting, 2 GI only (debug)
// GI settings (settings panel; saved in ReShade.ini)
static std::atomic<float> g_gi_scale{ 0.5f };   // GI resolution, fraction of the render size per axis
static std::atomic<float> g_gi_strength{ 1.0f }, g_gi_ray{ 300.0f }, g_gi_radius{ 24.0f }, g_gi_mcap{ 20.0f }, g_gi_cell{ 0.0625f };
// Ocean reflections (settings panel, Shift+F10): 0 off, 1 on, 2 reflection only (debug)
static std::atomic<int> g_water_mode{ 0 }, g_sea_manual{ 0 };
static std::atomic<float> g_water_strength{ 1.0f }, g_water_rough{ 0.015f }, g_water_ray{ 1500.0f }, g_sea_level{ 0.0f };
static std::atomic<float> g_water_waves{ 0.05f }, g_water_murk{ 1.0f }, g_water_haze{ 5000.0f }, g_water_caus{ 0.7f };
// Last readback of the ocean stats (sea level, valid, frames unseen, peak, water pixels, candidates)
struct water_stats { float level; uint32_t valid, since, peak, pixels, cand, over, probe, probe_bucket; uint64_t frame; };
static water_stats g_wstat = {};   // guarded by rr.m

// GeForce cards trace quickly: full. Radeon (before the RX 9000) and Intel: half the light candidates per pixel, about
// a quarter less time in the GI's ray pass (measured on a Radeon), slightly more noise for the denoiser.
static bool gi_light()
{
	const int q = g_gi_quality.load();
	return q == 2 || (q == 0 && g_vendor.load() != 0 && g_vendor.load() != NVIDIA && rr.rreg_offered != 1);
}
static bool rr_active() { return g_taa_mode.load(std::memory_order_relaxed) == 4 && g_rr_ready.load(std::memory_order_relaxed); }

static void rr_barrier(ID3D12GraphicsCommandList *l, ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to, D3D12_RESOURCE_BARRIER *list, UINT &n)
{
	if (from == to || r == nullptr) return;
	D3D12_RESOURCE_BARRIER &b = list[n++];
	b = {};
	b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	b.Transition.pResource = r; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	b.Transition.StateBefore = from; b.Transition.StateAfter = to;
	(void)l;
}

static bool invert4(const float *m, float *out)
{
	double inv[16], a[16];
	for (int i = 0; i < 16; ++i) a[i] = m[i];
	inv[0] = a[5]*a[10]*a[15] - a[5]*a[11]*a[14] - a[9]*a[6]*a[15] + a[9]*a[7]*a[14] + a[13]*a[6]*a[11] - a[13]*a[7]*a[10];
	inv[4] = -a[4]*a[10]*a[15] + a[4]*a[11]*a[14] + a[8]*a[6]*a[15] - a[8]*a[7]*a[14] - a[12]*a[6]*a[11] + a[12]*a[7]*a[10];
	inv[8] = a[4]*a[9]*a[15] - a[4]*a[11]*a[13] - a[8]*a[5]*a[15] + a[8]*a[7]*a[13] + a[12]*a[5]*a[11] - a[12]*a[7]*a[9];
	inv[12] = -a[4]*a[9]*a[14] + a[4]*a[10]*a[13] + a[8]*a[5]*a[14] - a[8]*a[6]*a[13] - a[12]*a[5]*a[10] + a[12]*a[6]*a[9];
	inv[1] = -a[1]*a[10]*a[15] + a[1]*a[11]*a[14] + a[9]*a[2]*a[15] - a[9]*a[3]*a[14] - a[13]*a[2]*a[11] + a[13]*a[3]*a[10];
	inv[5] = a[0]*a[10]*a[15] - a[0]*a[11]*a[14] - a[8]*a[2]*a[15] + a[8]*a[3]*a[14] + a[12]*a[2]*a[11] - a[12]*a[3]*a[10];
	inv[9] = -a[0]*a[9]*a[15] + a[0]*a[11]*a[13] + a[8]*a[1]*a[15] - a[8]*a[3]*a[13] - a[12]*a[1]*a[11] + a[12]*a[3]*a[9];
	inv[13] = a[0]*a[9]*a[14] - a[0]*a[10]*a[13] - a[8]*a[1]*a[14] + a[8]*a[2]*a[13] + a[12]*a[1]*a[10] - a[12]*a[2]*a[9];
	inv[2] = a[1]*a[6]*a[15] - a[1]*a[7]*a[14] - a[5]*a[2]*a[15] + a[5]*a[3]*a[14] + a[13]*a[2]*a[7] - a[13]*a[3]*a[6];
	inv[6] = -a[0]*a[6]*a[15] + a[0]*a[7]*a[14] + a[4]*a[2]*a[15] - a[4]*a[3]*a[14] - a[12]*a[2]*a[7] + a[12]*a[3]*a[6];
	inv[10] = a[0]*a[5]*a[15] - a[0]*a[7]*a[13] - a[4]*a[1]*a[15] + a[4]*a[3]*a[13] + a[12]*a[1]*a[7] - a[12]*a[3]*a[5];
	inv[14] = -a[0]*a[5]*a[14] + a[0]*a[6]*a[13] + a[4]*a[1]*a[14] - a[4]*a[2]*a[13] - a[12]*a[1]*a[6] + a[12]*a[2]*a[5];
	inv[3] = -a[1]*a[6]*a[11] + a[1]*a[7]*a[10] + a[5]*a[2]*a[11] - a[5]*a[3]*a[10] - a[9]*a[2]*a[7] + a[9]*a[3]*a[6];
	inv[7] = a[0]*a[6]*a[11] - a[0]*a[7]*a[10] - a[4]*a[2]*a[11] + a[4]*a[3]*a[10] + a[8]*a[2]*a[7] - a[8]*a[3]*a[6];
	inv[11] = -a[0]*a[5]*a[11] + a[0]*a[7]*a[9] + a[4]*a[1]*a[11] - a[4]*a[3]*a[9] - a[8]*a[1]*a[7] + a[8]*a[3]*a[5];
	inv[15] = a[0]*a[5]*a[10] - a[0]*a[6]*a[9] - a[4]*a[1]*a[10] + a[4]*a[2]*a[9] + a[8]*a[1]*a[6] - a[8]*a[2]*a[5];
	const double det = a[0] * inv[0] + a[1] * inv[4] + a[2] * inv[8] + a[3] * inv[12];
	if (std::fabs(det) < 1e-30) return false;
	for (int i = 0; i < 16; ++i) out[i] = static_cast<float>(inv[i] / det);
	return true;
}

static ID3D12Resource *rr_texture(UINT w, UINT h, DXGI_FORMAT f, bool uav, D3D12_RESOURCE_STATES state = D3D12_RESOURCE_STATE_COMMON)
{
	D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
	D3D12_RESOURCE_DESC d = {};
	d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1;
	d.Format = f; d.SampleDesc.Count = 1; d.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
	ID3D12Resource *r = nullptr;
	return SUCCEEDED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, state, nullptr, IID_PPV_ARGS(&r))) ? r : nullptr;
}

static constexpr UINT FOG_W = 128, FOG_H = 72, FOG_D = 48, FOG_SKY_AT = FOG_W * FOG_H * FOG_D * 8;   // p1_fogview.hlsli
static void fog_srv(ID3D12Resource *t, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
	D3D12_SHADER_RESOURCE_VIEW_DESC d = {}; d.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE3D; d.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING;
	d.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; d.Texture3D.MipLevels = 1;
	rr.dev->CreateShaderResourceView(t, &d, h);
}

// Every texture and buffer the feature uses at one size.
#define RR_ALL_RESOURCES { &rr.full, &rr.depth, &rr.pdepth, &rr.specmv, &rr.uncov, &rr.mv, &rr.albedo, &rr.normal, &rr.spec, &rr.out, &rr.gb[0], &rr.gb[1], &rr.color_in, &rr.prev_lit, \
	&rr.res_a[0], &rr.res_a[1], &rr.res_b[0], &rr.res_b[1], &rr.geo[0], &rr.geo[1], &rr.tmp_a, &rr.tmp_b, &rr.gi, &rr.cache, &rr.water, &rr.opaque, &rr.wdepth, &rr.caus, &rr.rmo, &rr.rhit, &rr.rcal, &rr.rmask, &rr.giw, &rr.ao, &rr.entmv, &rr.sun, &rr.lampd, &rr.tiles, &rr.fxd[0], &rr.fxd[1], &rr.fxbefore, &rr.fx }

static void nr_retire(uint64_t frame)
{
	rr.nr.retire([&](IUnknown *p) { rr.graveyard.push_back({ frame, p }); }, [&](NVSDK_NGX_Handle *h, NVSDK_NGX_Parameter *p) { rr.old_nr.push_back({ frame, { h, p } }); });
}
// The set of one render size, kept when FC6 changes size (phone camera, menus, cutscenes): going back is a swap, not 80 to 100 ms of making
// everything again on the game's thread (tests/test_frame.cpp), which was a stutter each time, and a freeze where a menu flips sizes back and forth.
struct rr_set
{
	static constexpr int N = 42;
	ID3D12Resource *res[N] = {}, *pt[6] = {}; NVSDK_NGX_Handle *handle = nullptr; ffxContext fsr_ctx = nullptr; nrd_runner nrd_gi, nrd_ao;
	UINT w = 0, h = 0, ow = 0, oh = 0, sw = 0, sh = 0; int backend = -1, fsr3 = 0; const char *quality = "DLAA"; bool used = false; uint64_t since = 0;
};
static rr_set g_parked;
static void rr_swap_set(rr_set &s)
{
	static_assert(sizeof(std::initializer_list<ID3D12Resource **>) > 0, "");
	int i = 0; for (ID3D12Resource **t : RR_ALL_RESOURCES) std::swap(*t, s.res[i++]);
	for (int k = 0; k < 6; ++k) std::swap(rr.pt[k], s.pt[k]);
	std::swap(rr.handle, s.handle); std::swap(rr.fsr.ctx, s.fsr_ctx); std::swap(rr.nrd_gi, s.nrd_gi); std::swap(rr.nrd_ao, s.nrd_ao);
	std::swap(rr.w, s.w); std::swap(rr.h, s.h); std::swap(rr.ow, s.ow); std::swap(rr.oh, s.oh); std::swap(rr.sw, s.sw); std::swap(rr.sh, s.sh);
	std::swap(rr.backend, s.backend); std::swap(rr.fsr3, s.fsr3); std::swap(rr.quality, s.quality);
}
static void rr_drop_parked(uint64_t frame)   // into the graveyard like any retired set
{
	if (!g_parked.used) return;
	for (auto *t : g_parked.res) if (t) rr.graveyard.push_back({ frame, t });
	for (auto *t : g_parked.pt) if (t) rr.graveyard.push_back({ frame, t });
	const auto keep = [&](IUnknown *q) { rr.graveyard.push_back({ frame, q }); };
	g_parked.nrd_gi.retire(keep); g_parked.nrd_ao.retire(keep);
	if (g_parked.fsr_ctx) rr.old_fsr.push_back({ frame, g_parked.fsr_ctx });
	if (g_parked.handle) rr.old_handles.push_back({ frame, g_parked.handle });
	g_parked = rr_set();
}
static void rr_retire(uint64_t frame)
{
	g_rr_ready = false; rr.ready = false;
	g_rhit_res = nullptr; g_rcal_res = nullptr; g_rmask_res = nullptr;
	fx_targets(nullptr, nullptr, nullptr, nullptr, 0, 0); ws_target(nullptr, nullptr, 0, 0);
	for (ID3D12Resource **t : RR_ALL_RESOURCES)
		if (*t) { rr.graveyard.push_back({ frame, *t }); *t = nullptr; }
	for (auto &t : rr.pt) if (t) { rr.graveyard.push_back({ frame, t }); t = nullptr; }
	rr.gi_prev_frame = rr.lit_frame = rr.gi_res_frame = rr.water_frame = rr.ao_frame = rr.ent_frame = rr.fx_frame = 0;
	const auto keep = [&](IUnknown *p) { rr.graveyard.push_back({ frame, p }); };
	rr.nrd_gi.retire(keep); rr.nrd_ao.retire(keep);
	rr.rreg.retire(keep, [&](ffxContext c) { rr.old_fsr.push_back({ frame, c }); });
	if (rr.fsr.ctx) { rr.old_fsr.push_back({ frame, rr.fsr.ctx }); rr.fsr.ctx = nullptr; }
	if (rr.handle) { rr.old_handles.push_back({ frame, rr.handle }); rr.handle = nullptr; }
	nr_retire(frame);
	rr.w = rr.h = rr.ow = rr.oh = 0; rr.gb_src[0] = rr.gb_src[1] = 0;
}

// Device objects + NGX. Once.
static bool rr_init(ID3D12Device *dev)
{
	if (FAILED(dev->QueryInterface(IID_PPV_ARGS(&rr.dev)))) return false;
	D3D12_STATIC_SAMPLER_DESC lin = {}; lin.Filter = D3D12_FILTER_MIN_MAG_MIP_LINEAR; lin.AddressU = lin.AddressV = lin.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; lin.MaxLOD = D3D12_FLOAT32_MAX; lin.MaxAnisotropy = 1; lin.ComparisonFunc = D3D12_COMPARISON_FUNC_NEVER;
	D3D12_DESCRIPTOR_RANGE ranges[4] = {};
	ranges[3].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[3].NumDescriptors = 3; ranges[3].BaseShaderRegister = 8; ranges[3].OffsetInDescriptorsFromTableStart = 25;   // smoke and fire over the picture
	ranges[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[2].NumDescriptors = 1; ranges[2].BaseShaderRegister = 5; ranges[2].OffsetInDescriptorsFromTableStart = 24;
	ranges[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; ranges[0].NumDescriptors = 5; ranges[0].BaseShaderRegister = 0; ranges[0].OffsetInDescriptorsFromTableStart = 0;
	ranges[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; ranges[1].NumDescriptors = 19; ranges[1].BaseShaderRegister = 0; ranges[1].OffsetInDescriptorsFromTableStart = 5;
	D3D12_ROOT_PARAMETER p[6] = {}; p[5].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p[5].Descriptor.ShaderRegister = 1;   // the GI's constants
 p[4].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; p[4].Descriptor.ShaderRegister = 19;   // the detail map
	p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; p[0].Descriptor.ShaderRegister = 0;
	p[2].ParameterType = p[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; p[2].Descriptor.ShaderRegister = 6; p[3].Descriptor.ShaderRegister = 7;   // the ray tracing scenes
	p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable.NumDescriptorRanges = 4; p[1].DescriptorTable.pDescriptorRanges = ranges;
	D3D12_ROOT_SIGNATURE_DESC rsd = {}; rsd.NumParameters = 6; rsd.pParameters = p; rsd.NumStaticSamplers = 1; rsd.pStaticSamplers = &lin;
	ID3DBlob *blob = nullptr, *err = nullptr;
	if (FAILED(D3D12SerializeRootSignature(&rsd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { release(err); logf("[rr] Root signature failed."); return false; }
	HRESULT hr = rr.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rr.rs));
	release(blob);
	if (FAILED(hr)) { logf("[rr] CreateRootSignature failed."); return false; }
	D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = rr.rs; pd.CS = { g_cs_rr_prep, sizeof(g_cs_rr_prep) };
	if (FAILED(rr.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&rr.pso)))) { logf("[rr] Guide pipeline failed."); return false; }
	pd.CS = { g_cs_rr_plain, sizeof(g_cs_rr_plain) };
	if (FAILED(rr.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&rr.pso_plain)))) { logf("[rr] Guide pipeline failed."); return false; }
	pd.CS = { g_cs_rr_meter, sizeof(g_cs_rr_meter) };
	if (FAILED(rr.dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&rr.pso_meter)))) { logf("[rr] Meter pipeline failed."); return false; }
	{
		// GI: b0, t0 TLAS (root SRV), u0 radiance cache (root UAV), table t1..t5 + u1..u12
		D3D12_DESCRIPTOR_RANGE gr[6] = {};
		gr[5].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; gr[5].NumDescriptors = 2; gr[5].BaseShaderRegister = 12; gr[5].OffsetInDescriptorsFromTableStart = 38;
		gr[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; gr[0].NumDescriptors = 5; gr[0].BaseShaderRegister = 1; gr[0].OffsetInDescriptorsFromTableStart = 0;
		gr[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; gr[1].NumDescriptors = 27; gr[1].BaseShaderRegister = 1; gr[1].OffsetInDescriptorsFromTableStart = 5;
		gr[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; gr[2].NumDescriptors = 1; gr[2].BaseShaderRegister = 10; gr[2].OffsetInDescriptorsFromTableStart = 32;
		gr[3].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; gr[3].NumDescriptors = 4; gr[3].BaseShaderRegister = 28; gr[3].OffsetInDescriptorsFromTableStart = 33;
		gr[4].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; gr[4].NumDescriptors = 1; gr[4].BaseShaderRegister = 11; gr[4].OffsetInDescriptorsFromTableStart = 37;
		D3D12_ROOT_PARAMETER gp[8] = {};
		gp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV; gp[0].Descriptor.ShaderRegister = 0;
		gp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; gp[1].Descriptor.ShaderRegister = 0;
		gp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; gp[2].Descriptor.ShaderRegister = 0;
		gp[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; gp[3].DescriptorTable.NumDescriptorRanges = 6; gp[3].DescriptorTable.pDescriptorRanges = gr;
		for (UINT i = 0; i < 4; ++i) { gp[4 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; gp[4 + i].Descriptor.ShaderRegister = 6 + i; }   // entity TLAS, triangles now and last frame, reuse textures
		D3D12_ROOT_SIGNATURE_DESC gd = {}; gd.NumParameters = 8; gd.pParameters = gp; gd.NumStaticSamplers = 1; gd.pStaticSamplers = &lin;
		if (FAILED(D3D12SerializeRootSignature(&gd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { release(err); logf("[gi] Root signature failed."); return false; }
		hr = rr.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rr.gi_rs));
		release(blob);
		if (FAILED(hr)) { logf("[gi] CreateRootSignature failed."); return false; }
		const D3D12_SHADER_BYTECODE cs[4] = { { g_cs_gi_initial, sizeof(g_cs_gi_initial) }, { g_cs_gi_temporal, sizeof(g_cs_gi_temporal) },
			{ g_cs_gi_spatial, sizeof(g_cs_gi_spatial) }, { g_cs_gi_upsample, sizeof(g_cs_gi_upsample) } };
		D3D12_COMPUTE_PIPELINE_STATE_DESC gpd = {}; gpd.pRootSignature = rr.gi_rs;
		for (int i = 1; i < 4; ++i)
		{
			gpd.CS = cs[i];
			if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_gi[i])))) { logf("[gi] Pipeline %d failed.", i); return false; }
		}
		const D3D12_SHADER_BYTECODE fcs[4] = { { g_cs_gi_initial, sizeof(g_cs_gi_initial) }, { g_cs_gi_light, sizeof(g_cs_gi_light) },
			{ g_cs_gi_initial_ao, sizeof(g_cs_gi_initial_ao) }, { g_cs_gi_light_ao, sizeof(g_cs_gi_light_ao) } };
		for (int i = 0; i < 4; ++i)
		{
			gpd.CS = fcs[i];
			if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_first[i])))) { logf("[gi] Ray pipeline %d failed.", i); return false; }
		}
		const D3D12_SHADER_BYTECODE pcs[8] = { { g_cs_pt_initial, sizeof(g_cs_pt_initial) }, { g_cs_pt_light, sizeof(g_cs_pt_light) }, { g_cs_pt_initial_ao, sizeof(g_cs_pt_initial_ao) }, { g_cs_pt_light_ao, sizeof(g_cs_pt_light_ao) },
			{ g_cs_pt_temporal, sizeof(g_cs_pt_temporal) }, { g_cs_pt_shift, sizeof(g_cs_pt_shift) }, { g_cs_pt_combine, sizeof(g_cs_pt_combine) }, { g_cs_pt_dup, sizeof(g_cs_pt_dup) } };
		for (int i = 0; i < 8; ++i)
		{
			gpd.CS = pcs[i];
			if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_pt[i])))) { logf("[gi] ReSTIR PT pipeline %d failed.", i); return false; }
		}
		const D3D12_SHADER_BYTECODE wcs[2] = { { g_cs_water_level, sizeof(g_cs_water_level) }, { g_cs_water_trace, sizeof(g_cs_water_trace) } };
		for (int i = 0; i < 2; ++i)
		{
			gpd.CS = wcs[i];
			if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_water[i])))) { logf("[water] Pipeline %d failed.", i); return false; }
		}
		gpd.CS = { g_cs_refl_trace, sizeof(g_cs_refl_trace) };
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_refl)))) { logf("[refl] Hybrid reflection pipeline failed."); return false; }
		gpd.CS = { g_cs_ao_trace, sizeof(g_cs_ao_trace) };
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_ao)))) { logf("[ao] Pipeline failed."); return false; }
		gpd.CS = { g_cs_detail_write, sizeof(g_cs_detail_write) };
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_detail)))) { logf("[detail] Pipeline failed."); return false; }
#ifdef FC6_RELEASE
		gpd.CS = { g_cs_ent_motion_fast, sizeof(g_cs_ent_motion_fast) }; rr.e_fast = true;   // the statistics from every 16th pixel
#else
		gpd.CS = { g_cs_ent_motion, sizeof(g_cs_ent_motion) };
#endif
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_ent)))) { logf("[entities] Motion pipeline failed."); return false; }
		gpd.CS = { g_cs_sun_trace, sizeof(g_cs_sun_trace) };
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_sun[1])))) { logf("[sun] Pipeline failed."); return false; }
		gpd.CS = { g_cs_gi_tiles, sizeof(g_cs_gi_tiles) };
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_tiles[0])))) { logf("[gi] Tile pipeline failed."); return false; }
		gpd.CS = { g_cs_gi_cdf, sizeof(g_cs_gi_cdf) };
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_tiles[1])))) { logf("[gi] Tile pipeline failed."); return false; }
		gpd.CS = { g_cs_gi_pick, sizeof(g_cs_gi_pick) };
		if (FAILED(rr.dev->CreateComputePipelineState(&gpd, IID_PPV_ARGS(&rr.pso_tiles[2])))) { logf("[gi] Tile pipeline failed."); return false; }
		if (!rr.light.create(rr.dev)) { logf("[rr] Light pass failed."); return false; }
	}
	{
		// the sun: 4 root constants, FC6's constant buffer table (b0..b14, space 1), statistics (root UAV u0, space 1), table u0 FC6's mask + u1 ours
		D3D12_DESCRIPTOR_RANGE sr[2] = {};
		sr[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV; sr[0].NumDescriptors = 15; sr[0].RegisterSpace = 1;
		sr[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; sr[1].NumDescriptors = 2;
		D3D12_ROOT_PARAMETER sp[4] = {};
		sp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; sp[0].Constants.Num32BitValues = 4;
		sp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; sp[1].DescriptorTable.NumDescriptorRanges = 1; sp[1].DescriptorTable.pDescriptorRanges = &sr[0];
		sp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; sp[2].Descriptor.RegisterSpace = 1;
		sp[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; sp[3].DescriptorTable.NumDescriptorRanges = 1; sp[3].DescriptorTable.pDescriptorRanges = &sr[1];
		D3D12_ROOT_SIGNATURE_DESC sd = {}; sd.NumParameters = 4; sd.pParameters = sp;
		if (FAILED(D3D12SerializeRootSignature(&sd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { release(err); logf("[sun] Root signature failed."); return false; }
		hr = rr.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rr.sun_rs));
		release(blob);
		if (FAILED(hr)) { logf("[sun] Root signature failed."); return false; }
		D3D12_COMPUTE_PIPELINE_STATE_DESC spd = {}; spd.pRootSignature = rr.sun_rs; spd.CS = { g_cs_sun_dir, sizeof(g_cs_sun_dir) };
		if (FAILED(rr.dev->CreateComputePipelineState(&spd, IID_PPV_ARGS(&rr.pso_sun[0])))) { logf("[sun] Pipeline failed."); return false; }
		spd.CS = { g_cs_sun_apply, sizeof(g_cs_sun_apply) };
		if (FAILED(rr.dev->CreateComputePipelineState(&spd, IID_PPV_ARGS(&rr.pso_sun[2])))) { logf("[sun] Pipeline failed."); return false; }
	}
	{
		// FC6's fog and sky: its constant buffer table (b0..b14, space 1), its texture table (t0..t7 as the fog uses it; t1, space 2 as the sky does), our buffer (root UAV u0)
		D3D12_DESCRIPTOR_RANGE sr[3] = {};
		sr[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV; sr[0].NumDescriptors = 15; sr[0].RegisterSpace = 1;
		sr[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; sr[1].NumDescriptors = 8; sr[1].RegisterSpace = 1;
		sr[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; sr[2].NumDescriptors = 1; sr[2].BaseShaderRegister = 1; sr[2].RegisterSpace = 2; sr[2].OffsetInDescriptorsFromTableStart = 1;
		D3D12_ROOT_PARAMETER sp[3] = {};
		sp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; sp[0].DescriptorTable.NumDescriptorRanges = 1; sp[0].DescriptorTable.pDescriptorRanges = &sr[0];
		sp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; sp[1].DescriptorTable.NumDescriptorRanges = 2; sp[1].DescriptorTable.pDescriptorRanges = &sr[1];
		sp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		D3D12_ROOT_SIGNATURE_DESC sd = {}; sd.NumParameters = 3; sd.pParameters = sp; sd.NumStaticSamplers = 1; sd.pStaticSamplers = &lin;
		if (FAILED(D3D12SerializeRootSignature(&sd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { release(err); logf("[fog] Root signature failed."); return false; }
		hr = rr.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rr.fog_rs));
		release(blob);
		if (FAILED(hr)) { logf("[fog] Root signature failed."); return false; }
		const D3D12_SHADER_BYTECODE fcs[2] = { { g_cs_fog_copy, sizeof(g_cs_fog_copy) }, { g_cs_sky_copy, sizeof(g_cs_sky_copy) } };
		for (int i = 0; i < 2; ++i)
		{
			D3D12_COMPUTE_PIPELINE_STATE_DESC d = {}; d.pRootSignature = rr.fog_rs; d.CS = fcs[i];
			if (FAILED(rr.dev->CreateComputePipelineState(&d, IID_PPV_ARGS(&rr.pso_fog[i])))) { logf("[fog] Pipeline failed."); return false; }
		}
	}
	{
		// FC6's lamps: 4 root constants, its constant buffer table (b0..b14, space 1), its texture table (t0, t1), our list (root UAV u0)
		D3D12_DESCRIPTOR_RANGE sr[3] = {};
		sr[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV; sr[0].NumDescriptors = 15; sr[0].RegisterSpace = 1;
		sr[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; sr[1].NumDescriptors = 2; sr[1].RegisterSpace = 1; sr[1].OffsetInDescriptorsFromTableStart = 0;
		sr[2].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; sr[2].NumDescriptors = 1; sr[2].RegisterSpace = 2; sr[2].OffsetInDescriptorsFromTableStart = 0;
		D3D12_ROOT_PARAMETER sp[4] = {};
		sp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; sp[0].Constants.Num32BitValues = 4;
		sp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; sp[1].DescriptorTable.NumDescriptorRanges = 1; sp[1].DescriptorTable.pDescriptorRanges = &sr[0];
		sp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; sp[2].DescriptorTable.NumDescriptorRanges = 2; sp[2].DescriptorTable.pDescriptorRanges = &sr[1];
		sp[3].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
		D3D12_ROOT_SIGNATURE_DESC sd = {}; sd.NumParameters = 4; sd.pParameters = sp;
		if (FAILED(D3D12SerializeRootSignature(&sd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { release(err); logf("[lamps] Root signature failed."); return false; }
		hr = rr.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rr.lamp_rs));
		release(blob);
		if (FAILED(hr)) { logf("[lamps] Root signature failed."); return false; }
		const D3D12_SHADER_BYTECODE lcs[2] = { { g_cs_lamps_copy, sizeof(g_cs_lamps_copy) }, { g_cs_lamps_expo, sizeof(g_cs_lamps_expo) } };
		for (int i = 0; i < 2; ++i)
		{
			D3D12_COMPUTE_PIPELINE_STATE_DESC lpd = {}; lpd.pRootSignature = rr.lamp_rs; lpd.CS = lcs[i];
			if (FAILED(rr.dev->CreateComputePipelineState(&lpd, IID_PPV_ARGS(&rr.pso_lamps[i])))) { logf("[lamps] Pipeline failed."); return false; }
		}
	}
	{
		// glowing effects: rr_prep's constants (camera), 8 root constants, table t0..t5 + u0
		D3D12_DESCRIPTOR_RANGE fr[2] = {};
		fr[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; fr[0].NumDescriptors = 6;
		fr[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; fr[1].NumDescriptors = 1; fr[1].OffsetInDescriptorsFromTableStart = 6;
		D3D12_ROOT_PARAMETER fp[3] = {};
		fp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
		fp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; fp[1].Constants.ShaderRegister = 1; fp[1].Constants.Num32BitValues = 8;
		fp[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; fp[2].DescriptorTable.NumDescriptorRanges = 2; fp[2].DescriptorTable.pDescriptorRanges = fr;
		D3D12_ROOT_SIGNATURE_DESC fd = {}; fd.NumParameters = 3; fd.pParameters = fp;
		if (FAILED(D3D12SerializeRootSignature(&fd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { release(err); logf("[fx] Root signature failed."); return false; }
		hr = rr.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rr.fx_rs));
		release(blob);
		if (FAILED(hr)) { logf("[fx] Root signature failed."); return false; }
		D3D12_COMPUTE_PIPELINE_STATE_DESC fpd = {}; fpd.pRootSignature = rr.fx_rs; fpd.CS = { g_cs_fx_cells, sizeof(g_cs_fx_cells) };
		if (FAILED(rr.dev->CreateComputePipelineState(&fpd, IID_PPV_ARGS(&rr.pso_fx[0])))) { logf("[fx] Pipeline failed."); return false; }
		fpd.CS = { g_cs_fx_mean, sizeof(g_cs_fx_mean) };
		if (FAILED(rr.dev->CreateComputePipelineState(&fpd, IID_PPV_ARGS(&rr.pso_fx[2])))) { logf("[fx] Pipeline failed."); return false; }
		fpd.CS = { g_cs_fx_cdf, sizeof(g_cs_fx_cdf) };
		if (FAILED(rr.dev->CreateComputePipelineState(&fpd, IID_PPV_ARGS(&rr.pso_fx[1])))) { logf("[fx] Pipeline failed."); return false; }
	}
	{
		// output -> render size: 4 root constants, table t0, t1 + u0
		D3D12_DESCRIPTOR_RANGE dr[2] = {};
		dr[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; dr[0].NumDescriptors = 2; dr[0].OffsetInDescriptorsFromTableStart = 0;
		dr[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; dr[1].NumDescriptors = 1; dr[1].OffsetInDescriptorsFromTableStart = 2;
		D3D12_ROOT_PARAMETER dp[2] = {};
		dp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; dp[0].Constants.Num32BitValues = 4;
		dp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; dp[1].DescriptorTable.NumDescriptorRanges = 2; dp[1].DescriptorTable.pDescriptorRanges = dr;
		D3D12_ROOT_SIGNATURE_DESC dd = {}; dd.NumParameters = 2; dd.pParameters = dp;
		if (FAILED(D3D12SerializeRootSignature(&dd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { release(err); logf("[rr] Downscale root signature failed."); return false; }
		hr = rr.dev->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&rr.down_rs));
		release(blob);
		if (FAILED(hr)) { logf("[rr] Downscale root signature failed."); return false; }
		D3D12_COMPUTE_PIPELINE_STATE_DESC dpd = {}; dpd.pRootSignature = rr.down_rs; dpd.CS = { g_cs_rr_down, sizeof(g_cs_rr_down) };
		if (FAILED(rr.dev->CreateComputePipelineState(&dpd, IID_PPV_ARGS(&rr.pso_down)))) { logf("[rr] Downscale pipeline failed."); return false; }
		dpd.CS = { g_cs_rr_resize, sizeof(g_cs_rr_resize) };
		if (FAILED(rr.dev->CreateComputePipelineState(&dpd, IID_PPV_ARGS(&rr.pso_resize)))) { logf("[rr] Resize pipeline failed."); return false; }
		dpd.CS = { g_cs_rr_guard, sizeof(g_cs_rr_guard) };
		if (FAILED(rr.dev->CreateComputePipelineState(&dpd, IID_PPV_ARGS(&rr.pso_guard)))) { logf("[rr] Guard pipeline failed."); return false; }
	}
	D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.NumDescriptors = RR_RING * SLOT_DESC; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
	if (FAILED(rr.dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&rr.heap)))) return false;
	rr.inc = rr.dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
	{
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_UPLOAD;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = SLOT_CB * RR_RING; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1;
		d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&rr.cb)))) return false;
		D3D12_RANGE none = { 0, 0 };
		rr.cb->Map(0, &none, reinterpret_cast<void **>(&rr.cb_ptr));
		// ocean: stats buffer (histogram + sea level, GPU only) and a readback ring of its 32-byte summary
		hp.Type = D3D12_HEAP_TYPE_DEFAULT; d.Width = 16384 + 256; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.wstats)))) return false;
		hp.Type = D3D12_HEAP_TYPE_READBACK; d.Width = 64 * RR_RING; d.Flags = D3D12_RESOURCE_FLAG_NONE;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&rr.wread)))) return false;
		void *wp = nullptr;
		if (FAILED(rr.wread->Map(0, nullptr, &wp))) return false;
		rr.wread_ptr = static_cast<const uint8_t *>(wp);
		hp.Type = D3D12_HEAP_TYPE_DEFAULT; d.Width = 64; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.estat)))) return false;
		d.Width = 64 + 128 * 128;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.lamps)))) return false;
		d.Width = FOG_SKY_AT + 64 * 64 * 8 + 16;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.fogbuf)))) return false;
		for (ID3D12Resource **t : { &rr.fog[0], &rr.fog[1], &rr.skymap })
		{
			const bool sky = t == &rr.skymap;
			D3D12_RESOURCE_DESC td = {}; td.Dimension = sky ? D3D12_RESOURCE_DIMENSION_TEXTURE2D : D3D12_RESOURCE_DIMENSION_TEXTURE3D;
			td.Width = sky ? 64 : FOG_W; td.Height = sky ? 64 : FOG_H; td.DepthOrArraySize = sky ? 1 : FOG_D; td.MipLevels = 1; td.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; td.SampleDesc.Count = 1;
			if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &td, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, nullptr, IID_PPV_ARGS(t)))) return false;
		}
		hp.Type = D3D12_HEAP_TYPE_READBACK; d.Width = 128 * RR_RING; d.Flags = D3D12_RESOURCE_FLAG_NONE;   // 64 statistics, 64 the head of the lamp list
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&rr.eread)))) return false;
		if (FAILED(rr.eread->Map(0, nullptr, &wp))) return false;
		rr.eread_ptr = static_cast<const uint32_t *>(wp);
		d.Width = 64 * RR_RING;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&rr.fxread)))) return false;
		if (FAILED(rr.fxread->Map(0, nullptr, &wp))) return false;
		rr.fxread_ptr = static_cast<const uint32_t *>(wp);
	}
	if (FAILED(rr.dev->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&rr.alloc)))) return false;
	if (FAILED(rr.dev->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, rr.alloc, nullptr, IID_PPV_ARGS(&rr.list)))) return false;
	rr.list->Close();
	if (FAILED(rr.dev->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&rr.fence)))) return false;
	rr.evt = CreateEventW(nullptr, FALSE, FALSE, nullptr);

	// NGX: nvngx_dlssd.dll (Ray Reconstruction) and nvngx_dlss.dll (DLSS) are looked for in <game bin>\fc6_rtgi_ngx\,
	// NGX's own logs go there too. Without NGX (no RTX GPU) FSR still works.
	static std::wstring folder = g_dir + L"fc6_rtgi_ngx";
	CreateDirectoryW(folder.c_str(), nullptr);
	static const wchar_t *paths[1] = { folder.c_str() };
	NVSDK_NGX_FeatureCommonInfo info = {};
	info.PathListInfo.Path = paths; info.PathListInfo.Length = 1;
	NVSDK_NGX_Result r = NVSDK_NGX_D3D12_Init_with_ProjectID(RR_PROJECT_ID, NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", folder.c_str(), rr.dev, &info);
	if (NVSDK_NGX_FAILED(r)) { logf("[rr] NGX init failed (0x%08x): no Ray Reconstruction or DLSS.", static_cast<unsigned>(r)); return true; }
	rr.ngx = true;
	r = NVSDK_NGX_D3D12_GetCapabilityParameters(&rr.params);
	if (NVSDK_NGX_FAILED(r) || !rr.params) { logf("[rr] NGX capability parameters failed (0x%08x).", static_cast<unsigned>(r)); rr.params = nullptr; return true; }
	const auto check = [&](const char *what, const char *dll, const char *av, const char *nd, const char *ir)
	{
		int avail = 0, needs_driver = 0, init_result = 0;
		rr.params->Get(av, &avail); rr.params->Get(nd, &needs_driver); rr.params->Get(ir, &init_result);
		if (avail) logf("[rr] NGX: %s available.", what);
		else logf("[rr] NGX: %s not available (needs newer driver: %d, init result 0x%08x). Is %s in %ls?", what, needs_driver, static_cast<unsigned>(init_result), dll, folder.c_str());
		return avail != 0;
	};
	rr.has_rr = check("Ray Reconstruction", "nvngx_dlssd.dll", NVSDK_NGX_Parameter_SuperSamplingDenoising_Available,
		NVSDK_NGX_Parameter_SuperSamplingDenoising_NeedsUpdatedDriver, NVSDK_NGX_Parameter_SuperSamplingDenoising_FeatureInitResult);
	rr.has_sr = check("DLSS", "nvngx_dlss.dll", NVSDK_NGX_Parameter_SuperSampling_Available,
		NVSDK_NGX_Parameter_SuperSampling_NeedsUpdatedDriver, NVSDK_NGX_Parameter_SuperSampling_FeatureInitResult);
	return true;
}

// Textures + the RR feature at w x h (DLAA). Recorded on our list, run on the present queue, waited for.
// DLSS quality mode for a render size -> output size: the one whose dynamic-resolution range holds the render
// size (closest optimal size first); by ratio if NGX can't say.
static NVSDK_NGX_PerfQuality_Value rr_quality(bool sr, UINT w, UINT h, UINT ow, UINT oh, const char *&name)
{
	if (w >= ow && h >= oh) { name = "DLAA"; return NVSDK_NGX_PerfQuality_Value_DLAA; }
	static const NVSDK_NGX_PerfQuality_Value modes[] = { NVSDK_NGX_PerfQuality_Value_MaxQuality, NVSDK_NGX_PerfQuality_Value_Balanced,
		NVSDK_NGX_PerfQuality_Value_MaxPerf, NVSDK_NGX_PerfQuality_Value_UltraPerformance };
	static const char *const names[] = { "Quality", "Balanced", "Performance", "Ultra Performance" };
	int best = -1; long long best_d = 0;
	for (int i = 0; i < 4; ++i)
	{
		unsigned optw = 0, opth = 0, maxw = 0, maxh = 0, minw = 0, minh = 0; float sharp = 0;
		const NVSDK_NGX_Result q = sr ? NGX_DLSS_GET_OPTIMAL_SETTINGS(rr.params, ow, oh, modes[i], &optw, &opth, &maxw, &maxh, &minw, &minh, &sharp)
			: NGX_DLSSD_GET_OPTIMAL_SETTINGS(rr.params, ow, oh, modes[i], &optw, &opth, &maxw, &maxh, &minw, &minh, &sharp);
		if (NVSDK_NGX_FAILED(q) || !optw) continue;
		logf("[rr] DLSS %s for %ux%u: optimal %ux%u, range %ux%u to %ux%u.", names[i], ow, oh, optw, opth, minw, minh, maxw, maxh);
		if (w < minw || h < minh || w > maxw || h > maxh) continue;
		const long long d = std::llabs(static_cast<long long>(optw) - w);
		if (best < 0 || d < best_d) { best = i; best_d = d; }
	}
	if (best < 0)
	{
		const float r = static_cast<float>(w) / ow;
		best = r >= 0.62f ? 0 : r >= 0.55f ? 1 : r >= 0.45f ? 2 : 3;
	}
	name = names[best];
	return modes[best];
}

// The upscaler for the textures rr_create made: an NGX feature, or an FSR context.
static bool rr_create_feature(ID3D12CommandQueue *q, UINT w, UINT h, UINT ow, UINT oh)
{
	if (rr.backend == 2)
	{
		static const std::wstring folder = g_dir + L"fc6_rtgi_ffx";
		if (!rr.fsr.load(folder)) { logf("[fsr] %s (error %u).", rr.fsr.error, rr.fsr.err); return false; }
		if (!rr.fsr.create(rr.dev, w, h, ow, oh, rr.fsr3 != 0)) { logf("[fsr] %s (error %u; offered: %s).", rr.fsr.error, rr.fsr.err, rr.fsr.listed.c_str()); return false; }
		const float f = static_cast<float>(ow) / w;
		rr.quality = f < 1.01f ? "Native AA" : f < 1.6f ? "Quality" : f < 1.85f ? "Balanced" : f < 2.5f ? "Performance" : "Ultra Performance";
		logf("[fsr] FSR %s created: %ux%u -> %ux%u (%s). This GPU and driver offer: %s.", rr.fsr.version, w, h, ow, oh, rr.quality, rr.fsr.listed.c_str());
		return true;
	}
	const bool sr = rr.backend == 1;
	if (!rr.params || !(sr ? rr.has_sr : rr.has_rr)) { logf("[rr] %s is not available on this system.", upscaler_name(rr.backend)); return false; }
	const int flags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_DepthInverted |
		NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
	const NVSDK_NGX_PerfQuality_Value quality = rr_quality(sr, w, h, ow, oh, rr.quality);
	rr.alloc->Reset();
	rr.list->Reset(rr.alloc, nullptr);
	NVSDK_NGX_Result r;
	if (sr)
	{
		NVSDK_NGX_DLSS_Create_Params cp = {};
		cp.Feature.InWidth = w; cp.Feature.InHeight = h; cp.Feature.InTargetWidth = ow; cp.Feature.InTargetHeight = oh;
		cp.Feature.InPerfQualityValue = quality; cp.InFeatureCreateFlags = flags;
		// RTX 20 and 30 (PCI ids below 0x2600) lack the number format that makes DLSS 4.5's models M and L quick: model K
		// in every mode there. Newer cards: NVIDIA's choice per mode.
		const bool old_rtx = g_device_id.load() != 0 && g_device_id.load() < 0x2600;
		for (const char *m : { NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_DLAA, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraQuality, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Quality,
			NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Balanced, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_Performance, NVSDK_NGX_Parameter_DLSS_Hint_Render_Preset_UltraPerformance })
			rr.params->Set(m, static_cast<unsigned>(old_rtx ? NVSDK_NGX_DLSS_Hint_Render_Preset_K : NVSDK_NGX_DLSS_Hint_Render_Preset_Default));
		r = NGX_D3D12_CREATE_DLSS_EXT(rr.list, 1, 1, &rr.handle, rr.params, &cp);
	}
	else
	{
		NVSDK_NGX_DLSSD_Create_Params cp = {};
		cp.InDenoiseMode = NVSDK_NGX_DLSS_Denoise_Mode_DLUnified;
		cp.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Packed;
		cp.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_HW;
		cp.InWidth = w; cp.InHeight = h; cp.InTargetWidth = ow; cp.InTargetHeight = oh;
		cp.InPerfQualityValue = quality; cp.InFeatureCreateFlags = flags;
		// Preset F = the DLSS 4.5 model ("RR2"). Asked for by name: "default" may change with NVIDIA's updates. It needs driver 580.
		const auto preset = [&](unsigned p)
		{
			for (const char *m : { NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_DLAA, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_UltraQuality,
				NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Quality, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Balanced,
				NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_Performance, NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_UltraPerformance })
				rr.params->Set(m, p);
		};
		preset(NVSDK_NGX_RayReconstruction_Hint_Render_Preset_F);
		r = NGX_D3D12_CREATE_DLSSD_EXT(rr.list, 1, 1, &rr.handle, rr.params, &cp);
		if (NVSDK_NGX_FAILED(r) || !rr.handle)
		{
			logf("[rr] Preset F (DLSS 4.5) refused (0x%08x; it needs driver 580 or newer): using preset E.", static_cast<unsigned>(r));
			rr.handle = nullptr; preset(NVSDK_NGX_RayReconstruction_Hint_Render_Preset_E);
			r = NGX_D3D12_CREATE_DLSSD_EXT(rr.list, 1, 1, &rr.handle, rr.params, &cp);
		}
		else logf("[rr] Ray Reconstruction preset F (DLSS 4.5).");
	}
	rr.list->Close();
	if (NVSDK_NGX_FAILED(r) || !rr.handle) { logf("[rr] Creating %s at %ux%u -> %ux%u failed (0x%08x).", upscaler_name(rr.backend), w, h, ow, oh, static_cast<unsigned>(r)); rr.handle = nullptr; return false; }
	ID3D12CommandList *lists[] = { rr.list };
	q->ExecuteCommandLists(1, lists);
	q->Signal(rr.fence, ++rr.fval);
	if (rr.fence->GetCompletedValue() < rr.fval)
	{
		rr.fence->SetEventOnCompletion(rr.fval, rr.evt);
		if (WaitForSingleObject(rr.evt, 5000) != WAIT_OBJECT_0) { logf("[rr] Feature creation did not finish in 5 s."); return false; }
	}
	logf("[rr] %s created: %ux%u -> %ux%u (%s, HDR, reversed-Z, auto exposure).", upscaler_name(rr.backend), w, h, ow, oh, rr.quality);
	return true;
}

static bool rr_create(ID3D12CommandQueue *q, UINT w, UINT h, UINT ow, UINT oh, ID3D12Resource *rt0, ID3D12Resource *rt1)
{
	rr.depth = rr_texture(w, h, DXGI_FORMAT_R32_FLOAT, true);
	rr.mv = rr_texture(w, h, DXGI_FORMAT_R16G16_FLOAT, true);
	rr.pdepth = rr_texture(w, h, DXGI_FORMAT_R32_FLOAT, true); rr.specmv = rr_texture(w, h, DXGI_FORMAT_R16G16_FLOAT, true); rr.uncov = rr_texture(w, h, DXGI_FORMAT_R8_UNORM, true);
	rr.albedo = rr_texture(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, true);
	rr.normal = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
	rr.spec = rr_texture(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, true);
	rr.out = rr_texture(ow, oh, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
	const bool small_out = rr.sw > ow && rr.sh > oh;
	if (small_out) { rr.full = rr_texture(rr.sw, rr.sh, DXGI_FORMAT_R16G16B16A16_FLOAT, true); logf("[rr] The upscaler makes %ux%u, then a sharp resize to %ux%u.", ow, oh, rr.sw, rr.sh); }
	rr.gb[0] = rr_texture(w, h, typed_unorm(rt0->GetDesc().Format), false);
	rr.gb[1] = rr_texture(w, h, typed_unorm(rt1->GetDesc().Format), false);
	rr.color_in = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
	rr.prev_lit = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
	const D3D12_RESOURCE_STATES U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	for (int i = 0; i < 2; ++i)
	{
		rr.res_a[i] = rr_texture(w, h, DXGI_FORMAT_R32G32B32A32_FLOAT, true, U);
		rr.res_b[i] = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
		rr.geo[i] = rr_texture(w, h, DXGI_FORMAT_R32G32B32A32_FLOAT, true, U);
	}
	rr.tmp_a = rr_texture(w, h, DXGI_FORMAT_R32G32B32A32_FLOAT, true, U);
	rr.tmp_b = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
	rr.gi = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
	rr.water = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
	rr.opaque = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
	rr.caus = rr_texture(w, h, DXGI_FORMAT_R16_FLOAT, true, U);
	rr.rmo = rr_texture((w + 1) / 2, (h + 1) / 2, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
	rr.rhit = rr_texture((w + 1) / 2, (h + 1) / 2, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);   // FC6's reflection size (gi_on_rays makes it full size when asked)
	rr.giw = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true);
	rr.ao = rr_texture(w, h, DXGI_FORMAT_R16_FLOAT, true, U);
	rr.entmv = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
	rr.sun = rr_texture(w, h, DXGI_FORMAT_R8G8B8A8_UNORM, true, U);
	rr.lampd = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, true, U);
	rr.fxbefore = rr_texture(w, h, DXGI_FORMAT_R16G16B16A16_FLOAT, false, D3D12_RESOURCE_STATE_COPY_DEST);
	for (ID3D12Resource **tp : { &rr.fxd[0], &rr.fxd[1], &rr.wdepth })
	{
		auto &t = *tp; const bool whole = tp == &rr.wdepth;
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC d = {}; d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = whole ? w : (w + 7) / 8; d.Height = whole ? h : (h + 7) / 8; d.DepthOrArraySize = 1; d.MipLevels = 1;
		d.Format = DXGI_FORMAT_R32_TYPELESS; d.SampleDesc.Count = 1; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_DEPTH_STENCIL;
		D3D12_CLEAR_VALUE cv = {}; cv.Format = DXGI_FORMAT_D32_FLOAT; cv.DepthStencil.Depth = tp == &rr.fxd[1] ? 1.0f : 0.0f;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_DEPTH_WRITE, &cv, IID_PPV_ARGS(&t)))) t = nullptr;
	}
	rr.rmask = rr_texture((w + 1) / 2, (h + 1) / 2, DXGI_FORMAT_R8_UNORM, true, U);
	{
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = static_cast<UINT64>(GI_CELLS) * 32 + static_cast<UINT64>(DETAIL_SLOTS) * 8 + (8ull << 20) /* bricks of leaves */; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1;
		d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.cache)))) rr.cache = nullptr;
		d.Width = 256;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.rcal)))) rr.rcal = nullptr;
		d.Width = 49152 + 64 * 36 * 256;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.tiles)))) rr.tiles = nullptr;
		d.Width = 65600 + static_cast<UINT64>((w + 63) / 64) * ((h + 63) / 64) * 64 * 32;
		if (FAILED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&rr.fx)))) rr.fx = nullptr;
	}
	for (ID3D12Resource **t : RR_ALL_RESOURCES)
		if (!*t && (t != &rr.full || small_out)) { logf("[rr] Texture creation failed."); return false; }
	rr.gb_src[0] = reinterpret_cast<uint64_t>(rt0); rr.gb_src[1] = reinterpret_cast<uint64_t>(rt1);
	g_rhit_res = rr.rhit; g_rcal_res = rr.rcal; g_rmask_res = rr.rmask;

	if (!rr_create_feature(q, w, h, ow, oh)) return false;
	rr.w = w; rr.h = h; rr.ow = ow; rr.oh = oh; rr.slot = 0; rr.up_logged = false; rr.prev_frame = 0; rr.gi_prev_frame = rr.lit_frame = rr.gi_res_frame = rr.water_frame = rr.ao_frame = rr.ent_frame = rr.fx_frame = 0;
	fx_targets(rr.dev, rr.fxd[0], rr.fxd[1], rr.fxbefore, w, h); ws_target(rr.dev, rr.wdepth, w, h); g_water_on = &g_water_mode;
	return true;
}

// RELAX / REBLUR instances follow the settings: one for the GI (not with Ray Reconstruction), one for the occlusion.
static void nrd_on_present(uint64_t frame)
{
	const auto follow = [&](nrd_runner &r, int want, const char *what)
	{
		if (want && rr.nrd_failed[want]) want = 0;
		if (r.denoiser == want) return;
		r.retire([&](IUnknown *p) { rr.graveyard.push_back({ frame, p }); });
		if (!want) return;
		if (r.create(rr.dev, rr.w, rr.h, want)) logf("[nrd] %s denoiser: %s at %ux%u.", what, want == 1 ? "RELAX" : "REBLUR", rr.w, rr.h);
		else
		{
			logf("[nrd] %s could not start (%s).", want == 1 ? "RELAX" : "REBLUR", r.error);
			r.retire([](IUnknown *p) { p->Release(); });
			rr.nrd_failed[want] = true;
		}
	};
	const bool gi = rr.backend != 0 && g_gi_mode.load() != 0, ao = g_ao_mode.load() != 0;
	int d = rr.backend != 0 ? g_denoiser.load() : 0;
	// AMD Ray Regeneration takes the GI and the occlusion together
	const UINT want = d == 3 && !rr.rreg_failed ? (gi ? FFX_DENOISER_SIGNAL_INDIRECT_DIFFUSE : 0u) | (ao ? FFX_DENOISER_SIGNAL_AMBIENT_OCCLUSION : 0u) : 0u;
	if (want != rr.rreg.signals)
	{
		const auto keep = [&](IUnknown *p) { rr.graveyard.push_back({ frame, p }); };
		const auto keep_ctx = [&](ffxContext c) { rr.old_fsr.push_back({ frame, c }); };
		rr.rreg.retire(keep, keep_ctx);
		if (want)
		{
			static const std::wstring folder = g_dir + L"fc6_rtgi_ffx";
			if (rr.rreg.create(rr.fsr, folder, rr.dev, rr.w, rr.h, want)) { rr.rreg_offered = 1; logf("[rreg] AMD Ray Regeneration %s: %ux%u,%s%s.", rr.rreg.version, rr.w, rr.h, gi ? " GI" : "", ao ? " occlusion" : ""); }
			else
			{
				logf("[rreg] AMD Ray Regeneration is not used: %s (error %u). RELAX and REBLUR take over.", rr.rreg.error, rr.rreg.err);
				rr.rreg_offered = rr.rreg.version[0] ? 1 : 0; rr.rreg_failed = true;
				rr.rreg.retire([](IUnknown *p) { p->Release(); }, keep_ctx);
			}
		}
	}
	if (d == 3 && rr.rreg_failed) d = 1;
	follow(rr.nrd_gi, gi && d != 3 ? d : 0, "GI");
	follow(rr.nrd_ao, ao && !(rr.rreg.signals & FFX_DENOISER_SIGNAL_AMBIENT_OCCLUSION) ? 3 : 0, "Ambient occlusion");
}

static void vram_look(ID3D12Device *dev)
{
	static IDXGIAdapter3 *a = nullptr; static bool tried = false;
	if (!tried) { tried = true; IDXGIFactory4 *f = nullptr; HMODULE m = LoadLibraryExW(L"dxgi.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32); auto *mk = m ? reinterpret_cast<HRESULT(WINAPI *)(REFIID, void **)>(reinterpret_cast<void *>(GetProcAddress(m, "CreateDXGIFactory1"))) : nullptr; if (mk && SUCCEEDED(mk(IID_PPV_ARGS(&f)))) { f->EnumAdapterByLuid(dev->GetAdapterLuid(), IID_PPV_ARGS(&a)); f->Release(); } }
	DXGI_QUERY_VIDEO_MEMORY_INFO v = {}; if (!a || FAILED(a->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &v))) return;
	g_vram_used = static_cast<uint32_t>(v.CurrentUsage >> 20); g_vram_most = static_cast<uint32_t>(v.Budget >> 20);
}
// Neural rendering goes before the upscaler where its input is clean, after it where the input still has the rays' noise (Ray Reconstruction)
static bool nr_before() { const int p = g_nr_place.load(); return p == 1 || (p == 0 && rr.backend != 0); }
static void nr_on_present(ID3D12CommandQueue *q, uint64_t frame)
{
	if (!g_nr.load()) { rr.nr_failed = false; if (rr.nr.n || rr.nr.out) nr_retire(frame); return; }
	if (rr.nr_failed || !rr.ngx || !rr.params) { if (!rr.ngx && rr.nr.error.empty()) rr.nr.error = "it needs a GeForce RTX 50 card"; return; }
	const nr_settings s = rr.nr_want; const bool b = nr_before(); const UINT w = b ? rr.w : rr.ow, h = b ? rr.h : rr.oh;
	if (rr.nr.fits(w, h, s)) return;
	// a slider being dragged: wait until it rests
	const bool same = s.passes == rr.nr_seen.passes && s.preset == rr.nr_seen.preset && s.scale == rr.nr_seen.scale; rr.nr_seen = s; rr.nr_calm = same ? rr.nr_calm + 1 : 0; if (rr.nr.n && rr.nr.w == w && rr.nr.h == h && rr.nr.n == static_cast<UINT>(s.passes) && rr.nr.preset == s.preset && rr.nr_calm < 30) return;
	if (!rr.nr.init(rr.dev)) { rr.nr_failed = true; logf("[nr] Neural rendering: %s failed.", rr.nr.error.c_str()); return; }
	nr_retire(frame); vram_look(rr.dev); const uint32_t before = g_vram_used;
	rr.alloc->Reset(); rr.list->Reset(rr.alloc, nullptr);
	const bool ok = rr.nr.create(rr.list, w, h, s); rr.list->Close();
	ID3D12CommandList *ls[] = { rr.list }; q->ExecuteCommandLists(1, ls); q->Signal(rr.fence, ++rr.fval);
	if (rr.fence->GetCompletedValue() < rr.fval) { rr.fence->SetEventOnCompletion(rr.fval, rr.evt); WaitForSingleObject(rr.evt, 5000); }
	if (!ok) { const std::string e = rr.nr.error; nr_retire(frame); rr.nr.error = e; rr.nr_failed = true; logf("[nr] Neural rendering is off: %s (0x%08x).", e.c_str(), rr.nr.code); return; }
	vram_look(rr.dev); logf("[nr] Neural rendering: %d pass(es), %ux%u, %s the upscaler, %u MB (now %u of %u MB in use).", s.passes, rr.nr.mw, rr.nr.mh, b ? "before" : "after", g_vram_used - before, g_vram_used.load(), g_vram_most.load());
}

// Is the video memory (nearly) full with that much more in it? Past its limit Windows moves textures to RAM and everything crawls.
static std::atomic<uint32_t> g_vram_limit{ 0 };   // MB, for tests; 0: what Windows allows
static bool vram_tight(double more_mb)
{
	vram_look(rr.dev); const double most = g_vram_limit ? g_vram_limit.load() : g_vram_most.load();
	return most > 0 && g_vram_used + more_mb > 0.97 * most;
}
static bool gb_adopt(int i, ID3D12Resource *t)
{
	const uint64_t h = reinterpret_cast<uint64_t>(t); if (rr.gb_src[i] == h) return true;
	if (!rr.ready || !rr.gb[i] || !t) return false;
	const D3D12_RESOURCE_DESC a = t->GetDesc(), b = rr.gb[i]->GetDesc();
	if (a.Width != b.Width || a.Height != b.Height || typed_unorm(a.Format) != b.Format || a.SampleDesc.Count != 1 || a.MipLevels != b.MipLevels || a.DepthOrArraySize != b.DepthOrArraySize) return false;
	rr.gb_src[i] = h; if (i == 0) ++rr.n_swap; return true;
}

// Called at Present: frees what FC6's lists no longer use, creates or re-creates the feature for F3 mode 4.
static void rr_on_present(ID3D12Device *dev, ID3D12CommandQueue *q, uint64_t frame)
{
	std::lock_guard<std::mutex> lock(rr.m);
	for (size_t i = 0; i < rr.graveyard.size();)
		if (frame > rr.graveyard[i].first + 8) { rr.graveyard[i].second->Release(); rr.graveyard.erase(rr.graveyard.begin() + i); }
		else ++i;
	for (size_t i = 0; i < rr.old_nr.size();)
		if (frame > rr.old_nr[i].first + 8) { const auto m = rr.old_nr[i].second; if (m.first) NVSDK_NGX_D3D12_ReleaseFeature(m.first); if (m.second) NVSDK_NGX_D3D12_DestroyParameters(m.second); rr.old_nr.erase(rr.old_nr.begin() + i); }
		else ++i;
	if (frame % 64 == 0) vram_look(dev);
	for (size_t i = 0; i < rr.old_handles.size();)
		if (frame > rr.old_handles[i].first + 8) { NVSDK_NGX_D3D12_ReleaseFeature(rr.old_handles[i].second); rr.old_handles.erase(rr.old_handles.begin() + i); }
		else ++i;
	for (size_t i = 0; i < rr.old_fsr.size();)
		if (frame > rr.old_fsr[i].first + 8) { rr.fsr.destroy(rr.old_fsr[i].second); rr.old_fsr.erase(rr.old_fsr.begin() + i); }
		else ++i;
	if (g_vendor.load() && g_vendor.load() != NVIDIA && g_upscaler.load() != 2)   // DLSS never runs here
	{
		g_upscaler = 2;
		logf("[rr] This GPU is not a GeForce RTX: FSR replaces DLSS.");
	}
	const int backend = g_upscaler.load(), fsr3 = backend == 2 ? g_fsr3.load() : 0;
	if (g_taa_mode.load() != 4 || rr.dead) return;
	if (g_parked.used && frame % 60 == 0 && vram_tight(0.05 * g_vram_most)) { logf("[rr] Video memory nearly full: the textures kept for the other render size are given back."); rr_drop_parked(frame); }
	if (rr.asleep) return;   // a menu without a 3D scene: rr_evaluate wakes us
	if (rr.ready && frame % 60 == 0 && frame > std::max(rr.prev_frame, rr.made_frame) + 300 && vram_tight(0.07 * g_vram_most))
	{
		logf("[rr] No 3D scene for a while and the video memory is nearly full (%u of %u MB): ours is given back until there is one.", g_vram_used.load(), g_vram_most.load());
		rr_retire(frame); rr_drop_parked(frame); rr.asleep = true; return;
	}
	if (rr.failed[backend] && backend < 2 && rr.dev && !rr.has_rr && !rr.has_sr)   // a GeForce without DLSS
	{
		g_upscaler = 2; logf("[rr] DLSS does not run on this card or driver: FSR replaces it."); return;
	}
	if (rr.failed[backend]) { if (rr.ready) rr_retire(frame); return; }   // FC6's TAA takes over
	if (!rr.dev)
	{
		if (!rr_init(dev)) { rr.dead = true; logf("[rr] Disabled for this session."); return; }
	}
	const UINT w = taa_size_w(), h = taa_size_h();   // FC6's render size (1.5x the output in cutscenes)
	auto *rt0 = reinterpret_cast<ID3D12Resource *>(g_tracked[1].load()), *rt1 = reinterpret_cast<ID3D12Resource *>(g_tracked[2].load());
	if (w == 0 || h == 0 || !rt0 || !rt1) return;
	// upscaling: RR outputs the screen size when FC6 renders below it (Resolution Scale < 100%); in cutscenes
	// FC6 renders above it (supersampling) and RR stays at the render size (FC6 scales it down)
	const UINT bw = g_bb_w.load(), bh = g_bb_h.load();
	const bool up = g_rr_upscale.load() != 0 && bw && bh && w < bw && h < bh;
	const float share = up ? rr_out_share(w, bw) : 1.0f;
	const UINT sw = up ? bw : w, sh = up ? bh : h, ow = share < 1 ? static_cast<UINT>(bw * share * 0.5f + 0.5f) * 2 : sw, oh = share < 1 ? static_cast<UINT>(bh * share * 0.5f + 0.5f) * 2 : sh;
	// FC6 often makes its screen textures anew at the same size (phone camera, cutscenes, menus). We keep copies, so nothing of ours
	// depends on which ones they are: go on with the new ones. (Making everything again took 0.1 s and dropped all history each time.)
	gb_adopt(0, rt0); gb_adopt(1, rt1);
	if (rr.ready && rr.backend == backend && rr.fsr3 == fsr3 && rr.w == w && rr.h == h && rr.ow == ow && rr.oh == oh && rr.sw == sw && rr.sh == sh && rr.gb_src[0] == reinterpret_cast<uint64_t>(rt0) && rr.gb_src[1] == reinterpret_cast<uint64_t>(rt1))
	{
		nrd_on_present(frame); nr_on_present(q, frame);
		return;
	}
	if (rt0->GetDesc().Width != w || rt0->GetDesc().Height != h) return;   // G-buffer not at that size yet
	if (rr.w && (rr.w != w || rr.h != h || rr.ow != ow || rr.oh != oh)) logf("[rr] Render size is now %ux%u, output %ux%u: re-creating %s.", w, h, ow, oh, upscaler_name(backend));
	if (g_parked.used && (g_parked.backend != backend || g_parked.fsr3 != fsr3 || g_parked.since + 36000 < frame)) rr_drop_parked(frame);   // (kept for 10 minutes at most)
	const bool back = g_parked.used && g_parked.w == w && g_parked.h == h && g_parked.ow == ow && g_parked.oh == oh && g_parked.sw == sw && g_parked.sh == sh;
	rr_set cur;
	if (rr.ready && rr.w && rr.backend == backend && rr.fsr3 == fsr3 && (back || !vram_tight((rr.w * 260.0 * rr.h + rr.ow * 40.0 * rr.oh + w * 260.0 * h + ow * 40.0 * oh) / 1048576 + 0.1 * g_vram_most)))
	{ rr_swap_set(cur); cur.used = true; cur.since = frame; }
	rr_retire(frame);   // (what was kept above isn't in it)
	if (back)
	{
		rr_swap_set(g_parked); g_parked.used = false;
		if (cur.used) std::swap(g_parked, cur);   // the set we just left is the one kept now
		rr.gb_src[0] = rr.gb_src[1] = 0; rr.prev_frame = 0;
		g_rhit_res = rr.rhit; g_rcal_res = rr.rcal; g_rmask_res = rr.rmask;
		fx_targets(rr.dev, rr.fxd[0], rr.fxd[1], rr.fxbefore, w, h); ws_target(rr.dev, rr.wdepth, w, h); g_water_on = &g_water_mode;
		logf("[rr] Back to %ux%u: the textures kept from before are used again (nothing made).", w, h);
		nrd_on_present(frame); nr_on_present(q, frame);
		rr.made_frame = frame; rr.ready = true; g_rr_ready = true; return;
	}
	if (cur.used) { rr_drop_parked(frame); std::swap(g_parked, cur); }
	// The old set goes once FC6's lists are done with it (8 frames). Where both don't fit, the new one waits for that; FC6's TAA fills in.
	if (!rr.graveyard.empty() && vram_tight((w * 260.0 * h + ow * 40.0 * oh) / 1048576)) { if (!rr.waited) { rr.waited = true; logf("[rr] The video memory is nearly full (%u of %u MB): the old textures go before the new ones come.", g_vram_used.load(), g_vram_most.load()); } return; }
	rr.waited = false; rr.made_frame = frame;
	rr.backend = backend; rr.fsr3 = fsr3; rr.sw = sw; rr.sh = sh;
	if (!rr_create(q, w, h, ow, oh, rt0, rt1)) { rr_retire(frame); rr.failed[backend] = true; logf("[rr] %s is off until it is chosen again.", upscaler_name(backend)); return; }
	nrd_on_present(frame); nr_on_present(q, frame);
	rr.ready = true; g_rr_ready = true;
}

// End of FC6's G-buffer pass (from on_barrier): copy RT0 / RT1 for the albedo, normal and roughness guides.
static bool rr_gb_copy(command_list *cl, int i, uint64_t res, D3D12_RESOURCE_STATES now)
{
	std::lock_guard<std::mutex> lock(rr.m);
	if (!rr.ready || !rr.gb[i] || !gb_adopt(i, reinterpret_cast<ID3D12Resource *>(res))) return false;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	auto *src = reinterpret_cast<ID3D12Resource *>(res);
	const D3D12_RESOURCE_STATES src_state = (now & D3D12_RESOURCE_STATE_COPY_SOURCE) ? now : D3D12_RESOURCE_STATE_COPY_SOURCE;
	D3D12_RESOURCE_BARRIER b[2]; UINT n = 0;
	rr_barrier(l, src, now, src_state, b, n);
	rr_barrier(l, rr.gb[i], D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_DEST, b, n);
	l->ResourceBarrier(n, b);
	l->CopyResource(rr.gb[i], src);
	for (UINT k = 0; k < n; ++k) std::swap(b[k].Transition.StateBefore, b[k].Transition.StateAfter);
	l->ResourceBarrier(n, b);
	return true;
}

// A read state that adds compute-shader access to what the resource is in now, or a plain SRV state if it is
// in a write state.
static D3D12_RESOURCE_STATES srv_state(D3D12_RESOURCE_STATES now)
{
	const D3D12_RESOURCE_STATES writes = D3D12_RESOURCE_STATE_RENDER_TARGET | D3D12_RESOURCE_STATE_UNORDERED_ACCESS |
		D3D12_RESOURCE_STATE_DEPTH_WRITE | D3D12_RESOURCE_STATE_COPY_DEST | D3D12_RESOURCE_STATE_RESOLVE_DEST | D3D12_RESOURCE_STATE_STREAM_OUT;
	if (now & writes) return D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	return now | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
}

static DXGI_FORMAT stencil_srv_format(DXGI_FORMAT f)
{
	switch (f)
	{
	case DXGI_FORMAT_R32G8X24_TYPELESS: case DXGI_FORMAT_D32_FLOAT_S8X24_UINT: return DXGI_FORMAT_X32_TYPELESS_G8X24_UINT;
	case DXGI_FORMAT_R24G8_TYPELESS: case DXGI_FORMAT_D24_UNORM_S8_UINT: return DXGI_FORMAT_X24_TYPELESS_G8_UINT;
	default: return DXGI_FORMAT_UNKNOWN;
	}
}

static void rr_raw_uav(ID3D12Resource *buf, D3D12_CPU_DESCRIPTOR_HANDLE h)
{
	D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {};
	ud.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; ud.Format = DXGI_FORMAT_R32_TYPELESS;
	ud.Buffer.NumElements = static_cast<UINT>(buf->GetDesc().Width / 4); ud.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW;
	rr.dev->CreateUnorderedAccessView(buf, nullptr, &ud, h);
}

// The newest ocean summary the GPU has finished (rr.m held).
static void water_readback(uint64_t now)
{
	uint64_t best = 0; int bi = -1;
	for (int i = 0; i < static_cast<int>(RR_RING); ++i)
		if (rr.wread_frame[i] && rr.wread_frame[i] + 3 <= now && rr.wread_frame[i] > best) { best = rr.wread_frame[i]; bi = i; }
	if (bi < 0 || !rr.wread_ptr || best == g_wstat.frame) return;
	uint32_t v[7];
	memcpy(v, rr.wread_ptr + 64 * bi, sizeof(v));
	memcpy(&g_wstat.level, &v[0], 4);
	g_wstat.valid = v[1]; g_wstat.since = v[2]; g_wstat.peak = v[3]; g_wstat.pixels = v[4]; g_wstat.cand = v[5];
	g_wstat.over = v[6]; g_wstat.frame = best;
}

static ID3D12Resource *prof_buffer(UINT64 n)
{
	D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_READBACK;
	D3D12_RESOURCE_DESC d = {}; d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = n; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
	ID3D12Resource *r = nullptr;
	return SUCCEEDED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COPY_DEST, nullptr, IID_PPV_ARGS(&r))) ? r : nullptr;
}
// GPU times of our passes, averaged over the log's 5 seconds. Slots 0..19 = before FC6's rays, 20..31 = at the upscaler.
static struct
{
	ID3D12QueryHeap *heap = nullptr; ID3D12Resource *read = nullptr; const uint64_t *ptr = nullptr; bool dead = false;
	const char *name[RR_RING][32] = {}; uint64_t frame[RR_RING][2] = {}; UINT n = 0, k = 0, base = 0;
	std::vector<std::pair<const char *, double>> sum; uint32_t frames = 0;
} prof;
static void prof_begin(ID3D12GraphicsCommandList *l, UINT k, UINT part, uint64_t frame)
{
	if (prof.dead) return;
	if (!prof.heap)
	{
		D3D12_QUERY_HEAP_DESC qd = {}; qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP; qd.Count = RR_RING * 32;
		prof.read = prof_buffer(RR_RING * 32 * 8);
		void *p = nullptr;
		if (!prof.read || FAILED(rr.dev->CreateQueryHeap(&qd, IID_PPV_ARGS(&prof.heap))) || FAILED(prof.read->Map(0, nullptr, &p))) { prof.dead = true; return; }
		prof.ptr = static_cast<const uint64_t *>(p);
	}
	const UINT base = part ? 20 : 0, end = part ? 32 : 20;
	if (prof.frame[k][part] && prof.frame[k][part] + RR_RING <= frame && ent.qfreq)
	{
		for (UINT i = base + 1; i < end && prof.name[k][i]; ++i)
		{
			const uint64_t a = prof.ptr[k * 32 + i - 1], b = prof.ptr[k * 32 + i];
			auto it = std::find_if(prof.sum.begin(), prof.sum.end(), [&](const auto &e) { return e.first == prof.name[k][i]; });
			if (it == prof.sum.end()) { prof.sum.push_back({ prof.name[k][i], 0.0 }); it = prof.sum.end() - 1; }
			if (b > a) it->second += 1000.0 * (b - a) / ent.qfreq;
		}
		if (!part) ++prof.frames;
	}
	for (UINT i = base; i < end; ++i) prof.name[k][i] = nullptr;
	prof.frame[k][part] = frame; prof.k = k; prof.base = prof.n = base;
	l->EndQuery(prof.heap, D3D12_QUERY_TYPE_TIMESTAMP, k * 32 + prof.n++);
}
static void prof_tick(ID3D12GraphicsCommandList *l, const char *name)   // name: a literal
{
	if (prof.dead || !prof.heap || prof.n >= (prof.base ? 32u : 20u)) return;
	prof.name[prof.k][prof.n] = name;
	l->EndQuery(prof.heap, D3D12_QUERY_TYPE_TIMESTAMP, prof.k * 32 + prof.n++);
}
static void prof_end(ID3D12GraphicsCommandList *l)
{
	if (!prof.dead && prof.heap) l->ResolveQueryData(prof.heap, D3D12_QUERY_TYPE_TIMESTAMP, prof.k * 32 + prof.base, prof.n - prof.base, prof.read, (prof.k * 32 + prof.base) * 8);
}

// Is the sun low, is it night? FC6's exposure is 0.1 to 1 by day, about 7 at dusk and hundreds to thousands at night; its sun never goes
// below 24 degrees (0.41) and the moon takes its place there. Both a few frames old (read back), and eased over a second or two.
static void light_mood(float dt, uint64_t frame)
{
	float e = 0; memcpy(&e, &rr.lamp_head[1], 4);
	const bool known = rr.expo_frame && rr.expo_frame + 240 >= frame && e > 0 && std::isfinite(e);
	if (known) rr.mood_e = e;
	const auto step = [](float a, float b, float x) { const float t = std::min(1.0f, std::max(0.0f, (x - a) / (b - a))); return t * t * (3 - 2 * t); };
	const float le = rr.mood_e > 0 ? std::log2(rr.mood_e) : -10.0f, z = rr.sun_dir[2];
	const float dark = step(2.0f, 5.5f, le), low = z > 0 ? (1 - step(0.45f, 0.60f, z)) * (1 - step(4.0f, 7.0f, le)) : 0;
	const float k = rr.mood ? 1 - std::exp(-std::min(dt, 0.1f) / 1.5f) : known ? 1.0f : 0.0f;
	if (known) rr.mood = true;
	rr.dark += (dark - rr.dark) * k; rr.low_sun += (low - rr.low_sun) * k;
}

// Glowing effects of this frame -> a list of light sources for the next frame's GI (rr.m held). After the upscaler:
// its output is the picture the GI shades with. Everything of ours is in its resting state here.
static void fx_build(ID3D12GraphicsCommandList *l, const taa_cl *s, UINT k, uint64_t frame)
{
	const uint64_t now = g_present_count.load();
	if (s->scene && s->scene != fx.want[0].load()) { fx.want[1] = fx.want[0].load(); fx.want[0] = s->scene; }
	if (!rr.fx || fx.clear_frame.load() != now || fx.before_frame.load() != now) return;   // no effect was drawn
	const UINT tx = (rr.w + 63) / 64, ty = (rr.h + 63) / 64;
	// (FC6 sometimes goes on with a copy of its picture after the first effects: both have been upscaled from, so it is known to be one)
	const uint64_t from = fx.scene.load();
	if (!s->scene || (s->scene != from && from != fx.want[0].load() && from != fx.want[1].load()) || tx * ty > 8192) { ++rr.n_fx_lost; return; }
	auto *scene = reinterpret_cast<ID3D12Resource *>(s->scene);
	const UINT at = k * SLOT_DESC + RR_DESC + GI_DESC + DOWN_DESC + SUN_DESC;
	D3D12_CPU_DESCRIPTOR_HANDLE h = rr.heap->GetCPUDescriptorHandleForHeapStart(); h.ptr += static_cast<SIZE_T>(at) * rr.inc;
	D3D12_GPU_DESCRIPTOR_HANDLE gh = rr.heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += static_cast<UINT64>(at) * rr.inc;
	D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
	sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1;
	sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
	for (ID3D12Resource *t : { rr.fxbefore, scene, rr.prev_lit }) { rr.dev->CreateShaderResourceView(t, &sd, h); h.ptr += rr.inc; }
	sd.Format = DXGI_FORMAT_R32_FLOAT;
	for (ID3D12Resource *t : { rr.fxd[0], rr.fxd[1], rr.depth }) { rr.dev->CreateShaderResourceView(t, &sd, h); h.ptr += rr.inc; }
	rr_raw_uav(rr.fx, h);
	const D3D12_RESOURCE_STATES R = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, C0 = D3D12_RESOURCE_STATE_COMMON;
	const D3D12_RESOURCE_STATES sread = srv_state(s->scene_state), U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	D3D12_RESOURCE_BARRIER b[8]; UINT n = 0;
	const auto move = [&](bool in)
	{
		const auto one = [&](ID3D12Resource *t, D3D12_RESOURCE_STATES rest, D3D12_RESOURCE_STATES use) { rr_barrier(l, t, in ? rest : use, in ? use : rest, b, n); };
		one(rr.fxd[0], D3D12_RESOURCE_STATE_DEPTH_WRITE, R); one(rr.fxd[1], D3D12_RESOURCE_STATE_DEPTH_WRITE, R);
		one(rr.fxbefore, D3D12_RESOURCE_STATE_COPY_DEST, R); one(scene, s->scene_state, sread);
		one(rr.prev_lit, C0, R); one(rr.depth, C0, R);
		l->ResourceBarrier(n, b); n = 0;
	};
	move(true);
	l->SetDescriptorHeaps(1, &rr.heap);
	l->SetComputeRootSignature(rr.fx_rs);
	l->SetComputeRootConstantBufferView(0, rr.cb->GetGPUVirtualAddress() + k * SLOT_CB);
	struct { uint32_t w, h, tx, ty; float strength; uint32_t fresh, unused[2]; } a = { rr.w, rr.h, tx, ty, g_fx_strength.load(), rr.fx_frame + 1 == frame ? 0u : 1u, { 1u, 0u } };
	l->SetComputeRoot32BitConstants(1, 8, &a, 0);
	l->SetComputeRootDescriptorTable(2, gh);
	D3D12_RESOURCE_BARRIER ub = {}; ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
	l->SetPipelineState(rr.pso_fx[2]); l->Dispatch(1, 1, 1); l->ResourceBarrier(1, &ub);
	l->SetPipelineState(rr.pso_fx[0]); l->Dispatch(tx, ty, 1); l->ResourceBarrier(1, &ub);
	l->SetPipelineState(rr.pso_fx[1]); l->Dispatch(1, 1, 1);
	rr_barrier(l, rr.fx, U, D3D12_RESOURCE_STATE_COPY_SOURCE, b, n);
	move(false);
	l->CopyBufferRegion(rr.fxread, 64 * k, rr.fx, 0, 32);
	rr_barrier(l, rr.fx, D3D12_RESOURCE_STATE_COPY_SOURCE, U, b, n);
	l->ResourceBarrier(n, b);
	if (rr.fxread_frame[k] && rr.fxread_frame[k] + RR_RING <= frame)
	{
		const uint32_t *v = rr.fxread_ptr + k * 16;
		memcpy(&rr.fx_power, v, 4); memcpy(&rr.fx_mean, v + 4, 4); rr.fx_spots = std::max(rr.fx_spots, v[5]);
	}
	rr.fxread_frame[k] = frame; rr.fx_frame = frame; ++rr.n_fx;
	if (!rr.fx_logged) { rr.fx_logged = true; logf("[fx] First frame with effects as light sources: picture %llx, %ux%u tiles.", static_cast<unsigned long long>(s->scene), tx, ty); }
}

// At FC6's TAA resolve draw (F3 mode 4). Returns true when RR wrote the resolve's target and the draw is skipped.
static bool rr_evaluate(command_list *cl, taa_cl *s)
{
	fx.done_frame = g_present_count.load();   // what comes after this is menus and the HUD
	if (!g_rr_ready.load()) { std::lock_guard<std::mutex> lock(rr.m); rr.asleep = false; ++rr.n_not_ready; return false; }
	device *dev = cl->get_device();
	std::lock_guard<std::mutex> lock(rr.m);
	if (!rr.ready) { ++rr.n_not_ready; return false; }
	if (const uint64_t v = g_two_views_frame.load(std::memory_order_relaxed); v != ~0ull && v + 1 >= g_present_count.load(std::memory_order_relaxed)) { ++rr.n_views; return false; }
	if (s->rr_color == 0 || s->rt0 == 0) { ++rr.n_no_color; return false; }
	auto *color = reinterpret_cast<ID3D12Resource *>(s->rr_color), *target = reinterpret_cast<ID3D12Resource *>(s->rt0);
	const D3D12_RESOURCE_DESC cd = color->GetDesc(), td = target->GetDesc();
	if (cd.Width != rr.w || cd.Height != rr.h || td.Width != rr.w || td.Height != rr.h || td.SampleDesc.Count != 1 ||
		!is_full_rgba16f(dev->get_resource_desc(resource{ s->rt0 })))
	{ ++rr.n_size; return false; }

	// FC6's depth and its state in this list
	auto *depth = reinterpret_cast<ID3D12Resource *>(g_tracked[0].load());
	D3D12_RESOURCE_STATES dstate = D3D12_RESOURCE_STATE_COMMON;
	bool dknown = false;
	uint64_t frame;
	{
		std::lock_guard<std::mutex> l2(g_mutex);
		frame = g_frame + 1;   // the frame being recorded: g_frame counts Presents
		if (auto it = g_pending_states.find(reinterpret_cast<uint64_t>(cl)); it != g_pending_states.end() && (it->second.set & 1))
		{ dstate = to_d3d12(it->second.u[0]); dknown = true; }
		else if (g_tracked_known[0]) { dstate = g_tracked_state[0]; dknown = true; }
	}
	const DXGI_FORMAT dfmt = depth ? depth_srv_format(depth->GetDesc().Format) : DXGI_FORMAT_UNKNOWN;
	if (!depth || !dknown || dfmt == DXGI_FORMAT_UNKNOWN || depth->GetDesc().Width != rr.w) { ++rr.n_no_depth; return false; }
	if (!rr.gb[0] || !rr.gb[1]) { ++rr.n_gb; return false; }

	camera_slot cam;
	if (!get_camera(static_cast<float>(rr.w) / rr.h, g_older != 0, cam, 1)) { ++rr.n_no_cam; return false; }
	const bool next = rr.prev_frame != 0 && rr.prev_frame < frame && frame - rr.prev_frame <= 3,   // (a frame or two left to FC6, when its textures are new: the motion is measured from our last one)
		 cut = rr.cut_rr.next(next ? &rr.prev_cam : nullptr, cam), dive = g_wstat.valid && rr.under != (cam.pos[2] < g_wstat.level - (rr.under ? 0.0f : 0.35f) && cam.pos[2] > g_wstat.level - 60), prev_ok = next && !cut && !dive;   // a cut starts afresh, and so does the view when it dives: the picture from above the water must not linger
	if (cut) ++rr.n_cut; if (dive) { rr.under = !rr.under; ++rr.n_dive; }
	const float eye_was = rr.prev_cam.pos[2];
	std::swap(rr.depth, rr.pdepth);   // rr_prep writes the new one

	// constants + descriptors for this slot
	const UINT k = static_cast<UINT>(frame % RR_RING);
	const int gm = g_gi_mode.load();
	rr_constants c = {};
	c.eye[0] = eye_was; c.eye[1] = g_wstat.level; c.eye[2] = prev_ok && g_wstat.valid ? 1.0f : 0.0f;
	memcpy(c.inv_view, cam.inv_view, 64);
	memcpy(c.inv_proj, cam.inv_proj, 64);
	memcpy(c.prev_view_proj, prev_ok ? rr.prev_cam.view_proj : cam.view_proj, 64);
	memcpy(c.cam_pos, cam.pos, 12);
	c.size[0] = static_cast<float>(rr.w); c.size[1] = static_cast<float>(rr.h); c.size[2] = 1.0f / c.size[0]; c.size[3] = 1.0f / c.size[1];
	c.jit[0] = cam.jx * cam.wsign; c.jit[1] = cam.jy * cam.wsign;
	c.jit[2] = prev_ok ? rr.prev_cam.jx * rr.prev_cam.wsign : c.jit[0];
	c.jit[3] = prev_ok ? rr.prev_cam.jy * rr.prev_cam.wsign : c.jit[1];
	c.flags[0] = (prev_ok ? 1u : 0u) | (rr.ent_frame == frame ? 2u : 0u) | (g_rhit_frame.load() == frame ? 4u | (rr.rhit->GetDesc().Width == rr.w ? 16u : 0u) : 0u) | (rr.lampd_frame == frame ? 8u : 0u) | (rr.fog_frame[frame & 1] == frame ? 32u : 0u);
	const bool rreg_gi = gm != 0 && (rr.rreg.signals & FFX_DENOISER_SIGNAL_INDIRECT_DIFFUSE) != 0, rreg_ao = rr.ao_frame == frame && (rr.rreg.signals & FFX_DENOISER_SIGNAL_AMBIENT_OCCLUSION) != 0;
	const bool ao_now = rr.ao_frame == frame && (rr.nrd_ao.denoiser != 0 || rreg_ao), nrd_now = gm != 0 && (rr.nrd_gi.denoiser != 0 || rreg_gi);
	const bool later = ao_now || nrd_now;   // GI and occlusion go in after rr_prep (light_apply)
	c.flags[1] = (gm == 2 ? 2u : gm != 0 ? 1u : 0u) | (later ? 4u : 0u);
	c.gi[0] = g_gi_strength.load();
	const bool water_now = rr.water_frame == frame;
	c.flags[2] = static_cast<uint32_t>(g_water_mode.load()); c.flags[3] = water_now ? 1u : 0u;
	c.gi[1] = g_water_strength.load(); c.gi[2] = g_water_murk.load(); c.gi[3] = g_sea_manual.load() ? 1.0f : 0.0f;
	c.crack[0] = g_ao_fine.load() ? g_ao_fine_strength.load() : 0.0f; c.crack[1] = 0.05f; c.crack[2] = g_water_haze.load(); c.crack[3] = g_water_caus.load();
	const bool rays = rr.gi_frame == frame && rr.wbind.tlas != 0;
	if (rays) c.flags[0] |= 64u;
	// Sprites drawn over the lit picture this frame (smoke, dust, fire): what we add to surfaces lies behind them
	const uint64_t fx_from = fx.scene.load(), fx_now = g_present_count.load();
	const bool over = rr.fx && rr.fxbefore && rr.fxd[0] && g_fx_on.load() && fx.clear_frame.load() == fx_now && fx.before_frame.load() == fx_now && s->scene &&
		(s->scene == fx_from || fx_from == fx.want[0].load() || fx_from == fx.want[1].load());
	auto *over_scene = over ? reinterpret_cast<ID3D12Resource *>(s->scene) : nullptr;
	if (over) { c.flags[0] |= 1024u; ++rr.n_over; }
	{ LARGE_INTEGER a, f; QueryPerformanceCounter(&a); QueryPerformanceFrequency(&f); c.time[0] = rr.last_t.QuadPart ? static_cast<float>(static_cast<double>(a.QuadPart - rr.last_t.QuadPart) / f.QuadPart) : 0.016f; }
	{ const uint32_t f32 = static_cast<uint32_t>(frame); memcpy(&c.time[1], &f32, 4); light_mood(c.time[0], frame); c.time[2] = rr.low_sun * g_sunset.load(); c.time[3] = rr.dark * (1 - g_night.load()); }
	memcpy(rr.cb_ptr + k * SLOT_CB, &c, sizeof(c));
	{
		D3D12_CPU_DESCRIPTOR_HANDLE h = rr.heap->GetCPUDescriptorHandleForHeapStart();
		h.ptr += static_cast<SIZE_T>(k * SLOT_DESC) * rr.inc;
		D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
		sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1;
		sd.Format = dfmt; rr.dev->CreateShaderResourceView(depth, &sd, h); h.ptr += rr.inc;
		for (int i = 0; i < 2; ++i) { sd.Format = rr.gb[i]->GetDesc().Format; rr.dev->CreateShaderResourceView(rr.gb[i], &sd, h); h.ptr += rr.inc; }
		sd.Format = cd.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS ? DXGI_FORMAT_R16G16B16A16_FLOAT : cd.Format;
		rr.dev->CreateShaderResourceView(color, &sd, h); h.ptr += rr.inc;
		// t4: FC6's stencil (plane 1), the water mask; a null view (reads 0) if the depth format has none
		const DXGI_FORMAT sfmt = stencil_srv_format(depth->GetDesc().Format);
		sd.Format = sfmt != DXGI_FORMAT_UNKNOWN ? sfmt : DXGI_FORMAT_R32G32_UINT; sd.Texture2D.PlaneSlice = 1;
		rr.dev->CreateShaderResourceView(sfmt != DXGI_FORMAT_UNKNOWN ? depth : nullptr, &sd, h); h.ptr += rr.inc;
		sd.Texture2D.PlaneSlice = 0;
		D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		for (ID3D12Resource *t : { rr.depth, rr.mv, rr.albedo, rr.normal, rr.spec, rr.gi, rr.color_in, rr.water, rr.opaque })
		{ ud.Format = t->GetDesc().Format; rr.dev->CreateUnorderedAccessView(t, nullptr, &ud, h); h.ptr += rr.inc; }
		rr_raw_uav(rr.wstats, h); h.ptr += rr.inc;   // u9
		ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; rr.dev->CreateUnorderedAccessView(rr.giw, nullptr, &ud, h); h.ptr += rr.inc;   // u10
		rr.dev->CreateUnorderedAccessView(rr.entmv, nullptr, &ud, h);   // u11
		for (ID3D12Resource *t : { rr.specmv, rr.pdepth, rr.uncov, rr.rhit, rr.lampd, rr.caus, rr.rmo })   // u12..u18
		{ h.ptr += rr.inc; ud.Format = t->GetDesc().Format; rr.dev->CreateUnorderedAccessView(t, nullptr, &ud, h); }
		h.ptr += rr.inc; fog_srv(rr.fog[frame & 1], h);   // t5
		sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		for (ID3D12Resource *t : { over ? rr.fxbefore : nullptr, over_scene }) { h.ptr += rr.inc; rr.dev->CreateShaderResourceView(t, &sd, h); }   // t8, t9
		sd.Format = DXGI_FORMAT_R32_FLOAT; h.ptr += rr.inc; rr.dev->CreateShaderResourceView(over ? rr.fxd[0] : nullptr, &sd, h);   // t10
	}

	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	const D3D12_RESOURCE_STATES R = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	const D3D12_RESOURCE_STATES C0 = D3D12_RESOURCE_STATE_COMMON, U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	const D3D12_RESOURCE_STATES dread = srv_state(dstate), cread = srv_state(s->rr_color_state);
	ID3D12Resource *guides[8] = { rr.depth, rr.mv, rr.albedo, rr.normal, rr.spec, rr.color_in, rr.specmv, rr.uncov };
	D3D12_RESOURCE_BARRIER b[24]; UINT n = 0;

	// 1. guides
	rr_barrier(l, rr.pdepth, C0, U, b, n);
	rr_barrier(l, depth, dstate, dread, b, n);
	for (auto *t : rr.gb) rr_barrier(l, t, C0, R, b, n);
	for (auto *t : guides) rr_barrier(l, t, C0, U, b, n);
	rr_barrier(l, rr.giw, C0, U, b, n);
	prof_begin(l, k, 1, frame);
	rr_barrier(l, color, s->rr_color_state, cread, b, n);
	l->ResourceBarrier(n, b); n = 0;
	ID3D12DescriptorHeap *heaps[] = { rr.heap };
	l->SetDescriptorHeaps(1, heaps);
	if (water_now)   // the water's reflection rays: FC6 has drawn its water by now
	{
		const bool shape = ws.drawn.load() == g_present_count.load();
		const uint32_t flag = shape ? 1u : 0u; memcpy(rr.cb_ptr + k * SLOT_CB + GI_CB_OFF + offsetof(gi_constants, winfo) + 12, &flag, 4);
		if (shape) ++rr.n_wshape;
		rr_barrier(l, rr.pdepth, U, R, b, n); rr_barrier(l, rr.prev_lit, C0, R, b, n); rr_barrier(l, rr.wdepth, D3D12_RESOURCE_STATE_DEPTH_WRITE, R, b, n);
		l->ResourceBarrier(n, b); n = 0;
		l->SetComputeRootSignature(rr.gi_rs);
		l->SetComputeRootConstantBufferView(0, rr.cb->GetGPUVirtualAddress() + k * SLOT_CB + GI_CB_OFF);
		l->SetComputeRootShaderResourceView(1, rr.wbind.tlas);
		l->SetComputeRootUnorderedAccessView(2, rr.cache->GetGPUVirtualAddress());
		D3D12_GPU_DESCRIPTOR_HANDLE wh = rr.heap->GetGPUDescriptorHandleForHeapStart(); wh.ptr += static_cast<UINT64>(k * SLOT_DESC + RR_DESC) * rr.inc;
		l->SetComputeRootDescriptorTable(3, wh);
		l->SetComputeRootShaderResourceView(4, rr.wbind.ent); l->SetComputeRootShaderResourceView(5, rr.wbind.pos);
		l->SetComputeRootShaderResourceView(6, rr.wbind.prev); l->SetComputeRootShaderResourceView(7, rr.wbind.reuse);
		l->SetPipelineState(rr.pso_water[1]);
		l->Dispatch((rr.w + 7) / 8, (rr.h + 7) / 8, 1);
		rr_barrier(l, rr.pdepth, R, U, b, n); rr_barrier(l, rr.prev_lit, R, C0, b, n); rr_barrier(l, rr.wdepth, R, D3D12_RESOURCE_STATE_DEPTH_WRITE, b, n);
		b[n] = {}; b[n].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; ++n;
		l->ResourceBarrier(n, b); n = 0;
		prof_tick(l, "ocean");
	}
	l->SetComputeRootSignature(rr.rs);
	l->SetComputeRootConstantBufferView(0, rr.cb->GetGPUVirtualAddress() + k * SLOT_CB);
	l->SetComputeRootUnorderedAccessView(4, rr.cache->GetGPUVirtualAddress()); l->SetComputeRootConstantBufferView(5, rr.cb->GetGPUVirtualAddress() + k * SLOT_CB + GI_CB_OFF);
	l->SetComputeRootShaderResourceView(2, rays ? rr.wbind.tlas : 0); l->SetComputeRootShaderResourceView(3, rays ? rr.wbind.ent : 0);
	D3D12_GPU_DESCRIPTOR_HANDLE th = rr.heap->GetGPUDescriptorHandleForHeapStart(); th.ptr += static_cast<UINT64>(k * SLOT_DESC) * rr.inc;
	l->SetComputeRootDescriptorTable(1, th);
	const auto over_move = [&](bool in)
	{
		const auto one = [&](ID3D12Resource *t, D3D12_RESOURCE_STATES rest, D3D12_RESOURCE_STATES use) { rr_barrier(l, t, in ? rest : use, in ? use : rest, b, n); };
		one(rr.fxd[0], D3D12_RESOURCE_STATE_DEPTH_WRITE, R); one(rr.fxbefore, D3D12_RESOURCE_STATE_COPY_DEST, R);
		if (over_scene != color) one(over_scene, s->scene_state, srv_state(s->scene_state));
		if (n) l->ResourceBarrier(n, b); n = 0;
	};
	if (over) over_move(true);
	l->SetPipelineState(rr.pso_meter); l->Dispatch(1, 1, 1);   // how bright FC6's picture is now
	{ D3D12_RESOURCE_BARRIER mb = {}; mb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; l->ResourceBarrier(1, &mb); }
	l->SetPipelineState(rr.backend == 0 ? rr.pso : rr.pso_plain);
	l->Dispatch((rr.w + 7) / 8, (rr.h + 7) / 8, 1);
	if (over) over_move(false);
	rr_barrier(l, depth, dread, dstate, b, n);
	for (auto *t : rr.gb) rr_barrier(l, t, R, C0, b, n);
	rr_barrier(l, rr.pdepth, U, C0, b, n);
	for (auto *t : guides) if (!later || t != rr.color_in) rr_barrier(l, t, U, R, b, n);
	rr_barrier(l, rr.giw, U, R, b, n);
	rr_barrier(l, color, cread, s->rr_color_state, b, n);
	rr_barrier(l, rr.out, C0, U, b, n);
	l->ResourceBarrier(n, b); n = 0;

	LARGE_INTEGER now, freq; QueryPerformanceCounter(&now); QueryPerformanceFrequency(&freq);
	const float dt = rr.last_t.QuadPart ? static_cast<float>(static_cast<double>(now.QuadPart - rr.last_t.QuadPart) * 1000.0 / freq.QuadPart) : 16.7f;
	rr.last_t = now;
	const int js = g_rr_jit.load(), ms = g_rr_mats.load();
	float w2v[16], v2c[16];
	const bool mats = invert4(cam.inv_view, w2v) && invert4(cam.inv_proj, v2c);

	prof_tick(l, "guides");
	// 2. GI and occlusion denoised by Ray Regeneration or RELAX / REBLUR, then added to the colour
	if (later)
	{
		nrd_frame nf = {};
		nf.depth = rr.depth; nf.normal = rr.normal; nf.mv = rr.mv; nf.inv_proj = cam.inv_proj;
		if (mats) { memcpy(nf.w2v, w2v, 64); memcpy(nf.v2c, v2c, 64); nf.v2c[2] = nf.v2c[6] = 0; }   // [0][2], [1][2]: the jitter
		nf.jitter[0] = -c.jit[0] * 0.5f * rr.w; nf.jitter[1] = c.jit[1] * 0.5f * rr.h;
		nf.dt_ms = std::min(std::max(dt, 0.1f), 200.0f); nf.reset = !prev_ok;
		ID3D12Resource *gi = rr.gi, *ao = nullptr; uint32_t gmode = gm ? 0 : 3;
		if (rr.rreg.ctx && mats && (rr.rreg.signals & FFX_DENOISER_SIGNAL_INDIRECT_DIFFUSE ? rreg_gi : true) && (rr.rreg.signals & FFX_DENOISER_SIGNAL_AMBIENT_OCCLUSION ? rreg_ao : true))
		{
			rreg_frame rf = {};
			rf.depth = rr.depth; rf.normal = rr.normal; rf.mv = rr.mv; rf.albedo = rr.albedo;
			rf.entmv = rr.ent_frame == frame ? rr.entmv : nullptr; rf.gi = rreg_gi ? rr.gi : nullptr; rf.ao = rreg_ao ? rr.ao : nullptr;
			rf.inv_proj = cam.inv_proj; rf.inv_view = cam.inv_view;
			memcpy(rf.w2v, nf.w2v, 64); memcpy(rf.v2c, nf.v2c, 64);
			rf.reset = !prev_ok || !invert4(rr.prev_cam.inv_view, rf.prev_w2v);
			memcpy(rf.pos, cam.pos, 12); memcpy(rf.prev_pos, rf.reset ? cam.pos : rr.prev_cam.pos, 12);
			rf.jitter[0] = c.jit[0] * 0.5f * rr.w; rf.jitter[1] = -c.jit[1] * 0.5f * rr.h;
			if (rr.rreg.run(rr.fsr, l, frame, rf))
			{
				if (rreg_gi) { gi = rr.rreg.out_gi; ++rr.n_nrd; }
				if (rreg_ao) { ao = rr.rreg.out_ao; ++rr.n_ao; }
			}
			else { ++rr.n_nrd_bad; rr.rreg_failed = true; logf("[rreg] Ray Regeneration stopped (error %u): RELAX and REBLUR take over.", rr.rreg.err); }
		}
		if (rr.nrd_gi.denoiser && nrd_now && mats)
		{
			nf.signal = rr.gi;
			if (rr.nrd_gi.run(l, frame, nf)) { gi = rr.nrd_gi.out.r; gmode = static_cast<uint32_t>(rr.nrd_gi.denoiser); ++rr.n_nrd; }
			else ++rr.n_nrd_bad;
		}
		if (rr.nrd_ao.denoiser && ao_now && mats)
		{
			nf.signal = rr.ao; nf.hit_a = std::max(0.1f, g_ao_radius.load()); nf.hit_b = AO_RADIUS_GROW;
			if (rr.nrd_ao.run(l, frame, nf)) { ao = rr.nrd_ao.out.r; ++rr.n_ao; }
			else ++rr.n_nrd_bad;
		}
		if (rr.n_nrd_bad && !rr.nrd_logged) { rr.nrd_logged = true; logf("[nrd] A denoiser did not run (%s / %s).", rr.nrd_gi.error, rr.nrd_ao.error); }
		rr.light.run(l, frame, rr.w, rr.h, rr.giw, gi, gmode, ao, g_ao_strength.load(), g_gi_strength.load(), rr.color_in);
		rr_barrier(l, rr.color_in, U, R, b, n);
		l->ResourceBarrier(n, b); n = 0;
		prof_tick(l, "denoiser");
	}

	// 3. the upscaler
	const float jx = c.jit[0] * 0.5f * rr.w * ((js & 1) ? -1.0f : 1.0f), jy = -c.jit[1] * 0.5f * rr.h * ((js & 2) ? -1.0f : 1.0f);
	// FC6's particle mask (rain, sparks, smoke: drawn after lighting, no motion): RR keeps the current frame there
	// instead of treating it as noise
	auto *pmask = reinterpret_cast<ID3D12Resource *>(g_rr_pmask.load());
	ID3D12Resource *mask = nullptr;
	D3D12_RESOURCE_STATES pm_from = s->pmask_state, pm_to = pm_from;
	if (pmask && g_rr_pmask_on.load() && s->pmask_known)
	{
		const D3D12_RESOURCE_DESC pd = pmask->GetDesc();
		if (pd.Width == rr.w && pd.Height == rr.h)
		{
			pm_to = srv_state(pm_from);
			if (pm_to != pm_from) { rr_barrier(l, pmask, pm_from, pm_to, b, n); l->ResourceBarrier(n, b); n = 0; }
			mask = pmask;
			++rr.n_pmask;
		}
	}
	if (mats && fg_running())   // frame generation gets the same depth, motion and camera; before the upscaler, its inputs are readable
	{
		fg_frame ff; ff.depth = rr.depth; ff.mv = rr.mv; ff.w = rr.w; ff.h = rr.h; ff.jx = jx; ff.jy = jy; ff.dt = dt; ff.near_z = cam.near_z; ff.reset = !prev_ok; ff.fov = 2.0f * std::atan(1.0f / std::max(std::fabs(v2c[5]), 1e-3f));
		fg_camera(ff, cam.inv_view, cam.inv_proj, v2c, rr.prev_cam.inv_view, rr.prev_cam.inv_proj, prev_ok);
		const auto C = D3D12_RESOURCE_STATE_COMMON; rr_barrier(l, rr.depth, R, C, b, n); rr_barrier(l, rr.mv, R, C, b, n); l->ResourceBarrier(n, b); n = 0;
		fg_scene(l, reinterpret_cast<uint64_t>(cl), ff);
		rr_barrier(l, rr.depth, C, R, b, n); rr_barrier(l, rr.mv, C, R, b, n); l->ResourceBarrier(n, b); n = 0;
	}
	// Neural rendering gets the picture, the depth, the motion of everything (water and characters too) and the particle mask
	const nr_settings ns = rr.nr_want; const bool nr_pre = nr_before();
	const auto neural = [&](ID3D12Resource *pic, UINT w, UINT h) -> bool
	{
		if (!g_nr.load() || rr.nr_failed || !rr.nr.n || rr.nr.w != w || rr.nr.h != h) return false;
		nr_frame nf = { rr.depth, rr.mv, w == rr.w ? mask : nullptr, rr.w, rr.h, dt, !prev_ok || rr.nr_frame + 1 != frame };
		if (!rr.nr.run(l, frame, pic, nf, ns)) { rr.nr_failed = true; logf("[nr] Neural rendering stopped (0x%08x).", rr.nr.code); return false; }
		rr.nr_frame = frame; ++rr.n_nr; prof_tick(l, "neural rendering"); return true;
	};
	const bool nr_in = nr_pre && neural(rr.color_in, rr.w, rr.h);
	ID3D12Resource *const cin = nr_in ? rr.nr.out : rr.color_in;
	bool ok = false;
	int err = 0;
	if (rr.backend == 2)
	{
		fsr_frame ff = {};
		ff.color = cin; ff.depth = rr.depth; ff.mv = rr.mv; ff.out = rr.out; ff.reactive = mask;
		ff.w = rr.w; ff.h = rr.h; ff.ow = rr.ow; ff.oh = rr.oh; ff.jitter[0] = jx; ff.jitter[1] = jy;
		ff.dt_ms = dt; ff.near_z = cam.near_z; ff.reset = !prev_ok;
		ff.fov_y = mats && std::fabs(v2c[5]) > 1e-3f ? 2.0f * std::atan(1.0f / std::fabs(v2c[5])) : 1.0f;
		ok = rr.fsr.run(l, ff); err = static_cast<int>(rr.fsr.err);
	}
	else if (rr.backend == 1)
	{
		NVSDK_NGX_D3D12_DLSS_Eval_Params ep = {};
		ep.Feature.pInColor = cin; ep.Feature.pInOutput = rr.out; ep.pInDepth = rr.depth; ep.pInMotionVectors = rr.mv;
		ep.InJitterOffsetX = jx; ep.InJitterOffsetY = jy;
		ep.InRenderSubrectDimensions = { rr.w, rr.h };
		ep.InReset = prev_ok ? 0 : 1;
		ep.InMVScaleX = 1.0f; ep.InMVScaleY = 1.0f;
		ep.InFrameTimeDeltaInMsec = dt;
		ep.pInBiasCurrentColorMask = mask;
		const NVSDK_NGX_Result r = NGX_D3D12_EVALUATE_DLSS_EXT(l, rr.handle, rr.params, &ep);
		ok = NVSDK_NGX_SUCCEED(r); err = static_cast<int>(r);
	}
	else
	{
		NVSDK_NGX_D3D12_DLSSD_Eval_Params ep = {};
		ep.pInColor = cin; ep.pInOutput = rr.out; ep.pInDepth = rr.depth; ep.pInMotionVectors = rr.mv;
		ep.pInDiffuseAlbedo = rr.albedo; ep.pInSpecularAlbedo = rr.spec; ep.pInNormals = rr.normal; ep.pInRoughness = rr.normal;
		ep.InJitterOffsetX = jx; ep.InJitterOffsetY = jy;
		ep.InRenderSubrectDimensions = { rr.w, rr.h };
		ep.InReset = prev_ok ? 0 : 1;
		ep.InMVScaleX = 1.0f; ep.InMVScaleY = 1.0f;
		ep.InFrameTimeDeltaInMsec = dt;
		if (ms != 2 && mats)
		{
			for (int i = 0; i < 16; ++i)   // FC6: row-major, column vectors (mul(M, v)); mode 0 hands RR the transpose
			{
				rr.w2v[i] = ms == 0 ? w2v[(i % 4) * 4 + i / 4] : w2v[i];
				rr.v2c[i] = ms == 0 ? v2c[(i % 4) * 4 + i / 4] : v2c[i];
			}
			ep.pInWorldToViewMatrix = rr.w2v; ep.pInViewToClipMatrix = rr.v2c;
		}
		ep.pInMotionVectorsReflections = rr.specmv; ep.pInDisocclusionMask = rr.uncov;
		ep.pInBiasCurrentColorMask = mask;   // RR 310 ignores it (tests/test_rr_ghost.cpp), DLSS and FSR use theirs
		ep.InBiasCurrentColorSubrectBase = { 0, 0 };
		const NVSDK_NGX_Result r = NGX_D3D12_EVALUATE_DLSSD_EXT(l, rr.handle, rr.params, &ep);
		ok = NVSDK_NGX_SUCCEED(r); err = static_cast<int>(r);
	}
	if (mask && pm_to != pm_from) { rr_barrier(l, pmask, pm_to, pm_from, b, n); l->ResourceBarrier(n, b); n = 0; }

	if (ok)   // no dots the input doesn't account for
	{
		const UINT base = k * SLOT_DESC + RR_DESC + GI_DESC + 6;
		D3D12_CPU_DESCRIPTOR_HANDLE h = rr.heap->GetCPUDescriptorHandleForHeapStart(); h.ptr += static_cast<SIZE_T>(base) * rr.inc;
		D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
		sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1; sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		rr.dev->CreateShaderResourceView(cin, &sd, h); h.ptr += rr.inc; rr.dev->CreateShaderResourceView(rr.prev_lit, &sd, h); h.ptr += rr.inc;
		D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		rr.dev->CreateUnorderedAccessView(rr.out, nullptr, &ud, h);
		rr_barrier(l, rr.prev_lit, C0, R, b, n);
		b[n] = {}; b[n].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; b[n++].UAV.pResource = rr.out; l->ResourceBarrier(n, b); n = 0;
		ID3D12DescriptorHeap *gheaps[] = { rr.heap }; l->SetDescriptorHeaps(1, gheaps); l->SetComputeRootSignature(rr.down_rs);
		const uint32_t gc[4] = { rr.w, rr.h, rr.ow, rr.oh }; l->SetComputeRoot32BitConstants(0, 4, gc, 0);
		D3D12_GPU_DESCRIPTOR_HANDLE gh = rr.heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += static_cast<UINT64>(base) * rr.inc; l->SetComputeRootDescriptorTable(1, gh);
		l->SetPipelineState(rr.pso_guard); l->Dispatch((rr.ow + 7) / 8, (rr.oh + 7) / 8, 1);
		rr_barrier(l, rr.prev_lit, R, C0, b, n); l->ResourceBarrier(n, b); n = 0;
		prof_tick(l, "guard");
	}
	bool nr_out = false;
	if (ok && !nr_pre && g_nr.load())
	{
		rr_barrier(l, rr.out, U, R, b, n); l->ResourceBarrier(n, b); n = 0;
		nr_out = neural(rr.out, rr.ow, rr.oh);
		rr_barrier(l, rr.out, R, U, b, n); l->ResourceBarrier(n, b); n = 0;
	}

	// 4. result into the resolve's target, states back
	rr_barrier(l, rr.out, U, ok ? D3D12_RESOURCE_STATE_COPY_SOURCE : C0, b, n);
	if (ok) rr_barrier(l, target, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST, b, n);
	for (auto *t : guides) rr_barrier(l, t, R, C0, b, n);
	rr_barrier(l, rr.giw, R, C0, b, n);
	const bool up = rr.ow != rr.w || rr.oh != rr.h;
	if (ok && up) rr_barrier(l, rr.prev_lit, C0, D3D12_RESOURCE_STATE_COPY_DEST, b, n);
	l->ResourceBarrier(n, b); n = 0;
	if (ok && !up)
	{
		if (nr_out) nr_runner::barrier(l, rr.nr.out, R, D3D12_RESOURCE_STATE_COPY_SOURCE);
		l->CopyResource(target, nr_out ? rr.nr.out : rr.out);   // (next frame's rays read the one without the neural rendering)
		if (nr_out) nr_runner::barrier(l, rr.nr.out, D3D12_RESOURCE_STATE_COPY_SOURCE, R);
		rr_barrier(l, rr.out, D3D12_RESOURCE_STATE_COPY_SOURCE, C0, b, n);
		rr_barrier(l, target, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET, b, n);
		l->ResourceBarrier(n, b); n = 0;
		std::swap(rr.out, rr.prev_lit);   // next frame's GI reads this picture as the lit image: same size, no copy needed
	}
	else if (ok)
	{
		// upscaling: RR's screen-size output waits in rr.out for FC6's upscale pass (rr_upscale_replace);
		// a render-size copy goes to the resolve's target and to next frame's GI
		const D3D12_RESOURCE_STATES CS = D3D12_RESOURCE_STATE_COPY_SOURCE, CD = D3D12_RESOURCE_STATE_COPY_DEST;
		rr_barrier(l, rr.out, CS, R, b, n);
		rr_barrier(l, rr.prev_lit, CD, U, b, n);
		l->ResourceBarrier(n, b); n = 0;
		const UINT base = k * SLOT_DESC + RR_DESC + GI_DESC;
		D3D12_CPU_DESCRIPTOR_HANDLE h = rr.heap->GetCPUDescriptorHandleForHeapStart(); h.ptr += static_cast<SIZE_T>(base) * rr.inc;
		D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
		sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1;
		sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; for (int i = 0; i < 2; ++i) { rr.dev->CreateShaderResourceView(rr.out, &sd, h); h.ptr += rr.inc; }
		D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT;
		rr.dev->CreateUnorderedAccessView(rr.prev_lit, nullptr, &ud, h);
		ID3D12DescriptorHeap *dheaps[] = { rr.heap };
		l->SetDescriptorHeaps(1, dheaps);
		l->SetComputeRootSignature(rr.down_rs);
		const uint32_t dc[4] = { rr.w, rr.h, rr.ow, rr.oh };
		l->SetComputeRoot32BitConstants(0, 4, dc, 0);
		D3D12_GPU_DESCRIPTOR_HANDLE gh = rr.heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += static_cast<UINT64>(base) * rr.inc;
		l->SetComputeRootDescriptorTable(1, gh);
		l->SetPipelineState(rr.pso_down);
		l->Dispatch((rr.w + 7) / 8, (rr.h + 7) / 8, 1);
		rr_barrier(l, rr.prev_lit, U, CS, b, n);
		if (nr_out) { rr_barrier(l, rr.out, R, CD, b, n); rr_barrier(l, rr.nr.out, R, CS, b, n); l->ResourceBarrier(n, b); n = 0; l->CopyResource(rr.out, rr.nr.out); rr_barrier(l, rr.out, CD, C0, b, n); rr_barrier(l, rr.nr.out, CS, R, b, n); }
		else rr_barrier(l, rr.out, R, C0, b, n);
		l->ResourceBarrier(n, b); n = 0;
		if (rr.full)
		{
			h.ptr += rr.inc;
			for (int i = 0; i < 2; ++i) { rr.dev->CreateShaderResourceView(rr.out, &sd, h); h.ptr += rr.inc; } rr.dev->CreateUnorderedAccessView(rr.full, nullptr, &ud, h);
			rr_barrier(l, rr.out, C0, R, b, n); rr_barrier(l, rr.full, C0, U, b, n); l->ResourceBarrier(n, b); n = 0;
			const uint32_t fc[4] = { rr.sw, rr.sh, rr.ow, rr.oh };
			l->SetDescriptorHeaps(1, dheaps); l->SetComputeRootSignature(rr.down_rs); l->SetComputeRoot32BitConstants(0, 4, fc, 0); gh.ptr += 3ull * rr.inc; l->SetComputeRootDescriptorTable(1, gh);
			l->SetPipelineState(rr.pso_resize); l->Dispatch((rr.sw + 7) / 8, (rr.sh + 7) / 8, 1);
			rr_barrier(l, rr.out, R, C0, b, n); rr_barrier(l, rr.full, U, C0, b, n); l->ResourceBarrier(n, b); n = 0;
			prof_tick(l, "resize");
		}
		l->CopyResource(target, rr.prev_lit);
		rr_barrier(l, rr.prev_lit, CS, C0, b, n);
		rr_barrier(l, target, CD, D3D12_RESOURCE_STATE_RENDER_TARGET, b, n);
		l->ResourceBarrier(n, b); n = 0;
		s->rr_up_pending = true;
	}
	if (nr_in && ok)   // the picture next frame's rays take their light from: without what the model did to it, or the two would feed each other
	{
		rr_barrier(l, rr.color_in, C0, R, b, n); rr_barrier(l, rr.prev_lit, C0, U, b, n); l->ResourceBarrier(n, b); n = 0;
		rr.nr.undo(l, frame, rr.color_in, rr.prev_lit, ns);
		rr_barrier(l, rr.color_in, R, C0, b, n); rr_barrier(l, rr.prev_lit, U, C0, b, n); l->ResourceBarrier(n, b); n = 0;
	}
	if (nr_in || nr_out) rr.nr.done(l);
	prof_tick(l, "upscaler");
	if (ok)
	{
		watch_facts w; w.frame = frame; w.dt = dt; w.jx = jx; w.jy = jy; w.reset = !prev_ok; w.gi = rr.gi_frame == frame; w.mask = mask != nullptr; w.gap = rr.prev_frame ? static_cast<int>(std::min<uint64_t>(frame - rr.prev_frame, 999)) : 0;
		w.slot = cam_seen.newest; w.held = cam_last.held; w.flags = c.flags[0]; w.depth = reinterpret_cast<uint64_t>(depth); w.color = s->rr_color; if (next) { w.step = rr.cut_rr.step; w.turn = rr.cut_rr.turn; }
		watch_run(rr.dev, l, rr.heap, k * SLOT_DESC + SLOT_DESC - WATCH_DESC, rr.inc, rr.w, rr.h, rr.color_in, rr.prev_lit, rr.mv, rr.uncov, w);
	}
	if (ok && gm && g_fx_on.load()) { fx_build(l, s, k, frame); prof_tick(l, "fire list"); }
	prof_end(l);
	if (water_now)
	{
		// ocean summary (sea level, pixel counts) to the readback ring; read back 3+ frames later
		rr_barrier(l, rr.wstats, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE, b, n);
		l->ResourceBarrier(n, b); n = 0;
		l->CopyBufferRegion(rr.wread, 64 * k, rr.wstats, 16384, 28);
		rr_barrier(l, rr.wstats, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, b, n);
		l->ResourceBarrier(n, b); n = 0;
		rr.wread_frame[k] = frame;
	}
	restore_state(cl, s);

	if (!ok) { ++rr.n_ngx; rr.last_err = err; return false; }
	if (!prev_ok) ++rr.n_reset;
	rr.prev_cam = cam; rr.prev_frame = frame; rr.lit_frame = frame;
	g_rr_eval_frame = frame;
	++rr.n_ok; ++rr.evals;
	if (rr.evals == 1)
		logf("[rr] First evaluation (%s): color %llx (state %x), target %llx, depth state %x, jitter %.3f %.3f px.", upscaler_name(rr.backend),
			static_cast<unsigned long long>(s->rr_color), static_cast<unsigned>(s->rr_color_state), static_cast<unsigned long long>(s->rt0),
			static_cast<unsigned>(dstate), jx, jy);
	return true;
}

// Upscaling: the first draw after RR in the same list is FC6's own upscale pass (render size -> screen, shader
// 32ad7173... in session 30): a full-screen triangle into one screen-size RGBA16F target. It's skipped and
// RR's screen-size output is copied into its target instead. Returns true when the draw should be skipped.
static bool rr_upscale_replace(command_list *cl, taa_cl *s, uint32_t vc, uint32_t ic, uint64_t ps_hash)
{
	s->rr_up_pending = false;
	std::lock_guard<std::mutex> lock(rr.m);
	if (!rr.ready || !rr.out) return false;
	ID3D12Resource *made = rr.full ? rr.full : rr.out;
	auto *rt = reinterpret_cast<ID3D12Resource *>(s->rt0);
	const D3D12_RESOURCE_DESC d = rt ? rt->GetDesc() : D3D12_RESOURCE_DESC{};
	const bool match = vc == 3 && ic == 1 && s->rt_count == 1 && s->dsv == 0 && rt && d.Width == rr.sw && d.Height == rr.sh &&
		d.SampleDesc.Count == 1 && (d.Format == DXGI_FORMAT_R16G16B16A16_FLOAT || d.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS);
	if (!match)
	{
		++rr.n_up_missed;
		if (!rr.up_logged) { rr.up_logged = true; logf("[rr] Upscaling: the draw after RR isn't FC6's upscale pass (%u vertices, %u targets, %llux%u): FC6 upscales RR's render-size result instead.", vc, s->rt_count, static_cast<unsigned long long>(d.Width), d.Height); }
		return false;
	}
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	D3D12_RESOURCE_BARRIER b[2]; UINT n = 0;
	rr_barrier(l, rt, D3D12_RESOURCE_STATE_RENDER_TARGET, D3D12_RESOURCE_STATE_COPY_DEST, b, n);
	rr_barrier(l, made, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_COPY_SOURCE, b, n);
	l->ResourceBarrier(n, b); n = 0;
	l->CopyResource(rt, made);
	rr_barrier(l, rt, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_RENDER_TARGET, b, n);
	rr_barrier(l, made, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_COMMON, b, n);
	l->ResourceBarrier(n, b); n = 0;
	++rr.n_up;
	if (!rr.up_logged) { rr.up_logged = true; logf("[rr] Upscaling: FC6's upscale pass (ps %016llx) replaced by RR's %ux%u output.", static_cast<unsigned long long>(ps_hash), rr.ow, rr.oh); }
	return true;
}

// The ReSTIR PT option's textures and reuse textures. False: use ReSTIR GI this frame.
static bool pt_ready(ID3D12GraphicsCommandList *l, uint64_t frame, float sigma)
{
	if (!rr.pt[0])
	{
		if (vram_tight(rr.w * 82.0 * rr.h / 1048576))
		{
			if (!rr.pt_short) { rr.pt_short = true; logf("[gi] ReSTIR PT: its textures don't fit into the video memory now (%u of %u MB): ReSTIR GI until they do.", g_vram_used.load(), g_vram_most.load()); }
			return false;
		}
		rr.pt_short = false;
		const D3D12_RESOURCE_STATES U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
		bool ok = true;
		for (int i = 0; i < 6; ++i) ok &= (rr.pt[i] = rr_texture(rr.w, rr.h, i == 5 ? DXGI_FORMAT_R16_FLOAT : i > 1 ? DXGI_FORMAT_R32G32_UINT : DXGI_FORMAT_R32G32B32A32_UINT, true, U)) != nullptr;
		if (!ok)
		{
			for (auto &t : rr.pt) release(t);
			g_gi_method = 0; logf("[gi] ReSTIR PT: not enough graphics memory for its textures. Back to ReSTIR GI."); return false;
		}
		logf("[gi] ReSTIR PT: textures made (%u MB).", static_cast<unsigned>(static_cast<uint64_t>(rr.w) * rr.h * 82 >> 20));
	}
	if (sigma != rr.reuse_want) { rr.reuse_want = sigma; rr.reuse_wait = 0; } else ++rr.reuse_wait;
	if (rr.reuse && (rr.reuse_sigma == sigma || rr.reuse_wait < 30)) return true;   // a slider being dragged: wait until it rests
	const auto make = [&](D3D12_HEAP_TYPE t, D3D12_RESOURCE_STATES st)
	{
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = t; D3D12_RESOURCE_DESC d = {}; ID3D12Resource *r = nullptr;
		d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = REUSE_BYTES; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1; d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		return SUCCEEDED(rr.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, st, nullptr, IID_PPV_ARGS(&r))) ? r : nullptr;
	};
	ID3D12Resource *up = make(D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ), *buf = make(D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON);
	void *p = nullptr;
	if (!up || !buf || FAILED(up->Map(0, nullptr, &p))) { release(up); release(buf); return rr.reuse != nullptr; }
	reuse_make(sigma, static_cast<uint8_t *>(p)); up->Unmap(0, nullptr);
	for (ID3D12Resource *o : { rr.reuse, rr.reuse_up }) if (o) rr.graveyard.push_back({ frame, o });
	rr.reuse = buf; rr.reuse_up = up; rr.reuse_sigma = sigma;
	D3D12_RESOURCE_BARRIER b[1]; UINT n = 0;
	l->CopyBufferRegion(buf, 0, up, 0, REUSE_BYTES);
	rr_barrier(l, buf, D3D12_RESOURCE_STATE_COPY_DEST, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, b, n);
	l->ResourceBarrier(n, b);
	return true;
}

// Before FC6's first DispatchRays of the frame (F10 on, RR on): the three ReSTIR GI passes, in FC6's list.
static void gi_on_rays(command_list *cl)
{
	const int gm = g_gi_mode.load(), wm = g_water_mode.load();
	const bool ao = g_ao_mode.load() != 0, fine = g_ao_fine.load() != 0;   // (small cracks: their rays are in rr_prep, they need this pass to find the scenes)
	const bool hy = g_refl_hybrid.load() != 0 && refl_mode_now() == 1;   // FC6's reflections go through refl_clean
	const bool sun_on = g_sun_shadow.load() != 0, lamp_on = g_lamp_shadow.load() != 0;
	if ((gm == 0 && wm == 0 && !hy && !ao && !fine && !sun_on && !lamp_on) || !rr_active()) return;
	taa_cl *s = taa_state(cl);
	if (!s) return;
	std::lock_guard<std::mutex> lock(rr.m);
	if (!rr.ready) return;
	auto *depth = reinterpret_cast<ID3D12Resource *>(g_tracked[0].load());
	D3D12_RESOURCE_STATES dstate = D3D12_RESOURCE_STATE_COMMON;
	bool dknown = false, bound = false;
	uint64_t frame, tlas = 0;
	{
		std::lock_guard<std::mutex> l2(g_mutex);
		frame = g_frame + 1;
		if (rr.gi_frame == frame) return;   // once per frame
		if (auto it = g_pending_states.find(reinterpret_cast<uint64_t>(cl)); it != g_pending_states.end() && (it->second.set & 1))
		{ dstate = to_d3d12(it->second.u[0]); dknown = true; }
		else if (g_tracked_known[0]) { dstate = g_tracked_state[0]; dknown = true; }
		// FC6's own TLAS binding for this dispatch, if it's one of the main TLAS builds; else the newest submitted
		for (const auto &bld : g_builds) if (s->tlas_va && bld.tlas_va == s->tlas_va && tlas_fresh(bld.frame, frame)) { tlas = s->tlas_va; bound = true; }
		if (!tlas && !g_builds.empty() && tlas_fresh(g_builds.back().frame, frame)) tlas = g_builds.back().tlas_va;
		if (!tlas) ++rr.n_gi_stale;
	}
	const DXGI_FORMAT dfmt = depth ? depth_srv_format(depth->GetDesc().Format) : DXGI_FORMAT_UNKNOWN;
	camera_slot cam;
	if (!tlas || !depth || !dknown || dfmt == DXGI_FORMAT_UNKNOWN || depth->GetDesc().Width != rr.w || !rr.gb[0] || !rr.gb[1] ||
		!get_camera(static_cast<float>(rr.w) / rr.h, g_older != 0, cam, 1))
	{ ++rr.n_gi_skip; return; }
	// res_ok: last frame's GI reservoirs exist; lit_ok: last frame's RR output (and its depth) exist
	// GI grid: a fraction of the render size (follows it); its history is dropped when the fraction changes
	const float gscale = std::min(1.0f, std::max(0.25f, g_gi_scale.load()));
	const UINT gw = std::max(1u, static_cast<UINT>(std::ceil(rr.w * gscale))), gh = std::max(1u, static_cast<UINT>(std::ceil(rr.h * gscale)));
	const bool pt = gm != 0 && g_gi_method.load() == 1 && pt_ready(reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native()), frame, g_gi_radius.load() * gscale * 0.5f);
	if (g_gi_method.load() != 1) for (auto &t : rr.pt) if (t) { rr.graveyard.push_back({ frame, t }); t = nullptr; }
	const bool prev_ok = rr.gi_res_frame != 0 && rr.gi_res_frame < frame && frame - rr.gi_res_frame <= 3 && rr.gi_res_frame == rr.gi_prev_frame && rr.gi_scale == gscale && rr.gi_pt == pt;
	const bool ao_free = false;   // (the GI's rays could measure the occlusion too, but they look at the screen's depth first: it has its own, in world space)
	// after a gap (FC6's textures were new) only if the rays and the picture stopped at the same frame: they share one camera
	const bool cam_ok = rr.gi_prev_frame != 0 && rr.gi_prev_frame < frame && frame - rr.gi_prev_frame <= 3;
	const bool lit_ok = rr.lit_frame != 0 && (rr.lit_frame + 1 == frame || (cam_ok && rr.lit_frame == rr.gi_prev_frame));

	const bool bright = gm && g_gi_bright.load() != 0 && lit_ok, fx_on = gm && g_fx_on.load() != 0;
	// FC6 is about to trace its sun shadows: its constants are in the table bound for them (sun_dir checks they are)
	bool sun_at = (sun_on || (wm && g_water_caus.load() > 0) || g_sunset.load() > 0 || g_sky_sun.load()) && s->tables[1][1] != 0;   // its direction
	if (sun_at)
	{
		std::shared_lock<std::shared_mutex> l3(g_pipe_mutex);
		if (g_ent_layouts.find(s->layout[1]) == g_ent_layouts.end()) { sun_at = false; ++rr.n_sun_unbound; }
	}
	const bool sun = sun_at && sun_on;
	const bool lamps_ok = rr.lamp_frame && rr.lamp_frame + 1 >= frame && rr.expo_frame && rr.expo_frame + 60 >= frame;   // FC6's list: this frame's, or the last one's
	const bool lsh = lamp_on && lamps_ok && g_entities.load() != 0, lgi = gm && g_lamp_gi.load() > 0 && lamps_ok;
	if (!gm && !wm && !hy && !ao && !fine && !sun && !lsh) return;

	const int rres = hy ? std::min(2, std::max(0, g_refl_res.load())) : 0;
	const UINT rw = rres ? rr.w : (rr.w + 1) / 2, rh = rres ? rr.h : (rr.h + 1) / 2;
	if (hy && rr.rhit->GetDesc().Width != rw)
		if (ID3D12Resource *t = rr_texture(rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT, true, D3D12_RESOURCE_STATE_UNORDERED_ACCESS))
		{
			if (ID3D12Resource *m = rr_texture(rw, rh, DXGI_FORMAT_R16G16B16A16_FLOAT, true, D3D12_RESOURCE_STATE_UNORDERED_ACCESS)) { rr.graveyard.push_back({ frame, rr.rmo }); rr.rmo = m; }
			rr.graveyard.push_back({ frame, rr.rhit }); rr.rhit = t; g_rhit_res = t; logf("[refl] Our reflection rays: %ux%u%s.", rw, rh, rres == 1 ? ", half of them each frame" : ""); }
	const bool rfull = rr.rhit->GetDesc().Width == rr.w && rr.rmo->GetDesc().Width == rr.w;

	const UINT k = static_cast<UINT>(frame % RR_RING);
	gi_constants c = {};
	memcpy(c.inv_view, cam.inv_view, 64); memcpy(c.inv_proj, cam.inv_proj, 64); memcpy(c.view_proj, cam.view_proj, 64);
	// last frame's camera: RR's record of it when RR ran last frame, else ours
	memcpy(c.prev_view_proj, lit_ok ? rr.prev_cam.view_proj : cam_ok ? rr.gi_prev_cam.view_proj : cam.view_proj, 64);
	if (!invert4(c.prev_view_proj, c.prev_inv)) memset(c.prev_inv, 0, 64);
	c.pt[0] = gi_light() ? 2.0f : 3.0f; c.pt[1] = 1 + g_night.load(); c.pt[2] = static_cast<float>((lsh ? 1 : 0) | (lgi ? 2 : 0) | (sun ? 4 : 0)); c.pt[3] = g_lamp_gi.load();
	memcpy(c.cam_pos, cam.pos, 12);
	c.size[0] = static_cast<float>(rr.w); c.size[1] = static_cast<float>(rr.h); c.size[2] = 1.0f / c.size[0]; c.size[3] = 1.0f / c.size[1];
	c.info[0] = static_cast<uint32_t>(frame); c.info[1] = pt ? 0 : rr.gi_parity; c.info[2] = (prev_ok && cam_ok ? 1u : 0u) | (lit_ok ? 2u : 0u) | (rfull ? static_cast<uint32_t>(rres ? rres : 2) << 2 : 0u);
	c.params[0] = g_gi_ray.load(); c.params[1] = g_gi_radius.load(); c.params[2] = g_gi_mcap.load(); c.params[3] = g_gi_cell.load();
	{
		static LARGE_INTEGER t0 = {};
		LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
		if (!t0.QuadPart) t0 = t;
		c.water[0] = static_cast<float>(std::fmod(static_cast<double>(t.QuadPart - t0.QuadPart) / f.QuadPart, 3600.0));
	}
	c.water[1] = g_water_rough.load(); c.water[2] = g_water_ray.load(); c.water[3] = g_sea_level.load();
	c.winfo[0] = static_cast<uint32_t>(wm); c.winfo[1] = g_sea_manual.load() ? 1u : 0u;
	{ const float wv = g_water_waves.load(); memcpy(&c.winfo[2], &wv, 4); }
	c.grid[0] = static_cast<float>(gw); c.grid[1] = static_cast<float>(gh); c.grid[2] = gscale; c.grid[3] = 1.0f / gscale;
	c.aop[0] = std::max(0.1f, g_ao_radius.load()); c.aop[1] = AO_RADIUS_GROW; c.aop[2] = static_cast<float>(g_ao_rays.load());
	c.aop[3] = static_cast<float>((g_player_body.load() && (g_ent_here.load() || !g_entities.load() || ent.dead) ? 1 : 0) | (g_gi_vis.load() ? 2 : 0) | (bright ? 4 : 0) |
		(fx_on && lit_ok && rr.fx_frame && rr.fx_frame + 1 == frame ? 8 : 0) | (hy && g_refl_fine.load() ? 128 : 0) | (g_leaves.load() ? 256 : 0) | (g_sky_sun.load() ? 512 : 0) | (fx_on ? 16 : 0) |
		(g_fog_rays.load() && lit_ok && rr.fog_frame[(frame + 1) & 1] + 1 == frame ? 32 : 0) | (g_fog_rays.load() && rr.n_sky > 2 ? 64 : 0));
	// Characters and moving things: the scene is built when FC6 submits this list (ent_on_execute), which then sets ento[3]
	ent_group eg;
	const bool ents = g_entities.load() != 0 && g_ent_hooked && ent_begin(rr.dev, frame, eg);
	for (int i = 0; i < 3; ++i) c.ento[i] = std::floor(cam.pos[i]);
	c.ento[3] = 0;
	memcpy(rr.cb_ptr + k * SLOT_CB + GI_CB_OFF, &c, sizeof(c));
	if (ents)
	{
		s->mark.flag = reinterpret_cast<float *>(rr.cb_ptr + k * SLOT_CB + GI_CB_OFF + offsetof(gi_constants, ento) + 12);
		ent_mark &m = s->mark;
		m.tlas = eg.tlas->GetGPUVirtualAddress(); m.pos = eg.pos; memcpy(m.origin, c.ento, 12);
		const camera_slot &pc = cam_ok ? rr.gi_prev_cam : cam;
		LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f);
		for (int i = 0; i < 3; ++i)
		{
			m.cam[i] = cam.pos[i]; m.pcam[i] = pc.pos[i];
			m.fwd[i] = -cam.inv_view[i * 4 + 2]; m.pfwd[i] = -pc.inv_view[i * 4 + 2]; m.right[i] = cam.inv_view[i * 4];
		}
		m.focal = std::sqrt(cam.view_proj[0] * cam.view_proj[0] + cam.view_proj[1] * cam.view_proj[1] + cam.view_proj[2] * cam.view_proj[2]);
		m.dt = cam_ok ? static_cast<float>(static_cast<double>(t.QuadPart - rr.gi_t.QuadPart) / f.QuadPart) : 0.0f; rr.gi_t = t;
		m.body = g_player_body.load() != 0; m.size = rr.w; m.cut = rr.cut_gi.next(cam_ok ? &rr.gi_prev_cam : nullptr, cam);
	}
	if (rr.eread_frame[k] + RR_RING <= frame && rr.eread_frame[k])
	{
		const uint32_t *e = rr.eread_ptr + k * 32;   // running totals, except the sun's direction
		for (int i = 0; i < 5; ++i) { rr.e_sum[i] += static_cast<uint32_t>(e[i] - rr.e_last[i]); rr.e_last[i] = e[i]; }
		for (int i = 0; i < 2; ++i) { rr.e_fp[i] += static_cast<uint32_t>(e[5 + i] - rr.e_fp_last[i]); rr.e_fp_last[i] = e[5 + i]; }
		rr.sun_dark += static_cast<uint32_t>(e[13] - rr.sun_dark_last); rr.sun_dark_last = e[13];
		rr.lamp_dark += static_cast<uint32_t>(e[14] - rr.lamp_dark_last); rr.lamp_dark_last = e[14]; memcpy(rr.lamp_head, e + 16, 24);
		rr.leaf_px += static_cast<uint32_t>(e[15] - rr.leaf_last); rr.leaf_last = e[15];
		if (e[12]) { ++rr.sun_valid; memcpy(rr.sun_dir, e + 8, 16); }
		++rr.e_frames;
	}
	const UINT base = k * SLOT_DESC + RR_DESC;
	{
		D3D12_CPU_DESCRIPTOR_HANDLE h = rr.heap->GetCPUDescriptorHandleForHeapStart();
		h.ptr += static_cast<SIZE_T>(base) * rr.inc;
		D3D12_SHADER_RESOURCE_VIEW_DESC sd = {};
		sd.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; sd.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; sd.Texture2D.MipLevels = 1;
		sd.Format = dfmt; rr.dev->CreateShaderResourceView(depth, &sd, h); h.ptr += rr.inc;                         // t1
		for (ID3D12Resource *t : { rr.gb[0], rr.gb[1], rr.prev_lit, rr.depth })                                      // t2..t5
		{ sd.Format = t->GetDesc().Format; rr.dev->CreateShaderResourceView(t, &sd, h); h.ptr += rr.inc; }
		D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		for (ID3D12Resource *t : { rr.res_a[0], rr.res_a[1], rr.res_b[0], rr.res_b[1], rr.geo[0], rr.geo[1], rr.tmp_a, rr.tmp_b, rr.gi, rr.water, rr.opaque })   // u1..u11
		{ ud.Format = t->GetDesc().Format; rr.dev->CreateUnorderedAccessView(t, nullptr, &ud, h); h.ptr += rr.inc; }
		rr_raw_uav(rr.wstats, h); h.ptr += rr.inc;   // u12
		ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; rr.dev->CreateUnorderedAccessView(rr.rhit, nullptr, &ud, h); h.ptr += rr.inc;   // u13
		rr_raw_uav(rr.rcal, h); h.ptr += rr.inc;   // u14
		ud.Format = DXGI_FORMAT_R8_UNORM; rr.dev->CreateUnorderedAccessView(rr.rmask, nullptr, &ud, h); h.ptr += rr.inc;   // u15
		ud.Format = DXGI_FORMAT_R16_FLOAT; rr.dev->CreateUnorderedAccessView(rr.ao, nullptr, &ud, h); h.ptr += rr.inc;   // u16
		ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; rr.dev->CreateUnorderedAccessView(rr.entmv, nullptr, &ud, h); h.ptr += rr.inc;   // u17
		rr_raw_uav(rr.estat, h); h.ptr += rr.inc;   // u18
		ud.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rr.dev->CreateUnorderedAccessView(rr.sun, nullptr, &ud, h); h.ptr += rr.inc;   // u19
		rr_raw_uav(rr.tiles, h); h.ptr += rr.inc;   // u20
		rr_raw_uav(rr.fx, h); h.ptr += rr.inc;   // u21
		for (int i = 0; i < 6; ++i)   // u22..u27: ReSTIR PT (empty when it's off)
		{ ud.Format = i == 5 ? DXGI_FORMAT_R16_FLOAT : i > 1 ? DXGI_FORMAT_R32G32_UINT : DXGI_FORMAT_R32G32B32A32_UINT; rr.dev->CreateUnorderedAccessView(rr.pt[i], nullptr, &ud, h); h.ptr += rr.inc; }
		const DXGI_FORMAT sfmt = stencil_srv_format(depth->GetDesc().Format);   // t10: FC6's stencil, or nothing (reads 0)
		sd.Format = sfmt != DXGI_FORMAT_UNKNOWN ? sfmt : DXGI_FORMAT_R32G32_UINT; sd.Texture2D.PlaneSlice = 1;
		rr.dev->CreateShaderResourceView(sfmt != DXGI_FORMAT_UNKNOWN ? depth : nullptr, &sd, h); h.ptr += rr.inc;
		ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; rr.dev->CreateUnorderedAccessView(rr.lampd, nullptr, &ud, h); h.ptr += rr.inc;   // u28
		rr_raw_uav(rr.lamps, h); h.ptr += rr.inc;   // u29
		ud.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; rr.dev->CreateUnorderedAccessView(rr.rmo, nullptr, &ud, h); h.ptr += rr.inc;   // u30
		ud.Format = DXGI_FORMAT_R16_FLOAT; rr.dev->CreateUnorderedAccessView(rr.caus, nullptr, &ud, h); h.ptr += rr.inc;   // u31
		sd.Texture2D.PlaneSlice = 0; sd.Format = DXGI_FORMAT_R32_FLOAT; rr.dev->CreateShaderResourceView(rr.wdepth, &sd, h); h.ptr += rr.inc;   // t11
		fog_srv(rr.fog[(frame + 1) & 1], h); h.ptr += rr.inc;   // t12: last frame's fog
		sd.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; rr.dev->CreateShaderResourceView(rr.skymap, &sd, h);   // t13
	}

	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	const D3D12_RESOURCE_STATES R = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, C0 = D3D12_RESOURCE_STATE_COMMON;
	const D3D12_RESOURCE_STATES dread = srv_state(dstate);
	D3D12_RESOURCE_BARRIER b[8]; UINT n = 0;
	rr_barrier(l, depth, dstate, dread, b, n);
	for (ID3D12Resource *t : { rr.gb[0], rr.gb[1], rr.prev_lit, rr.depth }) rr_barrier(l, t, C0, R, b, n);
	l->ResourceBarrier(n, b); n = 0;
	if (fx_on) fx_begin(l);
	if (sun_at)   // FC6's heap is still the bound one
	{
		const uint32_t wh[4] = { rr.w, rr.h, 0, 0 };
		l->SetComputeRootSignature(rr.sun_rs);
		l->SetComputeRoot32BitConstants(0, 4, wh, 0);
		l->SetComputeRootDescriptorTable(1, { s->tables[1][1] });
		l->SetComputeRootUnorderedAccessView(2, rr.estat->GetGPUVirtualAddress());
		l->SetPipelineState(rr.pso_sun[0]);
		l->Dispatch(1, 1, 1);
		D3D12_RESOURCE_BARRIER sb = {}; sb.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		l->ResourceBarrier(1, &sb);
	}
	ID3D12DescriptorHeap *heaps[] = { rr.heap };
	l->SetDescriptorHeaps(1, heaps);
	l->SetComputeRootSignature(rr.gi_rs);
	l->SetComputeRootConstantBufferView(0, rr.cb->GetGPUVirtualAddress() + k * SLOT_CB + GI_CB_OFF);
	l->SetComputeRootShaderResourceView(1, tlas);
	l->SetComputeRootUnorderedAccessView(2, rr.cache->GetGPUVirtualAddress());
	D3D12_GPU_DESCRIPTOR_HANDLE th = rr.heap->GetGPUDescriptorHandleForHeapStart(); th.ptr += static_cast<UINT64>(base) * rr.inc;
	l->SetComputeRootDescriptorTable(3, th);
	rr.wbind = { tlas, ents ? eg.tlas->GetGPUVirtualAddress() : tlas, ents ? eg.pos->GetGPUVirtualAddress() : rr.cb->GetGPUVirtualAddress(), ents ? eg.prev->GetGPUVirtualAddress() : rr.cb->GetGPUVirtualAddress(),
		pt ? rr.reuse->GetGPUVirtualAddress() : rr.cb->GetGPUVirtualAddress() };
	// without an entity scene: anything valid, the shaders don't read it (g_ento.w = 0)
	l->SetComputeRootShaderResourceView(4, ents ? eg.tlas->GetGPUVirtualAddress() : tlas);
	l->SetComputeRootShaderResourceView(5, ents ? eg.pos->GetGPUVirtualAddress() : rr.cb->GetGPUVirtualAddress());
	l->SetComputeRootShaderResourceView(6, ents ? eg.prev->GetGPUVirtualAddress() : rr.cb->GetGPUVirtualAddress());
	l->SetComputeRootShaderResourceView(7, pt ? rr.reuse->GetGPUVirtualAddress() : rr.cb->GetGPUVirtualAddress());
	D3D12_RESOURCE_BARRIER ub = {}; ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
	prof_begin(l, k, 0, frame);
	const UINT gx = (rr.w + 7) / 8, gy = (rr.h + 7) / 8;
	const auto run = [&](ID3D12PipelineState *p, UINT x, UINT y) { l->SetPipelineState(p); l->Dispatch(x, y, 1); };
	const auto wait = [&](const char *name) { l->ResourceBarrier(1, &ub); prof_tick(l, name); };
	// What doesn't read each other's results has no barrier in between, so the GPU can overlap it.
	if (ents) run(rr.pso_ent, gx, gy);       // which pixels show an entity, and how they moved
	if (wm) run(rr.pso_water[0], 1, 1);      // sea level from last frame's histogram
	if (ents || wm) wait("moving things");
	if (fine || ao || g_leaves.load() || (hy && g_refl_fine.load())) { run(rr.pso_detail, (rr.w / 2 + 8) / 8, (rr.h / 2 + 8) / 8); wait("detail map"); }
	const bool lamp_now = lsh && ents;
	if (sun || lamp_now)
	{
		run(rr.pso_sun[1], gx, gy); prof_tick(l, "sun and lamps");
		s->sun = 1; s->sun_mask = 0; if (sun) ++rr.n_sun;   // both go into FC6's shadow mask (sun_on_barrier)
		if (lamp_now) { rr.lampd_frame = frame; ++rr.n_lamps; }
	}
	if (hy) { run(rr.pso_refl, (rw + 7) / 8, (rh + 7) / 8); prof_tick(l, "reflections"); }          // hybrid reflections
	if (ao && !ao_free) { run(rr.pso_ao, gx, gy); prof_tick(l, "occlusion"); }
	if (bright) run(rr.pso_tiles[0], 64 * 36, 1);  // where last frame's image is bright: the GI aims some of its rays there
	if (sun || lamp_now || wm || hy || (ao && !ao_free) || bright) wait("bright tiles");
	if (bright) { run(rr.pso_tiles[1], 1, 1); l->ResourceBarrier(1, &ub); run(rr.pso_tiles[2], 64, 1); wait("bright sums"); }
	static const char *const gi_name[4] = { "GI rays", "GI history", "GI neighbours", "GI upscale" };
	if (pt)
	{
		const UINT x = (gw + 7) / 8, y = (gh + 7) / 8;
		run(rr.pso_pt[(gi_light() ? 1 : 0) | (ao_free ? 2 : 0)], x, y); wait("PT rays");
		run(rr.pso_pt[4], x, y); wait("PT history");
		run(rr.pso_pt[5], x, y); wait("PT to partners");
		run(rr.pso_pt[6], x, y); wait("PT combine");
		run(rr.pso_pt[7], (gw + 15) / 16, (gh + 15) / 16);   // reads what the upscale doesn't write: no barrier between them
		run(rr.pso_gi[3], gx, gy); wait("GI upscale");
	}
	else for (int i = 0; gm && i < 4; ++i)
	{
		if (i < 3) run(i == 0 ? rr.pso_first[(gi_light() ? 1 : 0) | (ao_free ? 2 : 0)] : rr.pso_gi[i], (gw + 7) / 8, (gh + 7) / 8);   // on the GI grid
		else run(rr.pso_gi[i], gx, gy);                             // upsample to the render size
		wait(gi_name[i]);
	}
	prof_end(l);
	if (ents || sun_at)
	{
		D3D12_RESOURCE_BARRIER eb[2]; UINT en = 0;
		rr_barrier(l, rr.estat, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE, eb, en); rr_barrier(l, rr.lamps, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE, eb, en);
		l->ResourceBarrier(en, eb); en = 0;
		l->CopyBufferRegion(rr.eread, k * 128, rr.estat, 0, 64); l->CopyBufferRegion(rr.eread, k * 128 + 64, rr.lamps, 0, 64);
		rr_barrier(l, rr.estat, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, eb, en); rr_barrier(l, rr.lamps, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, eb, en);
		l->ResourceBarrier(en, eb);
		rr.eread_frame[k] = frame;
	}
	rr_barrier(l, depth, dread, dstate, b, n);
	for (ID3D12Resource *t : { rr.gb[0], rr.gb[1], rr.prev_lit, rr.depth }) rr_barrier(l, t, R, C0, b, n);
	l->ResourceBarrier(n, b); n = 0;
	restore_state(cl, s);

	rr.gi_prev_cam = cam; rr.gi_prev_frame = frame; rr.gi_frame = frame;
	if (ents) rr.ent_frame = frame;
	if (hy)
	{
		g_rhit_frame = frame; ++rr.n_refl;
		if (!rr.refl_logged) { rr.refl_logged = true; logf("[refl] First hybrid reflection pass: %ux%u, last frame's image %s.", rw, rh, lit_ok ? "available" : "not yet available"); }
	}
	if (wm)
	{
		rr.water_frame = frame; ++rr.n_water;
		if (!rr.water_logged) { rr.water_logged = true; logf("[water] First ocean pass: TLAS va=%llx, looking for the sea level.", static_cast<unsigned long long>(tlas)); }
	}
	if (ao)
	{
		rr.ao_frame = frame;
		if (!rr.ao_logged) { rr.ao_logged = true; logf("[ao] First occlusion pass: %ux%u, radius %.1f m, %d ray(s) per pixel.", rr.w, rr.h, g_ao_radius.load(), g_ao_rays.load()); }
	}
	if (!gm) return;
	rr.gi_res_frame = frame; rr.gi_parity ^= 1; rr.gi_scale = gscale; rr.gi_pt = pt;
	++rr.n_gi; if (bound) ++rr.n_gi_bound;
	if (!rr.gi_logged)
	{
		rr.gi_logged = true;
		logf("[gi] First GI frame (%s): TLAS va=%llx (%s), depth state %x, history %s.", pt ? "ReSTIR PT Enhanced" : "ReSTIR GI", static_cast<unsigned long long>(tlas),
			bound ? "FC6's binding for its ray dispatch" : "newest main TLAS build", static_cast<unsigned>(dstate), prev_ok ? "yes" : "no");
	}
}

// After our sun rays: FC6 puts its shadow mask together (the render-size RGBA8 texture it writes next), then moves it to
// shader-read for its lighting. Right before that, our shadows go in.
static void sun_on_barrier(command_list *cl, taa_cl *s, uint64_t res, const resource_desc &d, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to)
{
	const uint32_t W = D3D12_RESOURCE_STATE_UNORDERED_ACCESS | D3D12_RESOURCE_STATE_RENDER_TARGET;
	if (!((from | to) & W) || d.type != resource_type::texture_2d || d.texture.width != taa_size_w() || d.texture.height != taa_size_h() ||
		(d.texture.format != format::r8g8b8a8_unorm && d.texture.format != format::r8g8b8a8_typeless)) return;
	if (to & W) { if (!s->sun_mask) s->sun_mask = res; return; }
	if (res != s->sun_mask || !(to & (D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE))) return;
	s->sun = 0;
	auto *mask = reinterpret_cast<ID3D12Resource *>(res);
	if (!(mask->GetDesc().Flags & D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS)) return;
	std::lock_guard<std::mutex> lock(rr.m);
	if (!rr.ready || !rr.sun || rr.w != d.texture.width || rr.h != d.texture.height) return;
	const UINT at = static_cast<UINT>(rr.gi_frame % RR_RING) * SLOT_DESC + RR_DESC + GI_DESC + DOWN_DESC;
	D3D12_CPU_DESCRIPTOR_HANDLE h = rr.heap->GetCPUDescriptorHandleForHeapStart(); h.ptr += static_cast<SIZE_T>(at) * rr.inc;
	D3D12_GPU_DESCRIPTOR_HANDLE gh = rr.heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += static_cast<UINT64>(at) * rr.inc;
	D3D12_UNORDERED_ACCESS_VIEW_DESC ud = {}; ud.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
	ud.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rr.dev->CreateUnorderedAccessView(mask, nullptr, &ud, h); h.ptr += rr.inc;
	ud.Format = DXGI_FORMAT_R8G8B8A8_UNORM; rr.dev->CreateUnorderedAccessView(rr.sun, nullptr, &ud, h);
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	D3D12_RESOURCE_BARRIER b[2]; UINT n = 0;
	rr_barrier(l, mask, from, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, b, n);
	b[n] = {}; b[n++].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
	l->ResourceBarrier(n, b); n = 0;
	l->SetDescriptorHeaps(1, &rr.heap);
	l->SetComputeRootSignature(rr.sun_rs);
	const uint32_t wh[4] = { rr.w, rr.h, 0, 0 };
	l->SetComputeRoot32BitConstants(0, 4, wh, 0);
	l->SetComputeRootUnorderedAccessView(2, rr.estat->GetGPUVirtualAddress());
	l->SetComputeRootDescriptorTable(3, gh);
	l->SetPipelineState(rr.pso_sun[2]);
	l->Dispatch((rr.w + 7) / 8, (rr.h + 7) / 8, 1);
	b[n] = {}; b[n++].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
	rr_barrier(l, mask, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, from, b, n);
	l->ResourceBarrier(n, b);
	restore_state(cl, s);
	++rr.n_sun_applied;
	if (!rr.sun_logged) { rr.sun_logged = true; logf("[sun] First pass: our shadows go into FC6's shadow mask %llx (%ux%u).", static_cast<unsigned long long>(res), rr.w, rr.h); }
}

// FC6 is about to lay its fog over the picture (i = 0), or to light its probes with its sky (i = 1): what it uses there is bound, work it out for our rays.
static void fog_on_dispatch(command_list *cl, taa_cl *s, int i, uint32_t x, uint32_t y, uint32_t z)
{
	if (!g_fog_rays.load() || (i == 0 ? x < 32 || y < 16 || z != 1 : x != 16 || y != 16 || z != 1)) return;   // the main view; the sky's 128 x 128 probe map
	std::lock_guard<std::mutex> lock(rr.m);
	if (!rr.ready || !rr.fogbuf) return;
	uint64_t frame; { std::lock_guard<std::mutex> l2(g_mutex); frame = g_frame + 1; }
	uint64_t &last = i ? rr.sky_frame : rr.fog_frame[frame & 1];
	if (last == frame || (i && rr.n_sky > 8 && last + 4 > frame) || (i && !rr.n_fog)) return;   // the sky changes slowly: every 4th frame
	last = frame;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	l->SetComputeRootSignature(rr.fog_rs);
	l->SetComputeRootDescriptorTable(0, { s->tables[1][1] }); l->SetComputeRootDescriptorTable(1, { s->tables[1][2] });
	l->SetComputeRootUnorderedAccessView(2, rr.fogbuf->GetGPUVirtualAddress());
	l->SetPipelineState(rr.pso_fog[i]);
	if (i) l->Dispatch(8, 8, 1); else l->Dispatch(FOG_W / 8, FOG_H / 8, FOG_D / 4);
	ID3D12Resource *t = i ? rr.skymap : rr.fog[frame & 1];
	const D3D12_RESOURCE_STATES SR = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE;
	D3D12_RESOURCE_BARRIER b[2]; UINT n = 0;
	rr_barrier(l, rr.fogbuf, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COPY_SOURCE, b, n); rr_barrier(l, t, SR, D3D12_RESOURCE_STATE_COPY_DEST, b, n);
	l->ResourceBarrier(n, b); n = 0;
	D3D12_TEXTURE_COPY_LOCATION to = {}, from = {};
	to.pResource = t; to.Type = D3D12_TEXTURE_COPY_TYPE_SUBRESOURCE_INDEX;
	from.pResource = rr.fogbuf; from.Type = D3D12_TEXTURE_COPY_TYPE_PLACED_FOOTPRINT; from.PlacedFootprint.Offset = i ? FOG_SKY_AT : 0;
	from.PlacedFootprint.Footprint = { DXGI_FORMAT_R16G16B16A16_FLOAT, i ? 64u : FOG_W, i ? 64u : FOG_H, i ? 1u : FOG_D, (i ? 64u : FOG_W) * 8 };
	l->CopyTextureRegion(&to, 0, 0, 0, &from, nullptr);
	rr_barrier(l, rr.fogbuf, D3D12_RESOURCE_STATE_COPY_SOURCE, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, b, n); rr_barrier(l, t, D3D12_RESOURCE_STATE_COPY_DEST, SR, b, n);
	l->ResourceBarrier(n, b);
	restore_state(cl, s);
	++(i ? rr.n_sky : rr.n_fog);
	if (!rr.fog_logged && rr.n_fog && rr.n_sky) { rr.fog_logged = true; logf("[fog] FC6's fog and its sky with the clouds found: our rays go through them."); }
}

// FC6 is about to use its list of lamps (sorting them into depth slices), or the exposure (drawing its fog): its heap and
// tables are bound, take a copy. Once per frame: the main view comes first.
static void lamps_on_dispatch(command_list *cl, uint32_t x, uint32_t y, uint32_t z)
{
	if ((!g_lamp_pipe[0][0].load(std::memory_order_relaxed) && !g_lamp_pipe[2][0].load(std::memory_order_relaxed)) || !rr_active()) return;
	taa_cl *s = taa_state(cl);
	if (!s || !s->cs) return;
	const int i = lamp_pipe_of(s->cs);
	if (i >= 2) { if (s->tables[1][1] && s->tables[1][2]) fog_on_dispatch(cl, s, i - 2, x, y, z); return; }
	if (i < 0 || !s->tables[1][1] || !s->tables[1][2] || (i == 0 && (x != 128 || y != 1 || z != 1)) || (i == 0 && !g_lamp_shadow.load() && g_lamp_gi.load() <= 0)) return;
	std::lock_guard<std::mutex> lock(rr.m);
	if (!rr.ready || !rr.lamps) return;
	uint64_t frame; { std::lock_guard<std::mutex> l2(g_mutex); frame = g_frame + 1; }
	uint64_t &last = i ? rr.expo_frame : rr.lamp_frame;
	if (last == frame) return;
	last = frame;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	const uint32_t args[4] = { static_cast<uint32_t>(frame), 0, 0, 0 };
	l->SetComputeRootSignature(rr.lamp_rs);
	l->SetComputeRoot32BitConstants(0, 4, args, 0);
	l->SetComputeRootDescriptorTable(1, { s->tables[1][1] }); l->SetComputeRootDescriptorTable(2, { s->tables[1][2] });
	l->SetComputeRootUnorderedAccessView(3, rr.lamps->GetGPUVirtualAddress());
	l->SetPipelineState(rr.pso_lamps[i]);
	l->Dispatch(1, 1, 1);
	D3D12_RESOURCE_BARRIER ub = {}; ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; ub.UAV.pResource = rr.lamps;
	l->ResourceBarrier(1, &ub);
	restore_state(cl, s);
	if (!rr.lamps_logged && rr.lamp_frame && rr.expo_frame) { rr.lamps_logged = true; logf("[lamps] FC6's list of lamps and its exposure found."); }
}

static void rr_report()
{
	ent_report();
	std::lock_guard<std::mutex> lock(rr.m);
	watch_report();
	if (prof.frames)
	{
		std::string t; double all = 0; char x[96];
		for (const auto &e : prof.sum) { const double v = e.second / prof.frames; all += v; snprintf(x, sizeof(x), " | %s %.2f", e.first, v); t += x; }
		logf("[gpu] ms per frame: %.2f together%s", all, t.c_str());
		prof.frames = 0; for (auto &e : prof.sum) e.second = 0;
	}
	if (rr.n_sun || rr.n_sun_unbound)
	{
		logf("[sun] lately: traced %u frames, put into FC6's mask %u times, no constants %u | sun found in %llu frames, direction to it (%.3f %.3f %.3f), radius %.4f | %.0f pixels darkened per frame",
			rr.n_sun, rr.n_sun_applied, rr.n_sun_unbound, static_cast<unsigned long long>(rr.sun_valid), rr.sun_dir[0], rr.sun_dir[1], rr.sun_dir[2], rr.sun_dir[3],
			rr.sun_dark / std::max<double>(1.0, rr.n_sun_applied));
		rr.n_sun = rr.n_sun_applied = rr.n_sun_unbound = 0; rr.sun_dark = rr.sun_valid = 0;
	}
	if (g_fog_rays.load() && rr.n_ok) { logf("[fog] lately: FC6's fog taken in %u frames, sky map %u in all%s", rr.n_fog - rr.n_fog_said, rr.n_sky, rr.n_fog ? "" : " (not found: rays as without fog)"); rr.n_fog_said = rr.n_fog; }
	if (rr.lamp_frame && !rr.expo_frame) logf("[lamps] FC6's exposure not found: no lamp shadows or lamp light.");
	if (rr.lamp_frame)
	{
		float ex, pw; memcpy(&ex, &rr.lamp_head[1], 4); memcpy(&pw, &rr.lamp_head[3], 4);
		logf("[lamps] lately: %u lamps in FC6's list (%u with a shadow of FC6's), exposure %.4g, power %.4g | shadows traced in %u frames, %.0f pixels per frame where someone stands in the light", rr.lamp_head[0], rr.lamp_head[5], ex, pw,
			rr.n_lamps, rr.lamp_dark / std::max<double>(1.0, rr.n_lamps));
		rr.n_lamps = 0; rr.lamp_dark = 0;
	}
	if (fx.n_draws.load() + fx.n_wait.load() + fx.n_late.load() + rr.n_fx)
		logf("[fx] lately: %u effect draws followed (%u of them GPU particles), %u not ready yet, %u before the picture was known | pipelines: %u, made %u, failed %u | frames as light sources %u (picture lost %u): up to %u glowing spots, power %.4g, picture brightness %.4g",
			fx.n_draws.exchange(0), fx.n_indirect.exchange(0), fx.n_wait.exchange(0), fx.n_late.exchange(0), fx.n_pipes.load(), fx.n_ready.load(), fx.n_failed.load(),
			rr.n_fx, rr.n_fx_lost, rr.fx_spots, rr.fx_power, rr.fx_mean);
	rr.n_fx = rr.n_fx_lost = rr.fx_spots = 0;
	if (rr.e_fp[0])
		logf("[entities] Near pixels that don't match: %.0f looked at per frame, the shape is at %.3f x their distance", rr.e_fp[0] / std::max<double>(1.0, static_cast<double>(rr.e_frames)), rr.e_fp[1] / 256.0 / rr.e_fp[0]);
	rr.e_fp[0] = rr.e_fp[1] = 0;
	if (rr.leaf_px) logf("[leaves] Grass and leaves written into the detail map: %.0f pixels per frame, traced: %s", rr.leaf_px / std::max<double>(1.0, static_cast<double>(rr.e_frames)), g_leaves.load() ? "yes" : "no");
	rr.leaf_px = 0;
	if (rr.n_over) logf("[fx] Smoke and fire in front of surfaces taken into account in %u frames", rr.n_over);
	rr.n_over = 0;
	if (rr.e_sum[0] || rr.e_sum[1] || rr.e_sum[4])
	{
		// the proof that the skinned shapes sit where FC6 draws them: character pixels whose depth they match
		logf("[entities] Match with the picture: %.1f%% of character pixels, %.1f%% of those within 1.5 m (arms, weapon); other moving things: %.0f px per frame",
			rr.e_sum[0] ? 100.0 * rr.e_sum[1] / rr.e_sum[0] : 0.0, rr.e_sum[2] ? 100.0 * rr.e_sum[3] / rr.e_sum[2] : 0.0, rr.e_sum[4] * (rr.e_fast ? 16.0 : 1.0) / std::max<double>(1.0, static_cast<double>(rr.e_frames)));
		memset(rr.e_sum, 0, sizeof(rr.e_sum)); rr.e_frames = 0;
	}
	if (rr.mood) logf("[light] Exposure %.4g, light from %.2f high: night %.2f (blue taken out %.0f%%), low sun %.2f (orange taken out %.0f%%)", rr.mood_e, rr.sun_dir[2], rr.dark, 80 * rr.dark * (1 - g_night.load()), rr.low_sun, 80 * rr.low_sun * g_sunset.load());
	if (g_taa_mode.load() == 4 || rr.n_ok)
		logf("[rr] lately (%s): evaluated %u (history reset %u, %u of them camera cuts, %u at the water's surface) | fell back to FC6's TAA: two views %u, not ready %u, no colour %u, size %u, no depth %u, no G-buffer copy %u, no camera %u, error %u (last 0x%08x)", upscaler_name(rr.backend),
			rr.n_ok, rr.n_reset, rr.n_cut, rr.n_dive, rr.n_views, rr.n_not_ready, rr.n_no_color, rr.n_size, rr.n_no_depth, rr.n_gb, rr.n_no_cam, rr.n_ngx, static_cast<unsigned>(rr.last_err));
	rr.n_views = 0;
	if (g_taa_mode.load() == 4 || rr.n_pmask)
	{
		logf("[rr] particle mask (rain, particles) given to RR in %u of %u evaluations%s", rr.n_pmask, rr.n_ok, g_rr_pmask_on.load() ? "" : " (off in settings)");
		rr.n_pmask = 0;
	}
	if (rr.ow != rr.w || rr.n_up || rr.n_up_missed)
	{
		logf("[rr] upscaling %ux%u -> %ux%u (%s): FC6's upscale pass replaced %u times, not found after RR %u", rr.w, rr.h, rr.ow, rr.oh, rr.quality, rr.n_up, rr.n_up_missed);
		rr.n_up = rr.n_up_missed = 0;
	}
	if (rr.n_nrd || rr.n_ao || rr.n_nrd_bad)
	{
		logf("[nrd] lately: GI denoised %u times (%s), occlusion %u times, did not run %u", rr.n_nrd, rr.rreg.signals ? "Ray Regeneration" : denoiser_name(rr.nrd_gi.denoiser), rr.n_ao, rr.n_nrd_bad);
		rr.n_nrd = rr.n_ao = rr.n_nrd_bad = 0;
	}
	if (g_gi_mode.load() != 0 || rr.n_gi)
		logf("[gi] lately: traced %u frames at %.0f%% of %ux%u (TLAS from FC6's ray dispatch %u, from the last build %u), skipped %u (%u with no TLAS built in the last %u frames)",
			rr.n_gi, rr.gi_scale * 100.0f, rr.w, rr.h, rr.n_gi_bound, rr.n_gi - rr.n_gi_bound, rr.n_gi_skip, rr.n_gi_stale, static_cast<unsigned>(TLAS_MAX_AGE));
	if (g_water_mode.load() != 0 || rr.n_water)
	{
		water_readback(g_present_count.load());
		if (g_wstat.frame == 0) logf("[water] lately: traced %u frames, no readback yet", rr.n_water);
		else
			logf("[water] last frame: %u water pixels in FC6's stencil (bit 5), %u shoreline samples (peak %u, needs 150)",
				g_wstat.over, g_wstat.cand, g_wstat.peak);
		if (g_wstat.frame == 0) {}
		else if (!g_wstat.valid)
			logf("[water] lately: traced %u frames, sea level not found yet", rr.n_water);
		else
			logf("[water] lately: traced %u frames, sea level %.2f m (%s), ray-traced water pixels %u", rr.n_water, g_wstat.level,
				g_sea_manual.load() ? "set by hand" : "detected", g_wstat.pixels);
	}
	if (rr.n_swap) logf("[rr] lately: FC6 made its screen textures anew %u times at the same size: nothing had to be rebuilt", rr.n_swap); rr.n_swap = 0;
	if (rr.n_nr) logf("[nr] lately: neural rendering in %u frames", rr.n_nr); rr.n_nr = 0;
	PROCESS_MEMORY_COUNTERS_EX pmc = {}; K32GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pmc), sizeof(pmc));
	if (g_vram_most) logf("[gpu] video memory: %u of %u MB | RAM: the game and the mod %u MB, waiting to be freed %u things", g_vram_used.load(), g_vram_most.load(), static_cast<unsigned>(pmc.PrivateUsage >> 20), static_cast<unsigned>(rr.graveyard.size()));
	if (rr.n_water) logf("[water] FC6's water drawn again for its shape: in %u frames (%u draws), %u pipelines found, %u ready, %u failed, waited for %u draws, %u draws of other sizes or marks",
		rr.n_wshape, ws.n_draws.exchange(0), ws.n_pipes.load(), ws.n_ready.load(), ws.n_failed.load(), ws.n_wait.exchange(0), ws.n_other.exchange(0));
	rr.n_water = rr.n_wshape = 0;
	rr.n_gi = rr.n_gi_bound = rr.n_gi_skip = rr.n_gi_stale = 0;
	rr.n_cut = rr.n_dive = 0; rr.n_ok = rr.n_reset = rr.n_not_ready = rr.n_no_color = rr.n_size = rr.n_no_depth = rr.n_gb = rr.n_no_cam = rr.n_ngx = 0;
}

// The game's swap chain is made anew (fullscreen switch, resolution change). All its screen textures are made anew at the new size, often a
// much larger one (1920x1080 to 5120x2160 is 5.3 times the pixels), while it is in a menu where ours aren't used. Ours for the old size, and
// the set kept for the other render size, are given back at the next frame (the game waited for its last frames before resizing), and made
// at the new size when there is a 3D scene again. Keeping them made the switch run out of video memory: the game froze.
static void rr_on_resize()
{
	std::lock_guard<std::mutex> lock(rr.m);
	const bool had = rr.ready || g_parked.used;
	rr_drop_parked(0);
	if (rr.ready) rr_retire(0);
	if (had) logf("[rr] The game's window changed (fullscreen or resolution): our textures for the old size are given back; new ones come with the next 3D scene.");
}

static void rr_shutdown()
{
	std::lock_guard<std::mutex> lock(rr.m);
	g_rr_ready = false; rr.ready = false;
	if (rr.fence && rr.fval && rr.fence->GetCompletedValue() < rr.fval) { rr.fence->SetEventOnCompletion(rr.fval, rr.evt); WaitForSingleObject(rr.evt, 2000); }
	if (rr.handle) { NVSDK_NGX_D3D12_ReleaseFeature(rr.handle); rr.handle = nullptr; }
	nr_retire(0); for (auto &e : rr.old_nr) { if (e.second.first) NVSDK_NGX_D3D12_ReleaseFeature(e.second.first); if (e.second.second) NVSDK_NGX_D3D12_DestroyParameters(e.second.second); } rr.old_nr.clear(); rr.nr.destroy();
	for (auto &e : rr.old_handles) NVSDK_NGX_D3D12_ReleaseFeature(e.second);
	rr.old_handles.clear();
	for (auto &e : rr.old_fsr) rr.fsr.destroy(e.second);
	rr.old_fsr.clear();
	if (rr.fsr.ctx) { rr.fsr.destroy(rr.fsr.ctx); rr.fsr.ctx = nullptr; }
	rr.nrd_gi.retire([](IUnknown *p) { p->Release(); }); rr.nrd_ao.retire([](IUnknown *p) { p->Release(); });
	rr.rreg.retire([](IUnknown *p) { p->Release(); }, [](ffxContext c) { rr.fsr.destroy(c); });
	rr.light.destroy();
	if (rr.params) { NVSDK_NGX_D3D12_DestroyParameters(rr.params); rr.params = nullptr; }
	if (rr.ngx && rr.dev) { NVSDK_NGX_D3D12_Shutdown1(rr.dev); rr.ngx = false; }
	for (ID3D12Resource **t : RR_ALL_RESOURCES) release(*t);
	rr_drop_parked(0);
	for (auto &e : rr.graveyard) e.second->Release();
	rr.graveyard.clear();
	if (rr.cb && rr.cb_ptr) { rr.cb->Unmap(0, nullptr); rr.cb_ptr = nullptr; }
	release(rr.cb); release(rr.list); release(rr.alloc); release(rr.fence); release(rr.heap); release(rr.pso); release(rr.rs); release(rr.dev);
	for (auto &p : rr.pso_gi) release(p);
	for (auto &p : rr.pso_first) release(p);
	for (auto &p : rr.pso_pt) release(p);
	for (auto &t : rr.pt) release(t);
	release(rr.reuse); release(rr.reuse_up); rr.reuse_sigma = 0;
	release(rr.pso_plain); release(rr.pso_meter);
	 watch_release(); release(rr.pso_down); release(rr.pso_resize); release(rr.pso_guard); release(rr.down_rs);
	for (auto &p : rr.pso_water) release(p);
	release(rr.pso_refl); release(rr.pso_ao); release(rr.pso_detail); release(rr.pso_ent);
	for (auto &p : rr.pso_sun) release(p);
	for (auto &p : rr.pso_tiles) release(p);
	for (auto &p : rr.pso_fx) release(p);
	release(rr.fog_rs); for (auto &p : rr.pso_fog) release(p); release(rr.fogbuf); release(rr.fog[0]); release(rr.fog[1]); release(rr.skymap); rr.fog_frame[0] = rr.fog_frame[1] = rr.sky_frame = 0; rr.n_sky = 0;
	release(rr.sun_rs); release(rr.fx_rs); release(rr.lamp_rs); for (auto &p : rr.pso_lamps) release(p); release(rr.lamps); rr.lamp_frame = rr.expo_frame = rr.lampd_frame = 0;
	if (prof.read && prof.ptr) prof.read->Unmap(0, nullptr);
	release(prof.read); release(prof.heap); prof.ptr = nullptr; prof.dead = false; prof.sum.clear(); memset(prof.frame, 0, sizeof(prof.frame)); memset(prof.name, 0, sizeof(prof.name));
	if (rr.fxread && rr.fxread_ptr) { rr.fxread->Unmap(0, nullptr); rr.fxread_ptr = nullptr; }
	release(rr.fxread); memset(rr.fxread_frame, 0, sizeof(rr.fxread_frame));
	if (rr.eread && rr.eread_ptr) { rr.eread->Unmap(0, nullptr); rr.eread_ptr = nullptr; }
	release(rr.eread); release(rr.estat); memset(rr.eread_frame, 0, sizeof(rr.eread_frame));
	if (rr.wread && rr.wread_ptr) { rr.wread->Unmap(0, nullptr); rr.wread_ptr = nullptr; }
	release(rr.wread); release(rr.wstats);
	release(rr.gi_rs);
	if (rr.evt) { CloseHandle(rr.evt); rr.evt = nullptr; }
	rr.w = rr.h = 0;
}
