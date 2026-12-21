// The world for rays. Collects the game's own draws, copies each mesh once, builds hardware acceleration structures and one scene per frame.
//   record:  every draw of the G-buffer passes -> which mesh, where in the constants its world matrix lies, which texture cuts it out
//   submit:  just before the game's list goes to the card, a list of ours: copy the matrices, copy and build new meshes, pose characters, build the scene
//   later:   the matrices come back to the processor; what stays in place is remembered and kept in the scene when the game stops drawing it
// Nothing the game has deleted is touched: copies are only made from buffers the very list being sent draws from.
#pragma once
#include "rt_build.hpp"
#include "gpu.hpp"
#include "omm_vk.hpp"
#include "spirv_scan.hpp"
#include <cmath>
#include <deque>
#include <memory>

static constexpr uint32_t MAX_REC = 32768, MAX_IM = 4096, MAX_PLANTS = 65536, MAX_INST = MAX_REC + MAX_PLANTS, PLANT_TABLE = 262144, PLANT_IN = 16384 + MAX_IM * 16, MAX_DRAWS = 16384, MAX_SLOT = 65536, PACKS = 512, DRAW_BYTES = 96, REC = 128, CAM_BYTES = 4096, ROWS_BYTES = 4u << 20;
static constexpr uint64_t SCRATCH = 64ull << 20, DYN_V = 32ull << 20, DYN_AS = 96ull << 20;

// ---- pipelines ----
struct pfacts { shader_facts vs, ps; elem pos{}, uv{}, joint{}, weight{}; bool has_ps = false, has_pos = false, has_uv = false, has_skin = false, list = true, terrain = false; };
static std::shared_mutex g_pf_m;
static std::unordered_map<uint64_t, std::unique_ptr<pfacts>> g_pf;

// ---- draws ----
enum pass_kind { K_NONE, K_MAIN, K_PROBE, K_AMBIENT, K_MOTION, K_OTHER, K_EFFECT, K_SHADOW };
struct mesh_key
{
	uint64_t vb, ib, va, vb_off, ib_off, va_off;      // unique numbers of the buffers, not handles: those are used again
	uint32_t first, count, stride, pos, uv, va_stride, joint, weight; int32_t voff;
	uint8_t isize, pfmt, uvfmt, jfmt, wfmt, uv_ok, skinned, pad; uint32_t pad2;
	bool operator==(const mesh_key &o) const { return !memcmp(this, &o, sizeof(*this)); }
};
static_assert(sizeof(mesh_key) == 96);
struct mesh_hash
{
	size_t operator()(const mesh_key &k) const
	{
		uint64_t w[sizeof(k) / 8], h = 1469598103934665603ull; memcpy(w, &k, sizeof(k));
		for (const uint64_t x : w) { h = (h ^ x) * 1099511628211ull; h ^= h >> 29; }
		return h;
	}
};
struct sdraw { uint64_t args = 0, args_off = 0, list = 0, list_off = 0, things = 0, things_off = 0; mesh_key key; uint64_t vb, ib, va, cb, cb_off, rows, rows_off, view; int o_world, o_flags, o_skin, o_offset; uint8_t kind; };

static constexpr uint32_t GLOW_BYTES = 4096 + 208 * 256 * 32;      // the list of glowing effects, behind the light store (shaders/glow.hlsli)
struct __declspec(uuid("a1b6b0de-52c3-4c5c-8a53-0d6a4b1f7e21")) scene_cl
{
	std::atomic<bool> primary{ false };            // was sent to a queue once: not a list that runs inside another's pass
	int kind = K_NONE; uint32_t w = 0, h = 0; uint64_t rt[3] = {}, rtv[3] = {};
	const pfacts *pf = nullptr; uint64_t ib = 0, ib_off = 0; uint32_t ib_size = 0; uint64_t vb[16] = {}, vb_off[16] = {}; uint32_t vb_stride[16] = {};
	uint64_t set[4] = {}; uint32_t dyn0 = 0, dyn3 = 0, dyn3b = 0;
	uint64_t c_table = 0, c_buf = 0, c_off = 0, r_table = 0, r_buf = 0, r_off = 0, v_table = 0, v_view = 0; int v_bind = -1;   // what was last looked up
	uint64_t cs = 0; struct { uint64_t layout = 0, set = 0; std::vector<uint32_t> off; } cset[8];
	std::vector<sdraw> draws, crowds;
	uint64_t cam = 0, cam_off = 0; bool has_cam = false, ambient_done = false, injected = false, lamps_drawn = false, lamps_done = false, air_done = false, sun_drawn = false; uint32_t ring = 0, kept = 0;
	// the images the game collects fog and smoke in, and the smoke's sums of depth: textures and views. What was done with them
	uint64_t fog = 0, fog_v = 0, smoke = 0, smoke_v = 0, mom[2] = {}, mom_v[2] = {}; bool fog_done = false, smoke_done = false, glow_drawn = false, glow_over = false; uint32_t glow_kept = 0, glow_made = 0;
	uint64_t l_bins = 0, l_groups = 0, l_buf[2] = {}, l_off[2] = {};      // what the lamp pass reads
	std::unordered_map<uint64_t, uint32_t> usage;
	uint32_t plant_jobs = 0; uint64_t pl_args = 0, pl_list = 0, pl_things = 0, pl_things_off = 0;      // the things the game's own card work picked: looked at inside its list
	uint64_t water = 0, water_v = 0, w_view[3] = {}; bool water_here = false, water_done = false; uint32_t water_n = 0; static inline std::atomic<uint32_t> water_of_frame{ 1 };      // the game's water: where it was drawn to; its depth, its mask, what it found in the picture
	void reset()
	{
		kind = K_NONE; pf = nullptr; ib = 0; memset(vb, 0, sizeof(vb)); memset(set, 0, sizeof(set)); dyn0 = dyn3 = 0; c_table = r_table = v_table = 0; v_bind = -1;
		cs = 0; for (auto &c : cset) { c.layout = c.set = 0; c.off.clear(); }
		draws.clear(); crowds.clear(); plant_jobs = 0; pl_args = pl_list = pl_things = pl_things_off = 0; cam = 0; has_cam = ambient_done = injected = lamps_drawn = lamps_done = air_done = sun_drawn = false; kept = 0; usage.clear();
		fog = fog_v = smoke = smoke_v = mom[0] = mom[1] = mom_v[0] = mom_v[1] = 0; fog_done = smoke_done = glow_drawn = glow_over = false; glow_kept = glow_made = 0; water = water_v = w_view[0] = w_view[1] = w_view[2] = 0; water_here = water_done = false; if (water_n) water_of_frame = water_n; water_n = 0;
	}
};
static scene_cl *sdata(command_list *cl) { return g_own ? nullptr : cl->get_private_data<scene_cl>(); }

// What the lighting passes use; learned when they are drawn, used a frame later.
struct learned_t
{
	uint32_t w = 0, h = 0; uint64_t amb = 0, sun = 0, amb_v = 0, sun_v = 0, mat = 0, mat_v = 0, depth_v = 0, normal_v = 0, motion_v = 0, orig_v = 0, alb_v = 0, env_v[4] = {};
	shader_facts f; bool ok = false;
};
static std::mutex g_learn_m;
static learned_t g_learned;
static uint64_t g_motion_v = 0, g_orig_v = 0;

static bool desc_find(uint64_t table, uint32_t binding, desc_entry &out)
{
	if (!table) return false;
	desc_shard &s = shard_of(table);
	std::lock_guard<std::mutex> lock(s.m);
	const auto it = s.t.find(table);
	if (it == s.t.end()) return false;
	for (const desc_entry &e : it->second) if (e.binding == binding) { out = e; return true; }
	return false;
}

// ---- scene ----
enum mesh_state : uint8_t { M_NEW, M_READY, M_DEAD };
struct mesh
{
	mesh_key key; mesh_state state = M_NEW; uint64_t first = 0, last = 0; uint32_t verts = 0, slot = 0; float skin_d = 0; uint64_t skin_seen = 0, ghost_until = 0; uint32_t ghosted = 0, in_main = 0, in_other = 0; uint64_t counted = 0; std::vector<uint32_t> rows; std::vector<bool> twice; uint32_t twice_main = 0;      // twice: which of its draws in the other passes are of a pose that is in the picture too
	
	span v, a, i, as; VkAccelerationStructureKHR blas = nullptr; uint64_t blas_addr = 0;
	// its opacity micromap, for one texture: 0 none, 1 asked for, 2 ready, 3 not possible
	uint32_t omm_tex = ~0u; uint8_t omm_cut = 0, omm_state = 0; uint64_t omm_view = 0; span omm_in, omm_mem, omm_as; VkMicromapEXT mm = nullptr; VkAccelerationStructureKHR blas_omm = nullptr; uint64_t blas_omm_addr = 0;
};
struct skin_slot { mesh *me; span v, as; VkAccelerationStructureKHR blas; uint64_t addr, out, built, used; };      // a character's pose, kept from frame to frame
struct rec_id { uint64_t obj; mesh *me; };      // what a record stands for: something remembered, or a mesh that is drawn
struct rec128 { float m[12]; uint32_t draw, mask, blas[2], ib[2], uv[2], tex, flags, stride; float limit; uint32_t alpha, slot, vb[2], vstride, vform, pad[2]; };
static_assert(sizeof(rec128) == REC);
struct sobj { mesh *me; uint64_t group, first, last; uint32_t seen, tex, unseen_in_view; float m[12]; uint32_t flags; bool probe; };
struct sgroup { uint64_t last_main = 0, newest = 0; };
struct old_as { uint64_t frame; VkAccelerationStructureKHR as; span mem; };
static std::deque<old_as> g_old_as;      // replaced by packed ones; rays may still be using them
struct tex_slot { uint64_t view = 0, used = 0, freed = 0; bool alive = false; };
// A mesh the game draws in crowds: how many triangles, and its place within the thing, come back from the card.
struct crowd { sdraw x; mesh *me = nullptr; uint32_t id = 0, tex = ~0u, flags = 0; uint64_t last = 0; float m[12]; bool placed = false; };
struct frame_slot
{
	VkFence fence = nullptr; VkCommandBuffer cb = nullptr; gbuf up, back, jobs, crowd_back; std::vector<uint16_t> ask_place, ask_args; std::vector<mesh *> draw_mesh; std::vector<uint32_t> draw_tex; std::vector<uint8_t> draw_kind;
	std::vector<VkAccelerationStructureKHR> dyn; std::vector<rec_id> marks; uint64_t frame = 0; bool busy = false; shader_facts f; std::vector<mesh *> pack;
};
static struct
{
	bool tried, ok; std::atomic<bool> ready;
	VkCommandPool pool; frame_slot slot[RING]; uint64_t n;
	gbuf mats, recs, vkinst, cam, cam_old, rows, stats, scratch, dyn_v, dyn_as, tlas_mem, params; VkAccelerationStructureKHR tlas;
	arena geo, as;
	std::unordered_map<mesh_key, std::unique_ptr<mesh>, mesh_hash> meshes; std::unordered_multimap<uint64_t, mesh *> by_buf; std::deque<std::pair<uint64_t, std::unique_ptr<mesh>>> grave;
	std::unordered_map<uint64_t, sobj> objs; std::unordered_map<uint64_t, sgroup> groups;
	std::unordered_map<uint64_t, uint32_t> tex_of; std::vector<tex_slot> tex; std::mutex tex_m; uint32_t next_tex;
	gbuf table, newest, store, plant_in, sphere, sphere_mem; VkAccelerationStructureKHR sphere_as; uint64_t sphere_addr; uint32_t sphere_tris, sphere_verts; bool sphere_built; std::unordered_map<mesh_key, uint32_t, mesh_hash> crowd_of; std::vector<std::unique_ptr<crowd>> crowds; std::vector<std::pair<uint64_t, uint32_t>> id_rest; std::vector<sdraw> crowd_pending, crowd_last; uint32_t n_plants, n_crowds; float fps;
	float eye[3], fov[2]; bool has_eye, jumped, cut; std::unordered_multimap<const mesh *, uint64_t> shifted; uint64_t learned_frame;
	std::vector<sdraw> pending;
	bool omm; std::vector<mesh *> omm_wanted; uint32_t n_omm, n_omm_unsure;
	uint32_t n_inst, n_kept, n_skin, n_mesh, n_wait, n_extra, n_known, n_seen2; uint64_t verify[5], tris_built; double ms; bool warned_mem; std::vector<uint32_t> slots; float lod; uint32_t n_small; uint32_t crowd_st[6]; bool cleared; std::unordered_map<uint64_t, skin_slot> skins; std::deque<std::pair<uint64_t, span>> skin_grave; std::vector<rec_id> rec_ids, mark_ids; std::unordered_map<uint64_t, uint64_t> barred; uint32_t n_stale, n_ghost, n_posed; double part[4]; uint64_t saved; VkQueryPool packs; uint32_t n_terrain; bool terrain; float planet[4], fade[4]; uint32_t n_planets;      // for the window and the log
} sn;
static void omm_free(mesh &m);
static std::mutex g_dead_m; static std::vector<uint64_t> g_dead;      // unique numbers of buffers that are gone or were written again
static std::string g_ui_scene;

static uint8_t pos_fmt(format f) { return f == format::r16g16b16a16_float ? 0 : f == format::r32g32b32a32_float ? 1 : f == format::r32g32b32_float ? 4 : 255; }
static uint8_t skin_fmt(format f)
{
	switch (f)
	{
	case format::r16g16b16a16_float: return 0;
	case format::r32g32b32a32_float: return 1;
	case format::r8g8b8a8_uint: case format::r8g8b8a8_sint: case format::unknown: return 2;   // unknown: the "scaled" formats, which ReShade has no name for
	case format::r8g8b8a8_unorm: case format::b8g8r8a8_unorm: return 3;
	case format::r16g16b16a16_uint: case format::r16g16b16a16_sint: return 5;
	case format::r16g16b16a16_unorm: return 6;
	default: return 255;
	}
}

// The device is going. ReShade has dropped it by the time it tells us, so calls through it would crash; the driver frees what belongs to it.
static void scene_forget()
{
	for (frame_slot &s : sn.slot) s = {};
	sn.meshes.clear(); sn.by_buf.clear(); sn.grave.clear(); sn.objs.clear(); sn.groups.clear(); sn.tex_of.clear(); sn.tex.clear(); sn.pending.clear(); sn.crowd_of.clear(); sn.crowds.clear(); sn.id_rest.clear(); sn.crowd_pending.clear(); sn.crowd_last.clear();
	sn.geo = {}; sn.as = {};
	for (gbuf *b : { &sn.mats, &sn.recs, &sn.vkinst, &sn.cam, &sn.cam_old, &sn.rows, &sn.stats, &sn.scratch, &sn.dyn_v, &sn.dyn_as, &sn.tlas_mem, &sn.params, &sn.table, &sn.newest, &sn.store, &sn.plant_in, &sn.sphere, &sn.sphere_mem }) *b = {};
	sn.sphere_as = nullptr; sn.sphere_built = false; sn.cleared = false; sn.skins.clear(); sn.skin_grave.clear(); sn.rec_ids.clear(); sn.mark_ids.clear(); sn.barred.clear();
	sn.pool = nullptr; sn.tlas = nullptr; sn.tried = sn.ok = false; sn.ready = false; sn.has_eye = false; sn.n = 0; sn.learned_frame = 0; sn.shifted.clear();
	g_old_as.clear(); sn.slots.clear(); sn.packs = nullptr; px = {}; gpu = {};
}
static void scene_free()
{
	if (!gpu.dev) return;
	own_scope own;
	vkDeviceWaitIdle(gpu.dev);
	for (frame_slot &s : sn.slot)
	{
		for (auto a : s.dyn) vkDestroyAccelerationStructureKHR(gpu.dev, a, nullptr);
		buf_free(s.up); buf_free(s.back); buf_free(s.jobs); buf_free(s.crowd_back);
		if (s.fence) vkDestroyFence(gpu.dev, s.fence, nullptr);
		s = {};
	}
	for (auto &m : sn.meshes) { if (m.second->blas) vkDestroyAccelerationStructureKHR(gpu.dev, m.second->blas, nullptr); omm_free(*m.second); }
	for (auto &m : sn.grave) { if (m.second->blas) vkDestroyAccelerationStructureKHR(gpu.dev, m.second->blas, nullptr); omm_free(*m.second); }
	sn.omm_wanted.clear();
	for (auto &o : g_old_as) vkDestroyAccelerationStructureKHR(gpu.dev, o.as, nullptr);
	g_old_as.clear(); sn.slots.clear(); if (sn.packs) vkDestroyQueryPool(gpu.dev, sn.packs, nullptr); sn.packs = nullptr;
	if (sn.tlas) vkDestroyAccelerationStructureKHR(gpu.dev, sn.tlas, nullptr);
	for (auto &k : sn.skins) if (k.second.blas) vkDestroyAccelerationStructureKHR(gpu.dev, k.second.blas, nullptr);
	if (sn.sphere_as) vkDestroyAccelerationStructureKHR(gpu.dev, sn.sphere_as, nullptr); sn.sphere_as = nullptr; sn.sphere_built = false; sn.cleared = false; sn.skins.clear(); sn.skin_grave.clear(); sn.rec_ids.clear(); sn.mark_ids.clear(); sn.barred.clear();
	sn.meshes.clear(); sn.by_buf.clear(); sn.grave.clear(); sn.objs.clear(); sn.groups.clear(); sn.tex_of.clear(); sn.tex.clear(); sn.pending.clear(); sn.crowd_of.clear(); sn.crowds.clear(); sn.id_rest.clear(); sn.crowd_pending.clear(); sn.crowd_last.clear();
	sn.geo.clear(); sn.as.clear();
	for (gbuf *b : { &sn.mats, &sn.recs, &sn.vkinst, &sn.cam, &sn.cam_old, &sn.rows, &sn.stats, &sn.scratch, &sn.dyn_v, &sn.dyn_as, &sn.tlas_mem, &sn.params, &sn.table, &sn.newest, &sn.store, &sn.plant_in, &sn.sphere, &sn.sphere_mem }) buf_free(*b);
	if (sn.pool) vkDestroyCommandPool(gpu.dev, sn.pool, nullptr);
	passes_free();
	sn.pool = nullptr; sn.tlas = nullptr; sn.tried = sn.ok = false; sn.ready = false; sn.has_eye = false; sn.n = 0; sn.learned_frame = 0; sn.shifted.clear();
	gpu = {};
}
// A ball of radius 1 for the planets and moons, seen from space: 5120 triangles, a hair inside the true sphere at most
static bool sphere_make()
{
	std::vector<float> v; std::vector<uint32_t> t; const float g = 1.618034f;
	const float c[12][3] = { { -1, g, 0 }, { 1, g, 0 }, { -1, -g, 0 }, { 1, -g, 0 }, { 0, -1, g }, { 0, 1, g }, { 0, -1, -g }, { 0, 1, -g }, { g, 0, -1 }, { g, 0, 1 }, { -g, 0, -1 }, { -g, 0, 1 } };
	const uint32_t f[20][3] = { { 0, 11, 5 }, { 0, 5, 1 }, { 0, 1, 7 }, { 0, 7, 10 }, { 0, 10, 11 }, { 1, 5, 9 }, { 5, 11, 4 }, { 11, 10, 2 }, { 10, 7, 6 }, { 7, 1, 8 }, { 3, 9, 4 }, { 3, 4, 2 }, { 3, 2, 6 }, { 3, 6, 8 }, { 3, 8, 9 }, { 4, 9, 5 }, { 2, 4, 11 }, { 6, 2, 10 }, { 8, 6, 7 }, { 9, 8, 1 } };
	const auto put = [&](float x, float y, float z) { const float l = std::sqrt(x * x + y * y + z * z); v.push_back(x / l); v.push_back(y / l); v.push_back(z / l); return static_cast<uint32_t>(v.size() / 3 - 1); };
	for (const auto &p : c) put(p[0], p[1], p[2]);
	for (const auto &x : f) t.insert(t.end(), x, x + 3);
	for (int level = 0; level < 4; ++level)
	{
		std::map<uint64_t, uint32_t> mid; std::vector<uint32_t> u;
		const auto half = [&](uint32_t a, uint32_t b) { const uint64_t k = static_cast<uint64_t>(std::min(a, b)) << 32 | std::max(a, b); const auto it = mid.find(k); if (it != mid.end()) return it->second; const uint32_t m = put(v[a * 3] + v[b * 3], v[a * 3 + 1] + v[b * 3 + 1], v[a * 3 + 2] + v[b * 3 + 2]); mid[k] = m; return m; };
		for (size_t i = 0; i < t.size(); i += 3) { const uint32_t a = t[i], b = t[i + 1], d = t[i + 2], ab = half(a, b), bd = half(b, d), da = half(d, a); for (uint32_t k : { a, ab, da, b, bd, ab, d, da, bd, ab, bd, da }) u.push_back(k); }
		t.swap(u);
	}
	sn.sphere_verts = static_cast<uint32_t>(v.size() / 3); sn.sphere_tris = static_cast<uint32_t>(t.size() / 3);
	const uint64_t vb = v.size() * 4, ib = t.size() * 4;
	if (!buf_make(sn.sphere, vb + ib + 256, MEM_UP, sn.geo.usage)) return false;
	memcpy(sn.sphere.p, v.data(), vb); memcpy(sn.sphere.p + ((vb + 255) & ~255ull), t.data(), ib); return true;
}
static bool scene_make(device *dev)
{
	sn.tried = true;
	if (!g_rt.device_ok || !g_rt.textures || !vkrt_load(dev)) { logf("[scene] Not possible on this card or device."); return false; }
	gpu = {}; gpu.dev = vkrt.dev; gpu.pd = g_rt.pd;
	if (!vk_load(gpu.dev)) { logf("[scene] The driver lacks functions for it."); return false; }
	own_scope own;
	vkGetPhysicalDeviceMemoryProperties(gpu.pd, &gpu.mem);
	if (!passes_make()) { logf("[scene] The passes could not be made."); return false; }
	sn.geo.usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_BUILD_INPUT_READ_ONLY_BIT_KHR; sn.as.usage = VK_BUFFER_USAGE_ACCELERATION_STRUCTURE_STORAGE_BIT_KHR;
	sn.omm = g_rt.micromap && g_rt.gen >= GEN_RTX40 && vkomm_load(gpu.dev); sn.omm_wanted.clear(); sn.n_omm = 0;      // opacity micromaps: in the hardware's traversal from the RTX 40 on
	if (sn.omm) { sn.geo.usage |= VK_BUFFER_USAGE_MICROMAP_BUILD_INPUT_READ_ONLY_BIT_EXT; sn.as.usage |= VK_BUFFER_USAGE_MICROMAP_STORAGE_BIT_EXT; }
	bool ok = buf_make(sn.mats, MAX_DRAWS * DRAW_BYTES, MEM_GPU, 0) && buf_make(sn.table, PLANT_TABLE * 64, MEM_GPU, 0) && buf_make(sn.newest, 4u << 20, MEM_GPU, 0) && buf_make(sn.store, (32u << 20) + GLOW_BYTES, MEM_GPU, 0) && buf_make(sn.recs, MAX_REC * REC + MAX_SLOT * 32 + MAX_REC * 4, MEM_GPU, 0) && buf_make(sn.vkinst, MAX_INST * 64, MEM_GPU, sn.geo.usage) && buf_make(sn.cam, CAM_BYTES + 2048, MEM_GPU, 0) && buf_make(sn.cam_old, CAM_BYTES, MEM_GPU, 0)
		&& buf_make(sn.rows, ROWS_BYTES, MEM_GPU, 0) && buf_make(sn.stats, 256, MEM_GPU, 0) && buf_make(sn.scratch, SCRATCH + 65536, MEM_GPU, 0)
		&& buf_make(sn.params, RING * SETS * SLOT, MEM_UP, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT) && buf_make(sn.plant_in, RING * PLANT_IN, MEM_UP, 0) && sphere_make();
	auto pc = vk_struct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO); pc.queueFamilyIndex = g_rt.family; pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
	ok = ok && vkCreateCommandPool(gpu.dev, &pc, nullptr, &sn.pool) >= 0;
	auto ai = vk_struct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO); ai.commandPool = sn.pool; ai.commandBufferCount = 1;
	auto fc = vk_struct<VkFenceCreateInfo>(VK_STRUCTURE_TYPE_FENCE_CREATE_INFO);
	for (frame_slot &s : sn.slot)
		ok = ok && vkAllocateCommandBuffers(gpu.dev, &ai, &s.cb) >= 0 && vkCreateFence(gpu.dev, &fc, nullptr, &s.fence) >= 0
			&& buf_make(s.up, MAX_REC * REC, MEM_UP, 0) && buf_make(s.jobs, MAX_IM * 20, MEM_UP, 0) && buf_make(s.crowd_back, MAX_IM * 128, MEM_BACK, 0) && buf_make(s.back, MAX_DRAWS * DRAW_BYTES + CAM_BYTES + 64 + MAX_REC * 4, MEM_BACK, 0);
	if (ok)
	{
		const auto size = as_sizes(as_scene(sn.vkinst.addr, MAX_INST));
		auto c = vk_struct<VkAccelerationStructureCreateInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR); c.type = VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR; c.size = size.accelerationStructureSize;
		ok = size.buildScratchSize < SCRATCH && buf_make(sn.tlas_mem, c.size, MEM_GPU, sn.as.usage);
		c.buffer = sn.tlas_mem.b;
		ok = ok && vkCreateAccelerationStructureKHR(gpu.dev, &c, nullptr, &sn.tlas) >= 0;
	}
	static_assert(MAX_REC == 32768);      // BOUNDS in shaders/common.hlsli
	for (uint32_t i = MAX_SLOT - 1; i; --i) sn.slots.push_back(i);
	sn.lod = 1; { auto qp = vk_struct<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO); qp.queryType = VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR; qp.queryCount = RING * PACKS; if (vkCreateQueryPool(gpu.dev, &qp, nullptr, &sn.packs) < 0) sn.packs = nullptr; }
	sn.tex.assign(TEX_SLOTS, {}); sn.crowds.resize(MAX_IM); for (uint32_t i = MAX_IM - 1; i; --i) sn.id_rest.push_back({ 0, i }); sn.fps = 60;
	if (!ok) { logf("[scene] Not enough graphics memory to start with."); scene_free(); sn.tried = true; return false; }
	logf("[scene] Ready: up to %u objects, %d MB.", MAX_INST, cfg.scene_mb);
	return sn.ok = true;
}

static mesh *mesh_of(const sdraw &d, uint64_t now)
{
	auto it = sn.meshes.find(d.key);
	if (it == sn.meshes.end())
	{
		auto m = std::make_unique<mesh>(); m->key = d.key; m->first = now;
		sn.by_buf.emplace(d.key.vb, m.get()); if (d.key.ib) sn.by_buf.emplace(d.key.ib, m.get()); if (d.key.va) sn.by_buf.emplace(d.key.va, m.get());
		it = sn.meshes.emplace(d.key, std::move(m)).first;
	}
	it->second->last = now;
	return it->second.get();
}
static void mesh_bury(mesh *m, uint64_t now)
{
	for (const uint64_t id : { m->key.vb, m->key.ib, m->key.va })
	{
		if (!id) continue;
		const auto r = sn.by_buf.equal_range(id);
		for (auto i = r.first; i != r.second; ) if (i->second == m) i = sn.by_buf.erase(i); else ++i;
	}
	m->state = M_DEAD;
	const auto it = sn.meshes.find(m->key);
	if (it != sn.meshes.end()) { sn.grave.emplace_back(now, std::move(it->second)); sn.meshes.erase(it); }
}
static void crowd_drop(uint32_t id, uint64_t now)
{
	mesh_key k = sn.crowds[id]->x.key; k.count = k.first = 0; k.voff = 0;
	sn.crowd_of.erase(k); sn.crowds[id].reset(); sn.id_rest.insert(sn.id_rest.begin(), { now, id });      // the table forgets the number before it is used again
}
static void skin_bury(skin_slot &k, uint64_t now) { if (k.blas) g_old_as.push_back({ now, k.blas, k.as }); if (k.v) sn.skin_grave.push_back({ now, k.v }); k = {}; }
static void scene_bury(uint64_t now)
{
	for (auto k = sn.skins.begin(); k != sn.skins.end(); ) if (!k->second.me || now - k->second.used > 240) { skin_bury(k->second, now); k = sn.skins.erase(k); } else ++k;
	while (!sn.skin_grave.empty() && now - sn.skin_grave.front().first > RING + 2) { sn.geo.put(sn.skin_grave.front().second); sn.skin_grave.pop_front(); }
	std::vector<uint64_t> dead; { std::lock_guard<std::mutex> l(g_dead_m); dead.swap(g_dead); }
	std::unordered_set<mesh *> gone;
	for (const uint64_t id : dead) { const auto r = sn.by_buf.equal_range(id); for (auto i = r.first; i != r.second; ++i) gone.insert(i->second); }
	// short of memory: what hasn't been used for long goes first
	if (gpu.used > static_cast<uint64_t>(cfg.scene_mb) << 20) for (auto &m : sn.meshes) if (now - m.second->last > 600) gone.insert(m.second.get());
	if (!gone.empty())
	{
		for (auto it = sn.objs.begin(); it != sn.objs.end(); ) if (gone.count(it->second.me)) it = sn.objs.erase(it); else ++it;
		for (uint32_t i = 1; i < MAX_IM; ++i) if (sn.crowds[i] && sn.crowds[i]->me && gone.count(sn.crowds[i]->me)) crowd_drop(i, now);
		for (auto &k : sn.skins) if (gone.count(k.second.me)) skin_bury(k.second, now);
		for (frame_slot &s : sn.slot) for (rec_id &r : s.marks) if (gone.count(r.me)) r.me = nullptr;
		for (rec_id &r : sn.mark_ids) if (gone.count(r.me)) r.me = nullptr;
		for (mesh *m : gone) mesh_bury(m, now);
		sn.omm_wanted.erase(std::remove_if(sn.omm_wanted.begin(), sn.omm_wanted.end(), [&gone](mesh *m) { return gone.count(m) != 0; }), sn.omm_wanted.end());
		for (frame_slot &s : sn.slot) { for (mesh *&m : s.draw_mesh) if (gone.count(m)) m = nullptr; for (mesh *&m : s.pack) if (gone.count(m)) m = nullptr; }
	}
	while (!sn.grave.empty() && now - sn.grave.front().first > RING + 2)
	{
		mesh &m = *sn.grave.front().second;
		if (m.blas) vkDestroyAccelerationStructureKHR(gpu.dev, m.blas, nullptr);
		omm_free(m);
		sn.geo.put(m.v); sn.geo.put(m.a); sn.geo.put(m.i); sn.as.put(m.as);
		if (m.slot) sn.slots.push_back(m.slot);
		sn.grave.pop_front();
	}
	while (!g_old_as.empty() && now - g_old_as.front().frame > RING + 2) { vkDestroyAccelerationStructureKHR(gpu.dev, g_old_as.front().as, nullptr); sn.as.put(g_old_as.front().mem); g_old_as.pop_front(); }
}
static uint32_t tex_slot_of(uint64_t view, uint64_t now)
{
	if (!view) return ~0u;
	std::lock_guard<std::mutex> lock(sn.tex_m);
	const auto it = sn.tex_of.find(view);
	if (it != sn.tex_of.end()) { sn.tex[it->second].used = now; return it->second; }
	for (uint32_t k = 0; k < TEX_SLOTS; ++k)
	{
		const uint32_t i = sn.next_tex++ % TEX_SLOTS; tex_slot &s = sn.tex[i];
		if (s.alive ? now - s.used < 2000 : s.view && now - s.freed < RING + 2) continue;
		if (s.alive) sn.tex_of.erase(s.view);
		s = { view, now, 0, true }; sn.tex_of[view] = i;
		VkDescriptorImageInfo ii{}; ii.imageView = reinterpret_cast<VkImageView>(view); ii.imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
		auto w = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET); w.dstSet = px.tex_set; w.dstArrayElement = i; w.descriptorCount = 1; w.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; w.pImageInfo = &ii;
		vkUpdateDescriptorSets(gpu.dev, 1, &w, 0, nullptr);
		return i;
	}
	return ~0u;
}
// The game deletes a texture: rays that are under way must be done with it first. Rare, and a frame's rest at most.
static void scene_view_gone(uint64_t view)
{
	if (!sn.ok) return;
	std::lock_guard<std::mutex> lock(sn.tex_m);
	const auto it = sn.tex_of.find(view);
	if (it == sn.tex_of.end()) return;
	tex_slot &s = sn.tex[it->second]; s.alive = false; s.freed = sn.n; sn.tex_of.erase(it);
	if (s.used + RING < sn.n) return;
	own_scope own;
	for (const frame_slot &f : sn.slot) if (f.busy && f.frame + 3 >= sn.n) vkWaitForFences(gpu.dev, 1, &f.fence, 1u, 50000000);
}

static uint64_t hash12(const float *m, uint64_t h) { uint32_t w[12]; memcpy(w, m, 48); for (const uint32_t x : w) { h = (h ^ x) * 1099511628211ull; h ^= h >> 31; } return h; }
// The eye a view-projection belongs to: where x, y and w are all 0
static bool eye_of(const float *m, float e[3])
{
	const float x[3] = { m[0], m[4], m[8] }, y[3] = { m[1], m[5], m[9] }, w[3] = { m[3], m[7], m[11] }; float a[3], b[3], c[3];
	const auto cross = [](const float *p, const float *q, float *r) { r[0] = p[1] * q[2] - p[2] * q[1]; r[1] = p[2] * q[0] - p[0] * q[2]; r[2] = p[0] * q[1] - p[1] * q[0]; };
	cross(y, w, a); cross(w, x, b); cross(x, y, c); const float d = x[0] * a[0] + x[1] * a[1] + x[2] * a[2]; if (!(std::fabs(d) > 1e-12f)) return false;
	for (int i = 0; i < 3; ++i) { e[i] = -(m[12] * a[i] + m[13] * b[i] + m[15] * c[i]) / d; if (!std::isfinite(e[i])) return false; } return true;
}
// The game put the middle of the world somewhere else. By how much? Things drawn in both frames say so; meshes that occur only once can't be mixed up
static bool shift_found(const frame_slot &s, const float guess[3], bool has_guess, float out[3])
{
	struct one { float p[3]; int n; }; std::unordered_map<const mesh *, one> now, old;
	const auto put = [](std::unordered_map<const mesh *, one> &to, const mesh *me, float x, float y, float z) { one &o = to[me]; if (!o.n++) { o.p[0] = x; o.p[1] = y; o.p[2] = z; } };
	for (size_t i = 0; i < s.draw_mesh.size(); ++i) if (const mesh *const me = s.draw_mesh[i]; me && me->state == M_READY && !me->key.skinned && s.draw_kind[i] == K_MAIN) { float g[3]; memcpy(g, s.back.p + i * DRAW_BYTES + 48, 12); put(now, me, g[0], g[1], g[2]); }
	uint64_t newest = 0; for (const auto &kv : sn.objs) if (!kv.second.probe) newest = std::max(newest, kv.second.last);
	for (const auto &kv : sn.objs) if (!kv.second.probe && kv.second.last == newest) put(old, kv.second.me, kv.second.m[3], kv.second.m[7], kv.second.m[11]);
	std::vector<std::array<float, 3>> v; for (const auto &kv : now) if (kv.second.n == 1) if (const auto it = old.find(kv.first); it != old.end() && it->second.n == 1) v.push_back({ kv.second.p[0] - it->second.p[0], kv.second.p[1] - it->second.p[1], kv.second.p[2] - it->second.p[2] });
	const auto near_ = [&](const float *c) { size_t n = 0; for (const auto &d : v) n += std::fabs(d[0] - c[0]) + std::fabs(d[1] - c[1]) + std::fabs(d[2] - c[2]) < 0.3f; return n; };
	if (v.size() < 2) { if (has_guess) memcpy(out, guess, 12); return has_guess && v.size() == 1 && near_(guess); }
	for (int i = 0; i < 3; ++i) { std::nth_element(v.begin(), v.begin() + v.size() / 2, v.end(), [i](const auto &a, const auto &b) { return a[i] < b[i]; }); out[i] = v[v.size() / 2][i]; }
	size_t n = near_(out); if (has_guess && near_(guess) > n) { memcpy(out, guess, 12); n = near_(guess); }
	return n >= 2 && n * 3 >= v.size() && out[0] * out[0] + out[1] * out[1] + out[2] * out[2] > 100 * 100;
}
// A finished frame's matrices are back: remember what stands still.
static void scene_learn(frame_slot &s)
{
	s.busy = false;
	const uint8_t *const cam = s.back.p + MAX_DRAWS * DRAW_BYTES; const uint32_t *const st = reinterpret_cast<const uint32_t *>(cam + CAM_BYTES);
	for (int i = 0; i < 5; ++i) sn.verify[i] += st[i];
	sn.n_seen2 = st[5]; sn.n_plants = st[6]; sn.n_small = st[7]; sn.n_planets = st[8]; memcpy(sn.crowd_st, st + 9, sizeof(sn.crowd_st));
	if (s.f.planet >= 0 && s.f.planet + 16 <= static_cast<int>(CAM_BYTES)) memcpy(sn.planet, cam + s.f.planet, 16); else memset(sn.planet, 0, 16);
	if (s.f.fog_fade >= 0 && s.f.fog_fade + 16 <= static_cast<int>(CAM_BYTES)) memcpy(sn.fade, cam + s.f.fog_fade, 16); else memset(sn.fade, 0, 16);
	if (cfg.drop_stale)      // what the eye's rays met in front of something that the picture shows (shaders/trace.hlsl, check)
	{
		const uint32_t *const mk = st + 16;
		for (size_t i = 0; i < s.marks.size(); ++i)
		{
			const uint32_t front = mk[i] & 0xFFFF, fits = mk[i] >> 16; const rec_id &r = s.marks[i]; if (front < 2) continue;
			if (r.obj) { if (front > fits) { const auto o = sn.objs.find(r.obj); if (o != sn.objs.end()) { if (o->second.probe) sn.barred[r.obj] = s.frame + 1200; sn.objs.erase(o); ++sn.n_stale; } } }
			else if (r.me && !r.me->key.pad && front >= 12 && front > fits * 6 && r.me->ghost_until <= s.frame) { r.me->ghost_until = s.frame + (240ull << std::min(r.me->ghosted++, 5u)); ++sn.n_ghost; }
		}
		if (sn.barred.size() > 20000) sn.barred.clear();
	}
	// too much to build: smaller things are left out sooner, until it fits
	if (cfg.lod_ms > 0) { const float ms = g_gpu_ms[T_SCENE]; if (ms > cfg.lod_ms || sn.n_plants + 4096 > MAX_PLANTS) sn.lod = std::min(sn.lod * 1.01f, std::max(cfg.lod_max, 1.0f)); else if (ms < cfg.lod_ms * 0.85f) sn.lod = std::max(sn.lod * 0.998f, 1.0f); } else sn.lod = 1;
	for (const uint16_t id : s.ask_place) if (crowd *const c = sn.crowds[id].get())
	{
		float g[20]; memcpy(g, s.crowd_back.p + id * 128, 80); for (int r = 0; r < 3; ++r) for (int k = 0; k < 4; ++k) c->m[r * 4 + k] = g[k * 4 + r];
		memcpy(&c->flags, &g[17], 4); c->placed = true;
	}
	for (const uint16_t id : s.ask_args) if (crowd *const c = sn.crowds[id].get(); c && !c->me)
	{
		uint32_t a[5]; memcpy(a, s.crowd_back.p + id * 128 + 80, 20);
		if (a[0] < 3 || a[0] > 6000000) continue;      // not drawn then
		c->x.key.count = a[0]; c->x.key.first = a[2]; c->x.key.voff = static_cast<int32_t>(a[3]); c->me = mesh_of(c->x, s.frame);
	}
	s.ask_place.clear(); s.ask_args.clear();
	if (s.f.view_pos < 0 || s.f.vp < 0 || s.f.view_pos > 4000 || s.f.vp > 4000) return;
	float eye[3], vp[16]; memcpy(eye, cam + s.f.view_pos, 12); memcpy(vp, cam + s.f.vp, 64);
	if (!(std::isfinite(eye[0]) && std::isfinite(eye[1]) && std::isfinite(eye[2]))) return;
	if (s.f.sun_col >= 0 && s.f.sun_col < 4000)      // a flash or a storm: what the denoisers remember is wrong at once
	{
		float c[4]; memcpy(c, cam + s.f.sun_col, 16); const float l = std::max(c[0] + c[1] + c[2], 0.0f) * std::max(c[3], 0.0f); static float l0 = -1;
		if (l0 >= 0 && std::min(l, l0) < 0.5f * std::max(l, l0)) sn.jumped = true; l0 = l;
	}
	if (sn.has_eye)
	{
		const float dx = eye[0] - sn.eye[0], dy = eye[1] - sn.eye[1], dz = eye[2] - sn.eye[2], d = std::sqrt(dx * dx + dy * dy + dz * dz);
		if (d > 300)
		{
			float was[3] = {}, by[3] = {}; bool guess = false;
			if (s.f.prev_vp >= 0 && s.f.prev_vp < 4000) { float m[16]; memcpy(m, cam + s.f.prev_vp, 64); guess = eye_of(m, was); }
			const float gs[3] = { was[0] - sn.eye[0], was[1] - sn.eye[1], was[2] - sn.eye[2] }; static uint32_t told = 0;
			if (shift_found(s, gs, guess, by))
			{
				if (told++ < 20) logf("[scene] The middle of the world moved by %.1f %.1f %.1f (the game's last camera says %.1f %.1f %.1f): %zu things moved along.", by[0], by[1], by[2], gs[0], gs[1], gs[2], sn.objs.size());
				std::unordered_map<uint64_t, sobj> objs; std::unordered_map<uint64_t, sgroup> groups; sn.shifted.clear();
				for (auto &kv : sn.objs)
				{
					sobj o = kv.second; const auto g = sn.groups.find(o.group); for (int r = 0; r < 3; ++r) o.m[r * 4 + 3] += by[r];
					o.group = hash12(o.m, 77); if (g != sn.groups.end()) groups[o.group] = g->second; const uint64_t k = hash12(o.m, reinterpret_cast<uint64_t>(o.me)); if (objs.emplace(k, o).second) sn.shifted.emplace(o.me, k);
				}
				sn.objs.swap(objs); sn.groups.swap(groups);
			}
			else if (guess && gs[0] * gs[0] + gs[1] * gs[1] + gs[2] * gs[2] < 100) {}      // really flew that far in a frame: what is too far behind goes by itself
			else
			{
				if (told++ < 20) logf("[scene] The camera jumped %.0f m, to %.1f %.1f %.1f: everything out of view is forgotten.", d, eye[0], eye[1], eye[2]);
				sn.objs.clear(); sn.groups.clear(); sn.shifted.clear(); sn.jumped = sn.cut = true;
			}
		}
	}
	memcpy(sn.eye, eye, 12); sn.has_eye = true;
	if (s.f.inv_proj >= 0 && s.f.inv_proj < 4000)      // how wide the view is, the jitter left out
	{
		float ip[16]; memcpy(ip, cam + s.f.inv_proj, 64); const auto at = [&](float x, float y, int c) { const float z = ip[2] * x + ip[6] * y + ip[14]; return z != 0 ? (ip[c] * x + ip[4 + c] * y + ip[12 + c]) / std::fabs(z) : 0.0f; };
		const float w = std::fabs(at(1, 0, 0) - at(-1, 0, 0)), h = std::fabs(at(0, 1, 1) - at(0, -1, 1)); if (w > 0.01f && h > 0.01f && w < 100 && h < 100) { sn.fov[0] = 2 / w; sn.fov[1] = 2 / h; }
	}
	if (!cfg.scene_keep) { sn.objs.clear(); sn.groups.clear(); return; }
	const uint64_t now = s.frame; sn.learned_frame = std::max(sn.learned_frame, now);
	std::unordered_multimap<const mesh *, const sobj *> came;      // new this frame
	for (size_t i = 0; i < s.draw_mesh.size(); ++i)
	{
		mesh *const me = s.draw_mesh[i];
		if (!me || me->state != M_READY) continue;
		float g[24]; memcpy(g, s.back.p + i * DRAW_BYTES, sizeof(g));
		if (me->key.skinned) { const float x = g[12] - eye[0], y = g[13] - eye[1], z = g[14] - eye[2], far_ = std::sqrt(x * x + y * y + z * z); if (me->skin_seen != now) { me->skin_d = far_; me->rows.clear(); me->twice.clear(); me->twice_main = 0; } me->skin_d = std::min(me->skin_d, far_); me->skin_seen = now;
			uint32_t row; memcpy(&row, g + 20, 4); const bool known = std::find(me->rows.begin(), me->rows.end(), row) != me->rows.end(); if (!known) me->rows.push_back(row);
			if (s.draw_kind[i] == K_MAIN) ++me->twice_main; else me->twice.push_back(known);
			continue; }
		float m[12]; for (int r = 0; r < 3; ++r) for (int c = 0; c < 4; ++c) m[r * 4 + c] = g[c * 4 + r];
		const bool probe = s.draw_kind[i] != K_MAIN; const uint64_t gk = hash12(m, 77), k = hash12(m, reinterpret_cast<uint64_t>(me));
		if (probe && !sn.barred.empty()) { const auto b = sn.barred.find(k); if (b != sn.barred.end()) { if (b->second > now) continue; sn.barred.erase(b); } }
		const auto [it, fresh] = sn.objs.try_emplace(k);      // places in memory stay as they are when others come and go
		sobj &o = it->second;
		if (fresh)
		{
			o = { me, gk, now, 0, 0, ~0u, 0, {}, 0, probe }; memcpy(o.m, m, 48);
			if (!sn.shifted.empty())      // moved along with the world, but not to the last bit
			{
				const auto r = sn.shifted.equal_range(me); int tries = 0;
				for (auto a = r.first; a != r.second && tries < 2000; ++a, ++tries)
				{
					const auto b = a->second == k ? sn.objs.end() : sn.objs.find(a->second); if (b == sn.objs.end() || std::fabs(b->second.m[3] - m[3]) + std::fabs(b->second.m[7] - m[7]) + std::fabs(b->second.m[11] - m[11]) > 0.05f) continue;
					o.seen = b->second.seen; o.probe = b->second.probe; sn.objs.erase(b); sn.shifted.erase(a); break;
				}
			}
			if (!probe && !o.seen) came.emplace(me, &o);
		}
		if (o.last != now) ++o.seen;
		o.last = now; o.unseen_in_view = 0; o.tex = s.draw_tex[i]; memcpy(&o.flags, &g[17], 4);
		sgroup &gr = sn.groups[gk];
		if (!probe) { if (fresh || o.probe) gr.newest = now; gr.last_main = now; o.probe = false; }
	}
	float &fps = sn.fps; static ULONGLONG t0 = 0; const ULONGLONG t = GetTickCount64(); if (t0 && t > t0) fps = fps * 0.95f + 0.05f * 1000.0f / (t - t0); t0 = t;
	const uint64_t keep = static_cast<uint64_t>(cfg.keep_seconds * fps), hidden = static_cast<uint64_t>(cfg.hidden_seconds * fps), hidden_ground = std::max<uint64_t>(static_cast<uint64_t>(cfg.terrain_forget * fps), 2); static float near_ = 1; near_ = sn.objs.size() > MAX_REC * 3 / 4 ? std::max(near_ * 0.98f, 0.02f) : std::min(near_ * 1.005f, 1.0f);      // too many: the farthest go
	// was there a frame ago and now stands right beside its old place: it started to move. Nothing stays behind
	if (!came.empty()) for (auto it = sn.objs.begin(); it != sn.objs.end(); )
	{
		const sobj &o = it->second; bool gone = false;
		if (!o.probe && o.last + 1 == now) { const auto r = came.equal_range(o.me); int tries = 0; for (auto a = r.first; a != r.second && !gone && tries < 200; ++a, ++tries) { const float x = a->second->m[3] - o.m[3], y = a->second->m[7] - o.m[7], z = a->second->m[11] - o.m[11]; gone = x * x + y * y + z * z < 2.25f; } }
		if (gone) it = sn.objs.erase(it); else ++it;
	}
	const float keep2 = cfg.keep_distance * cfg.keep_distance * near_ * near_;
	for (auto it = sn.objs.begin(); it != sn.objs.end(); )
	{
		sobj &o = it->second; const uint64_t age = now - std::min(now, o.last);
		bool drop = false;
		if (age)
		{
			const float x = o.m[3], y = o.m[7], z = o.m[11], dx = x - eye[0], dy = y - eye[1], dz = z - eye[2];
			drop = age > keep || dx * dx + dy * dy + dz * dz > keep2 || (o.seen < 4 && age > (o.probe ? 120 : 3));      // seen briefly: it moves
			if (!drop) { const auto g = sn.groups.find(o.group); drop = g != sn.groups.end() && g->second.newest + 2 >= o.last && g->second.newest != o.first && g->second.last_main > o.last; }   // another level of detail took its place
			if (!drop && !o.probe)
			{
				const float cx = vp[0] * x + vp[4] * y + vp[8] * z + vp[12], cy = vp[1] * x + vp[5] * y + vp[9] * z + vp[13], cw = vp[3] * x + vp[7] * y + vp[11] * z + vp[15];
				if (cw > 0.5f && std::fabs(cx) < cw * 0.85f && std::fabs(cy) < cw * 0.85f) drop = ++o.unseen_in_view > (o.me->key.pad ? hidden_ground : hidden);      // ground in view but not drawn: another level of detail took it, or it was dug away
			}
		}
		if (drop) it = sn.objs.erase(it); else ++it;
	}
	if (sn.groups.size() > 100000) sn.groups.clear();
}

typedef std::vector<std::pair<uint32_t, VkDescriptorImageInfo>> img_list;
struct ext_buf { uint32_t bind; uint64_t buf, off, size; };      // buffers of the game
static void set_write(uint32_t ring, uint32_t nth, const void *params, size_t bytes, const img_list &imgs, const std::vector<ext_buf> &ext = {})
{
	const VkDescriptorSet set = px.sets[ring][nth]; const uint64_t at = (ring * SETS + nth) * static_cast<uint64_t>(SLOT);
	memcpy(sn.params.p + at, params, bytes);
	std::vector<VkWriteDescriptorSet> w; VkDescriptorBufferInfo bi[20]; int nb = 0;
	const auto add = [&](uint32_t b, VkDescriptorType t) -> VkWriteDescriptorSet & { auto x = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET); x.dstSet = set; x.dstBinding = b; x.descriptorCount = 1; x.descriptorType = t; w.push_back(x); return w.back(); };
	const auto buf = [&](uint32_t b, const gbuf &g, uint64_t off, uint64_t size, VkDescriptorType t) { bi[nb] = { g.b, off, size }; add(b, t).pBufferInfo = &bi[nb++]; };
	buf(1, sn.params, at, SLOT, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
	const std::pair<uint32_t, const gbuf *> storage[] = { { 2, &sn.cam }, { 3, &sn.recs }, { 4, &sn.stats }, { 18, &sn.mats }, { 19, &sn.vkinst }, { 20, &sn.rows }, { 34, &sn.store } };
	for (const auto &s : storage) buf(s.first, *s.second, 0, VK_WHOLE_SIZE, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	for (const ext_buf &x : ext) { bi[nb] = { reinterpret_cast<VkBuffer>(x.buf), x.off, x.size }; add(x.bind, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER).pBufferInfo = &bi[nb++]; }
	auto wa = vk_struct<VkWriteDescriptorSetAccelerationStructureKHR>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET_ACCELERATION_STRUCTURE_KHR); wa.accelerationStructureCount = 1; wa.pAccelerationStructures = &sn.tlas;
	add(0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR).pNext = &wa;
	VkDescriptorImageInfo smp{}; smp.sampler = px.lin; add(17, VK_DESCRIPTOR_TYPE_SAMPLER).pImageInfo = &smp;
	for (const auto &i : imgs) { const uint32_t b = i.first & 255; auto &x = add(b, b < 10 || (b > 26 && b < 34) || b == 40 ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE); x.dstArrayElement = i.first >> 8; x.pImageInfo = &i.second; }      // bits from 8 on: place in an array
	vkUpdateDescriptorSets(gpu.dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
}
static void set_bind(VkCommandBuffer cb, uint32_t ring, uint32_t nth, int pass)
{
	const VkDescriptorSet both[2] = { px.sets[ring][nth], px.tex_set };
	vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, px.layout, 0, 2, both, 0, nullptr);
	vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, px.pipe[pass]);
}
static constexpr uint32_t GLOW_ROWS = 204; static_assert(GLOW_BYTES == 4096 + 208 * 256 * 32);
struct params_t
{
	uint32_t o0[4], o1[4], o2[4], size[2], half_size[2]; float ao_radius, ao_strength, sun_angle, sun_range; uint32_t ao_rays, sun_rays, ao_mode, sun_on;
	float blur_plane, blur_normal, history, bias; uint32_t step, debug_view, alpha_on, has_orig; float ao_power, fade_start, sun_strength, lod_reach;
	float lamp_size, lamp_clear, lamp_strength; uint32_t lamp_rays; float vol_density, vol_range, vol_aim, vol_strength; uint32_t vol_steps, vol_on; float vol_lamps, lod_drop;
	uint32_t o3[4], gi_mode, gi_flags, gi_near, refl_on; float gi_range, gi_strength, gi_sky, gi_cap, gi_radius, gi_clamp, cell, refl_rough, refl_tail, refl_strength, refl_range, glow_strength; uint32_t fog_steps; float fog_shadow, fog_range, smoke_shadow, glow_keep; uint32_t known; float relief, relief_reach;
	uint32_t o4[4]; float snap, snap_far, lamp_carry, lamp_carry_clear;      // o4: planet, list of planets, fog heights, 1 ground drawn | 2 planets for rays
};
static_assert(sizeof(params_t) <= SLOT);

struct build_job { as_input in; uint64_t scratch; VkAccelerationStructureKHR as; mesh *me; };
static VkAccelerationStructureKHR blas_make(VkBuffer b, uint64_t off, uint64_t size, uint64_t &addr)
{
	auto c = vk_struct<VkAccelerationStructureCreateInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_CREATE_INFO_KHR); c.type = VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR; c.size = size; c.buffer = b; c.offset = off;
	VkAccelerationStructureKHR as = nullptr; if (vkCreateAccelerationStructureKHR(gpu.dev, &c, nullptr, &as) < 0) return nullptr;
	auto ad = vk_struct<VkAccelerationStructureDeviceAddressInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_DEVICE_ADDRESS_INFO_KHR); ad.accelerationStructure = as; addr = vkGetAccelerationStructureDeviceAddressKHR(gpu.dev, &ad);
	return as;
}
static void build_all(VkCommandBuffer cb, const std::vector<build_job> &list)      // side by side, as many as the scratch memory takes
{
	for (size_t i = 0; i < list.size(); )
	{
		std::vector<as_job> b; uint64_t used = 0;
		for (; i < list.size() && used + list[i].scratch + 256 <= SCRATCH; ++i) { b.push_back({ &list[i].in, { reinterpret_cast<uint64_t>(list[i].as) }, sn.scratch.addr + used }); used += (list[i].scratch + 511) & ~255ull; }
		if (b.empty()) { ++i; continue; }
		as_build(cb, b); full_barrier(cb);
	}
}
static bool buf_can(uint64_t h, uint64_t off, uint64_t size)      // with g_res_m held
{
	const auto it = g_bufs.find(h);
	return it != g_bufs.end() && off < it->second.size && size <= it->second.size - off && (static_cast<uint32_t>(it->second.usage) & static_cast<uint32_t>(resource_usage::copy_source));
}
// Copies a mesh out of the game's buffers and prepares its structure. False: not now.
static bool mesh_load(VkCommandBuffer cb, mesh *me, const sdraw &x, uint64_t limit, std::vector<build_job> &jobs)
{
	const mesh_key &k = me->key;
	const bool ix = k.isize != 0; const auto vit = g_bufs.find(x.vb), iit = ix ? g_bufs.find(x.ib) : vit, ait = k.va ? g_bufs.find(x.va) : g_bufs.end();
	if (vit == g_bufs.end() || iit == g_bufs.end() || vit->second.id != k.vb || (ix && iit->second.id != k.ib) || (k.va && (ait == g_bufs.end() || ait->second.id != k.va))) return false;
	const uint64_t vfrom = k.vb_off + static_cast<int64_t>(k.voff) * k.stride, ifrom = k.ib_off + static_cast<uint64_t>(k.first) * k.isize, isize = static_cast<uint64_t>(k.count) * k.isize, tail = k.pos + (k.pfmt == 0 ? 8 : 12);
	me->state = M_DEAD;      // unless all goes well
	if ((ix && !buf_can(x.ib, ifrom, isize)) || vfrom >= vit->second.size || vit->second.size - vfrom < tail) return false;
	const uint64_t verts = std::min<uint64_t>((vit->second.size - vfrom - tail) / k.stride + 1, !ix ? k.count : k.isize == 2 ? 65536 : 1u << 22), vsize = std::min(verts * k.stride, vit->second.size - vfrom);
	if (verts < 3 || !buf_can(x.vb, vfrom, vsize)) return false;
	if (!ix && verts < k.count) return false;
	me->verts = static_cast<uint32_t>(verts);
	as_input in = as_mesh(1024, me->verts, k.stride, k.pfmt == 0 ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R32G32B32_SFLOAT, ix ? 1024 : 0, k.count / 3 * 3, !ix ? VK_INDEX_TYPE_NONE_KHR : k.isize == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32, false);
	in.g.flags = VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR;   // whether it is cut out by a texture is said per object
	if (cfg.lod_compact && sn.packs) in.flags |= VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR;
	const auto size = as_sizes(in);
	if (size.buildScratchSize + 256 > SCRATCH) return false;
	const uint64_t afrom = k.va ? k.va_off + static_cast<int64_t>(k.voff) * k.va_stride : 0, asize = k.va && afrom < ait->second.size ? std::min(verts * k.va_stride, ait->second.size - afrom) : 0;
	if (k.va && !buf_can(x.va, afrom, asize)) return false;
	me->v = sn.geo.get(vsize + 16, limit); if (ix) me->i = sn.geo.get(isize + 16, limit); if (k.va) me->a = sn.geo.get(asize + 16, limit); if (!k.skinned) me->as = sn.as.get(size.accelerationStructureSize, limit);
	if (!me->v || (ix && !me->i) || (k.va && !me->a) || (!k.skinned && !me->as))
	{
		sn.geo.put(me->v); sn.geo.put(me->i); sn.geo.put(me->a); sn.as.put(me->as);
		me->state = M_NEW;
		if (!sn.warned_mem) { sn.warned_mem = true; logf("[scene] The graphics memory for it is used up (%llu MB). Raise \"Memory for it\" if things are missing.", static_cast<ull>(gpu.used >> 20)); }
		return false;
	}
	const VkBufferCopy c1{ vfrom, me->v.off, vsize }, c2{ ifrom, me->i.off, isize }, c3{ afrom, me->a.off, asize };
	vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(x.vb), sn.geo.buffer(me->v), 1, &c1); if (ix) vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(x.ib), sn.geo.buffer(me->i), 1, &c2);
	if (k.va) vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(x.va), sn.geo.buffer(me->a), 1, &c3);
	if (!k.skinned)
	{
		in.g.geometry.triangles.vertexData.deviceAddress = sn.geo.addr(me->v) + k.pos; in.g.geometry.triangles.indexData.deviceAddress = ix ? sn.geo.addr(me->i) : 0;
		me->blas = blas_make(sn.as.buffer(me->as), me->as.off, size.accelerationStructureSize, me->blas_addr);
		if (!me->blas) return false;
		if (!me->slot && !sn.slots.empty()) { me->slot = sn.slots.back(); sn.slots.pop_back(); }
		jobs.push_back({ in, size.buildScratchSize, me->blas, me });
	}
	me->state = M_READY; sn.tris_built += k.count / 3;
	return true;
}

// ---- opacity micromaps (src/omm_vk.hpp, shaders/omm.hlsl) ----
static void omm_free(mesh &m)
{
	if (m.blas_omm) vkDestroyAccelerationStructureKHR(gpu.dev, m.blas_omm, nullptr);
	if (m.mm && vkomm.destroy) vkomm.destroy(gpu.dev, m.mm, nullptr);
	sn.geo.put(m.omm_in); sn.as.put(m.omm_mem); sn.as.put(m.omm_as); m.omm_in = m.omm_mem = m.omm_as = {}; m.mm = nullptr; m.blas_omm = nullptr; m.blas_omm_addr = 0;
	if (m.omm_state == 2 && sn.n_omm) --sn.n_omm;
	m.omm_state = 0;
}
// a mesh cut out by a texture, seen in place: its micromap for that texture is made next frame. With sn.tex_m held.
static void omm_want(mesh *me, uint32_t tex, uint32_t flags)
{
	if (!sn.omm || !cfg.omm || me->omm_state || me->key.skinned || me->state != M_READY || !me->key.uv_ok || tex >= TEX_SLOTS || me->key.count < 3) return;
	if (me->key.count / 3 > static_cast<uint32_t>(cfg.omm_ktris * 1000)) { me->omm_state = 3; return; }
	me->omm_state = 1; me->omm_tex = tex; me->omm_cut = flags & 16 ? 2 : 1; sn.omm_wanted.push_back(me);
}
static as_input mesh_input(const mesh *me)
{
	const mesh_key &k = me->key; const bool ix = k.isize != 0;
	as_input in = as_mesh(sn.geo.addr(me->v) + k.pos, me->verts, k.stride, k.pfmt == 0 ? VK_FORMAT_R16G16B16A16_SFLOAT : VK_FORMAT_R32G32B32_SFLOAT, ix ? sn.geo.addr(me->i) : 0, k.count / 3 * 3, !ix ? VK_INDEX_TYPE_NONE_KHR : k.isize == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32, false);
	in.g.flags = VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR; return in;
}
// The texture is read on the card for each small triangle; then the micromaps are built, then a second structure of each mesh with its micromap.
static void omm_bake(VkCommandBuffer cb, uint32_t ring, uint64_t limit)
{
	if (sn.omm_wanted.empty()) return;
	if (!sn.omm || !cfg.omm) { for (mesh *m : sn.omm_wanted) m->omm_state = 0; sn.omm_wanted.clear(); return; }
	struct pend { mesh *me; uint64_t base, at_index, at_bits; uint32_t tris; VkMicromapUsageEXT use; VkAccelerationStructureTrianglesOpacityMicromapEXT tri; };
	std::vector<pend> ps; ps.reserve(sn.omm_wanted.size()); std::vector<VkMicromapBuildInfoEXT> mb; mb.reserve(sn.omm_wanted.size());
	const uint32_t level = static_cast<uint32_t>(std::clamp(cfg.omm_level, 1, 6)), words = std::max((1u << (2 * level)) / 16, 1u);
	uint64_t budget = static_cast<uint64_t>(cfg.omm_ktris * 1000), scratch = 0; size_t i = 0;
	std::lock_guard<std::mutex> lock(sn.tex_m);
	for (; i < sn.omm_wanted.size(); ++i)
	{
		mesh *const me = sn.omm_wanted[i];
		if (me->omm_state != 1) continue;
		if (me->state != M_READY || !me->blas_addr || me->omm_tex >= TEX_SLOTS || !sn.tex[me->omm_tex].alive) { me->omm_state = 0; continue; }
		const uint32_t tris = me->key.count / 3; if (tris > budget && !ps.empty()) break;
		const uint64_t a = (tris * 8ull + 255) & ~255ull, b = (tris * 4ull + 255) & ~255ull, bits = tris * static_cast<uint64_t>(words) * 4;
		pend p{}; p.me = me; p.tris = tris; p.at_index = a; p.at_bits = a + b; p.use = { tris, level, VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT };
		me->omm_in = sn.geo.get(a + b + bits + 256, limit); if (!me->omm_in) { me->omm_state = 3; break; }
		p.base = (sn.geo.addr(me->omm_in) + 255) & ~255ull;
		VkMicromapBuildInfoEXT m{}; m.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_INFO_EXT; m.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT; m.flags = VK_BUILD_MICROMAP_PREFER_FAST_TRACE_BIT_EXT; m.mode = VK_BUILD_MICROMAP_MODE_BUILD_EXT;
		m.usageCountsCount = 1; m.pUsageCounts = &ps.emplace_back(p).use; m.data.deviceAddress = p.base + p.at_bits; m.triangleArray.deviceAddress = p.base; m.triangleArrayStride = 8;
		VkMicromapBuildSizesInfoEXT sz{}; sz.sType = VK_STRUCTURE_TYPE_MICROMAP_BUILD_SIZES_INFO_EXT; vkomm.sizes(gpu.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &m, &sz);
		const uint64_t sc = (sz.buildScratchSize + 255) & ~255ull;
		if (!sz.micromapSize || scratch + sc > SCRATCH) { ps.pop_back(); sn.geo.put(me->omm_in); me->omm_in = {}; if (ps.empty()) me->omm_state = 3; break; }
		me->omm_mem = sn.as.get(sz.micromapSize, limit);
		VkMicromapCreateInfoEXT ci{}; ci.sType = VK_STRUCTURE_TYPE_MICROMAP_CREATE_INFO_EXT; ci.buffer = me->omm_mem ? sn.as.buffer(me->omm_mem) : nullptr; ci.offset = me->omm_mem.off; ci.size = sz.micromapSize; ci.type = VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT;
		if (!me->omm_mem || vkomm.create(gpu.dev, &ci, nullptr, &me->mm) < 0) { ps.pop_back(); omm_free(*me); me->omm_state = 3; continue; }
		m.dstMicromap = me->mm; m.scratchData.deviceAddress = sn.scratch.addr + scratch; scratch += sc; mb.push_back(m);
		budget -= std::min<uint64_t>(budget, tris);
	}
	sn.omm_wanted.erase(sn.omm_wanted.begin(), sn.omm_wanted.begin() + i);
	if (ps.empty()) return;
	full_barrier(cb); set_bind(cb, ring, SETS - 1, P_OMM);
	for (const pend &p : ps)
	{
		const mesh_key &k = p.me->key; const uint64_t uv = sn.geo.addr(k.uv_ok == 2 ? p.me->a : p.me->v) + k.uv;
		const struct { uint64_t ib, uv, out; uint32_t kind, stride, slot, tris; float lim; uint32_t level, at_index, at_bits; } c{ k.isize ? sn.geo.addr(p.me->i) : 0, uv, p.base,
			(k.isize == 2 ? 1u : 0u) | (k.uvfmt ? 2u : 0u) | (k.isize ? 0u : 8u), k.uv_ok == 2 ? k.va_stride : k.stride, p.me->omm_tex, p.tris, p.me->omm_cut == 2 ? 0.35f : 0.0001f, level, static_cast<uint32_t>(p.at_index), static_cast<uint32_t>(p.at_bits) };
		static_assert(sizeof(c) <= 64);
		vkCmdPushConstants(cb, px.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c); vkCmdDispatch(cb, (p.tris * words + 63) / 64, 1, 1);
	}
	full_barrier(cb); vkomm.build(cb, static_cast<uint32_t>(mb.size()), mb.data()); full_barrier(cb);
	std::vector<build_job> jobs;
	for (pend &p : ps)
	{
		mesh *const me = p.me; build_job j{}; j.in = mesh_input(me); j.me = me;
		p.tri.sType = VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_TRIANGLES_OPACITY_MICROMAP_EXT; p.tri.indexType = VK_INDEX_TYPE_UINT32; p.tri.indexBuffer.deviceAddress = p.base + p.at_index; p.tri.indexStride = 4;
		p.tri.usageCountsCount = 1; p.tri.pUsageCounts = &p.use; p.tri.micromap = me->mm; j.in.g.geometry.triangles.pNext = &p.tri;
		const auto size = as_sizes(j.in); j.scratch = size.buildScratchSize;
		if (j.scratch + 256 > SCRATCH || !(me->omm_as = sn.as.get(size.accelerationStructureSize, limit)) || !(j.as = me->blas_omm = blas_make(sn.as.buffer(me->omm_as), me->omm_as.off, size.accelerationStructureSize, me->blas_omm_addr))) { omm_free(*me); me->omm_state = 3; continue; }
		jobs.push_back(j); me->omm_state = 2; me->omm_view = sn.tex[me->omm_tex].view; ++sn.n_omm;
	}
	if (!jobs.empty()) build_all(cb, jobs);
}

// A list of the game with the lighting in it is about to be sent: ours goes first.
static void scene_submit(command_queue *q, scene_cl *d)
{
	if (!sn.tried) scene_make(q->get_device());
	if (!sn.ok) { sn.pending.clear(); sn.crowd_pending.clear(); return; }
	LARGE_INTEGER t0, t1, fr; QueryPerformanceCounter(&t0); QueryPerformanceFrequency(&fr); LARGE_INTEGER tp = t0;
	const auto part = [&](int i) { LARGE_INTEGER t; QueryPerformanceCounter(&t); sn.part[i] = sn.part[i] * 0.95 + 0.05 * (t.QuadPart - tp.QuadPart) * 1000.0 / fr.QuadPart; tp = t; };
	own_scope own;
	const uint64_t now = sn.n + 1; frame_slot &s = sn.slot[now % RING]; const uint32_t ring = static_cast<uint32_t>(now % RING);
	// the frames that are finished, oldest first
	for (uint64_t k = now > RING ? now - RING : 1; k < now; ++k)
	{
		frame_slot &o = sn.slot[k % RING];
		if (!o.busy || o.frame != k) continue;
		if (&o == &s) { if (vkWaitForFences(gpu.dev, 1, &o.fence, 1u, 1000000000ull) != VK_SUCCESS) { sn.pending.clear(); return; } }
		else if (vkGetFenceStatus(gpu.dev, o.fence) != VK_SUCCESS) break;
		scene_learn(o);
	}
	sn.n = now; part(0);
	s.draw_mesh.clear(); s.draw_tex.clear(); s.draw_kind.clear();
	{ std::lock_guard<std::mutex> l(g_learn_m); s.f = g_learned.f; }
	scene_bury(now);
	const VkCommandBuffer cb = s.cb;
	auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO); bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
	if (vkBeginCommandBuffer(cb, &bi) < 0) { sn.pending.clear(); return; }
	full_barrier(cb); time_begin(cb, ring, T_SCENE);

	// ---- structures built a few frames ago: into just the room they need ----
	if (!s.pack.empty())
	{
		std::vector<uint64_t> sz(s.pack.size()); bool any = false;
		if (vkGetQueryPoolResults(gpu.dev, sn.packs, ring * PACKS, static_cast<uint32_t>(sz.size()), sz.size() * 8, sz.data(), 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS) for (size_t i = 0; i < sz.size(); ++i)
		{
			mesh *const me = s.pack[i]; if (!me || me->state != M_READY || !me->blas || !sz[i] || sz[i] + 4096 > me->as.size) continue;
			span to = sn.as.get(sz[i], static_cast<uint64_t>(cfg.scene_mb) << 20); if (!to) break;
			uint64_t addr = 0; const VkAccelerationStructureKHR as = blas_make(sn.as.buffer(to), to.off, sz[i], addr); if (!as) { sn.as.put(to); break; }
			auto c = vk_struct<VkCopyAccelerationStructureInfoKHR>(VK_STRUCTURE_TYPE_COPY_ACCELERATION_STRUCTURE_INFO_KHR); c.src = me->blas; c.dst = as; c.mode = VK_COPY_ACCELERATION_STRUCTURE_MODE_COMPACT_KHR; vkCmdCopyAccelerationStructureKHR(cb, &c);
			sn.saved += me->as.size - to.size; if (getenv("CLAUDETRACING_TEST")) logf("[scene] packed %llu -> %llu bytes", static_cast<ull>(me->as.size), static_cast<ull>(to.size)); g_old_as.push_back({ now, me->blas, me->as }); me->blas = as; me->blas_addr = addr; me->as = to; any = true;
		}
		s.pack.clear(); if (any) full_barrier(cb);
	}

	// ---- copies out of the game's buffers ----
	std::vector<build_job> jobs;
	if (!sn.sphere_built && sn.sphere.b)
	{
		sn.sphere_built = true; const uint64_t ib = sn.sphere.addr + ((sn.sphere_verts * 12ull + 255) & ~255ull);
		build_job j{}; j.in = as_mesh(sn.sphere.addr, sn.sphere_verts, 12, VK_FORMAT_R32G32B32_SFLOAT, ib, sn.sphere_tris * 3, VK_INDEX_TYPE_UINT32, true); const auto size = as_sizes(j.in); j.scratch = size.buildScratchSize;
		if (j.scratch + 256 <= SCRATCH && buf_make(sn.sphere_mem, size.accelerationStructureSize, MEM_GPU, sn.as.usage) && (sn.sphere_as = blas_make(sn.sphere_mem.b, 0, size.accelerationStructureSize, sn.sphere_addr)) != nullptr) { j.as = sn.sphere_as; full_barrier(cb); build_all(cb, { j }); full_barrier(cb); }
		else sn.sphere_addr = 0;
	}
	const uint64_t full = static_cast<uint64_t>(cfg.scene_tris) * 1000, limit = static_cast<uint64_t>(cfg.scene_mb) << 20; uint64_t budget = full, rows = 0;
	uint32_t waiting = 0;
	// what the picture shows comes first, should there be too much
	std::stable_partition(sn.pending.begin(), sn.pending.end(), [](const sdraw &x) { return x.kind == K_MAIN; });
	{
		std::shared_lock<std::shared_mutex> lock(g_res_m);
		int far_end = 0; for (const int o : { s.f.inv_proj, s.f.inv_view, s.f.view_pos, s.f.clip, s.f.sun_dir, s.f.sun_col, s.f.vp, s.f.prev_vp, s.f.dejitter, s.f.aa, s.f.probe_blend, s.f.probe_near, s.f.world_up, s.f.offset }) far_end = std::max(far_end, o + 64);
		if (far_end > static_cast<int>(CAM_BYTES) || !buf_can(d->cam, d->cam_off, far_end)) { vkEndCommandBuffer(cb); sn.pending.clear(); return; }
		{ const VkBufferCopy co{ 0, 0, CAM_BYTES }; vkCmdCopyBuffer(cb, sn.cam.b, sn.cam_old.b, 1, &co); full_barrier(cb); }      // the last frame's
		const VkBufferCopy cc{ d->cam_off, 0, std::min<uint64_t>(CAM_BYTES, g_bufs.at(d->cam).size - d->cam_off) }; vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(d->cam), sn.cam.b, 1, &cc);
		std::map<uint64_t, std::vector<VkBufferCopy>> cp; std::unordered_set<uint64_t> twice; const mesh_hash mh;
		for (const sdraw &x : sn.pending)
		{
			if (s.draw_mesh.size() >= MAX_DRAWS) break;
			if (!buf_can(x.cb, x.cb_off + x.o_world, 64) || !twice.insert(x.cb_off * 0x9E3779B97F4A7C15ull ^ x.cb ^ mh(x.key)).second) continue;
			mesh *const me = mesh_of(x, now); const uint64_t at = s.draw_mesh.size() * DRAW_BYTES;
			auto &c = cp[x.cb];
			c.push_back({ x.cb_off + x.o_world, at, 64 });
			if (x.o_flags >= 0 && buf_can(x.cb, x.cb_off + x.o_flags, 16)) c.push_back({ x.cb_off + x.o_flags, at + 64, 16 });
			if (x.key.skinned && x.o_skin >= 0 && buf_can(x.cb, x.cb_off + x.o_skin, 4)) c.push_back({ x.cb_off + x.o_skin, at + 80, 4 });
			if (x.key.skinned && !rows && x.rows && buf_can(x.rows, x.rows_off, 64))
			{
				rows = x.rows; const VkBufferCopy rc{ x.rows_off, 0, std::min<uint64_t>(ROWS_BYTES, g_bufs.at(rows).size - x.rows_off) };
				vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(rows), sn.rows.b, 1, &rc);
			}
			s.draw_mesh.push_back(me); s.draw_kind.push_back(x.kind); s.draw_tex.push_back(tex_slot_of(x.view, now));
			if (me->state != M_NEW) continue;
			const uint64_t tris = me->key.count / 3;
			// Wait a frame: what the game uploads in this very list isn't there yet. One mesh larger than the budget may go alone.
			if (now < me->first + 2 || (tris > budget && budget != full)) { ++waiting; continue; }
			if (mesh_load(cb, me, x, limit, jobs)) budget -= std::min(budget, tris);
		}
		// things drawn in crowds: what is drawn now tells the meshes, the card's lists are still those of the last frame
		std::map<uint64_t, std::vector<VkBufferCopy>> cq; std::unordered_set<uint32_t> asked;
		if (cfg.scene_plants) for (const sdraw &x : sn.crowd_pending)
		{
			auto it = sn.crowd_of.find(x.key);
			if (it == sn.crowd_of.end())
			{
				if (sn.id_rest.empty() || now < sn.id_rest.back().first + 16) continue;
				const uint32_t id = sn.id_rest.back().second; sn.id_rest.pop_back(); auto c = std::make_unique<crowd>(); c->x = x; c->id = id; sn.crowds[id] = std::move(c); it = sn.crowd_of.emplace(x.key, id).first;
			}
			crowd &c = *sn.crowds[it->second];
			if (c.last == now) continue;
			c.last = now; { const mesh_key k = c.x.key; c.x = x; c.x.key = k; }
			if (x.view) c.tex = tex_slot_of(x.view, now);
			if ((!c.placed || (now + c.id) % 64 == 0) && buf_can(x.cb, x.cb_off + x.o_world, 64))
			{
				cq[x.cb].push_back({ x.cb_off + x.o_world, c.id * 128ull, 64 }); s.ask_place.push_back(static_cast<uint16_t>(c.id));
				if (x.o_flags >= 0 && buf_can(x.cb, x.cb_off + x.o_flags, 16)) cq[x.cb].push_back({ x.cb_off + x.o_flags, c.id * 128ull + 64, 16 }); else memset(s.crowd_back.p + c.id * 128ull + 64, 0, 16);
			}
			if (!c.me || c.me->state != M_NEW) continue;
			const uint64_t tris = c.me->key.count / 3;
			if (now < c.me->first + 2 || (tris > budget && budget != full)) { ++waiting; continue; }
			if (mesh_load(cb, c.me, c.x, limit, jobs)) budget -= std::min(budget, tris);
		}
		for (sdraw &x : sn.crowd_last)
		{
			const auto it = sn.crowd_of.find(x.key); const auto there = [](uint64_t h, uint64_t off) { const auto i = g_bufs.find(h); return i != g_bufs.end() && off < i->second.size; };
			if (it == sn.crowd_of.end() || !there(x.args, x.args_off + 20) || !there(x.list, x.list_off) || !there(x.things, x.things_off)) { x.args = 0; continue; }
			if (!sn.crowds[it->second]->me && buf_can(x.args, x.args_off, 20) && asked.insert(it->second).second) { cq[x.args].push_back({ x.args_off, it->second * 128ull + 80, 20 }); s.ask_args.push_back(static_cast<uint16_t>(it->second)); }
		}
		for (const auto &c : cq) vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(c.first), s.crowd_back.b, static_cast<uint32_t>(c.second.size()), c.second.data());
		for (const auto &c : cp) vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(c.first), sn.mats.b, static_cast<uint32_t>(c.second.size()), c.second.data());
	}
	sn.pending.clear(); part(1);

	omm_bake(cb, ring, limit);

	// ---- the objects ----
	rec128 *const recs = reinterpret_cast<rec128 *>(s.up.p); uint32_t n = 0, kept = 0;
	const auto rec_of = [&](const mesh *me, uint32_t draw, uint64_t blas, uint32_t tex)
	{
		rec128 r{}; const mesh_key &k = me->key; const uint64_t ib = k.isize ? sn.geo.addr(me->i) : 0, uv = sn.geo.addr(k.uv_ok == 2 ? me->a : me->v) + k.uv;
		r.draw = draw; r.mask = k.pad ? 0xFF : 0xEF; memcpy(r.blas, &blas, 8); memcpy(r.ib, &ib, 8); memcpy(r.uv, &uv, 8);      // mask 0x10: the ground alone, for rays that look for it
		r.tex = k.uv_ok ? tex : ~0u; r.flags = (k.isize == 2 ? 1u : 0u) | (k.uvfmt ? 2u : 0u) | (k.isize ? 0u : 8u); r.stride = k.uv_ok == 2 ? k.va_stride : k.stride; r.limit = 0.35f; { const uint64_t at = k.skinned ? 0 : sn.geo.addr(me->v) + k.pos; memcpy(r.vb, &at, 8); r.slot = me->slot; r.vstride = k.stride; r.vform = k.pfmt; }
		if (cfg.omm && blas == me->blas_addr && me->omm_state == 2 && r.tex == me->omm_tex && r.tex < sn.tex.size() && sn.tex[r.tex].view == me->omm_view) { memcpy(r.blas, &me->blas_omm_addr, 8); r.pad[1] = me->omm_cut; }      // the one with the texture's micromap (shaders/inst.hlsl)
		return r;
	};
	uint32_t extra = 0, n_skinned = 0; sn.rec_ids.clear();
	for (uint32_t i = 0; i < s.draw_mesh.size(); ++i) if (mesh *const me = s.draw_mesh[i]; me->key.skinned) { if (me->counted != now) { me->counted = now; me->in_main = me->in_other = 0; } ++(s.draw_kind[i] == K_MAIN ? me->in_main : me->in_other); }
	struct skin_job { const mesh *me; uint32_t draw; uint64_t out; }; std::vector<skin_job> skins; std::vector<build_job> skin_builds; std::unordered_map<const mesh *, uint32_t> nth;
	for (uint32_t i = 0; i < s.draw_mesh.size() && n < MAX_REC - MAX_IM; ++i)
	{
		mesh *const me = s.draw_mesh[i];
		if (me->state != M_READY || (s.draw_kind[i] != K_MAIN && (!me->key.skinned || extra >= 512 || (s.draw_kind[i] == K_PROBE && !cfg.scene_probe)))) continue;      // characters out of view come from the other passes
		uint64_t blas = me->blas_addr, skin_out = 0;
		if (me->key.skinned)
		{
			if (!cfg.scene_skin || !rows) continue;
			const bool other = s.draw_kind[i] != K_MAIN; const uint32_t at = nth[reinterpret_cast<const mesh *>(reinterpret_cast<uintptr_t>(me) + (other ? 1 : 0))]++;
			if (other && me->twice_main == me->in_main && me->twice.size() == me->in_other && me->twice[at]) continue;      // in the picture already: these are only its shadow passes
			const uint64_t key = (reinterpret_cast<uint64_t>(me) ^ (other ? 0x5555ull << 48 : 0)) * 0x9E3779B97F4A7C15ull + at;
			skin_slot &k = sn.skins[key]; const VkIndexType it = me->key.isize == 2 ? VK_INDEX_TYPE_UINT16 : VK_INDEX_TYPE_UINT32;
			build_job j{}; if (!k.blas || !k.me)
			{
				j.in = as_mesh(1024, me->verts, 12, VK_FORMAT_R32G32B32_SFLOAT, 1024, me->key.count / 3 * 3, it, false); j.in.g.flags = VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR; j.in.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR;
				const auto size = as_sizes(j.in); if (size.buildScratchSize + 256 > SCRATCH) { sn.skins.erase(key); continue; }
				k.me = me; k.built = 0; k.v = sn.geo.get(static_cast<uint64_t>(me->verts) * 12 + 16, limit); k.as = sn.as.get(size.accelerationStructureSize, limit); if (k.v && k.as) k.blas = blas_make(sn.as.buffer(k.as), k.as.off, size.accelerationStructureSize, k.addr);
				if (!k.blas) { sn.geo.put(k.v); sn.as.put(k.as); sn.skins.erase(key); continue; }
				k.out = sn.geo.addr(k.v);
			}
			k.used = now; ++n_skinned;
			// near ones take their pose every frame, far ones every second, fourth, eighth: nobody sees it in a shadow or a reflection
			const uint32_t every = (me->skin_d < 25 ? 1u : me->skin_d < 60 ? 2u : me->skin_d < 150 ? 4u : 8u) * (other ? 2 : 1);
			if (!k.built || now - k.built >= every)
			{
				k.built = now; j.in = as_mesh(k.out, me->verts, 12, VK_FORMAT_R32G32B32_SFLOAT, sn.geo.addr(me->i), me->key.count / 3 * 3, it, false);
				j.in.g.flags = VK_GEOMETRY_NO_DUPLICATE_ANY_HIT_INVOCATION_BIT_KHR; j.in.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_BUILD_BIT_KHR; j.scratch = as_sizes(j.in).buildScratchSize; j.as = k.blas;
				skin_builds.push_back(j); skins.push_back({ me, i, k.out });
			}
			blas = k.addr; skin_out = k.out;
		}
		recs[n++] = rec_of(me, i, blas, s.draw_tex[i]); sn.rec_ids.push_back({ 0, me }); if (me->key.skinned) { memcpy(recs[n - 1].vb, &skin_out, 8); recs[n - 1].vstride = 12; recs[n - 1].vform = 1; }
		if (cfg.drop_stale && me->ghost_until > now && !me->key.pad) recs[n - 1].mask = 0;
		if (s.draw_kind[i] != K_MAIN) { recs[n - 1].mask = 2; ++extra; }
		if (me->key.skinned) recs[n - 1].flags |= 4;      // only for light: your own body must not shade what your eyes look at
	}
	const uint32_t drawn = n;
	if (cfg.scene_keep)
	{
		std::lock_guard<std::mutex> lock(sn.tex_m); const uint64_t newest = sn.learned_frame;
		for (const auto &kv : sn.objs)
		{
			const sobj &o = kv.second;
			if (n >= MAX_REC - MAX_IM) break;
			if (o.me->state != M_READY || !o.me->blas_addr || (o.probe ? !cfg.scene_probe : o.last >= newest)) continue;
			if (o.seen < (o.probe ? 3u : 4u)) continue;      // moves, or was only just seen
			if (o.probe) { const auto g = sn.groups.find(o.group); if (g != sn.groups.end() && g->second.last_main && g->second.last_main + 600 > newest) continue; }   // there in full detail
			const bool alpha = (o.flags & 5) == 5;
			if (alpha && (o.tex >= TEX_SLOTS || !sn.tex[o.tex].alive)) continue;
			rec128 r = rec_of(o.me, ~0u, o.me->blas_addr, o.tex); memcpy(r.m, o.m, 48); r.alpha = alpha; r.limit = o.flags & 16 ? 0.35f : 0.0001f;
			if (alpha) { sn.tex[o.tex].used = now; omm_want(o.me, o.tex, o.flags); }
			o.me->last = now; recs[n++] = r; sn.rec_ids.push_back({ kv.first, nullptr }); ++kept;
		}
	}
	part(2);
	uint32_t nt = 0; for (uint32_t i = 0; i < n; ++i) nt += recs[i].mask == 0xFF; sn.n_terrain = nt; sn.terrain = nt > 0;
	// planets and moons: their place and size are read on the card, from the game's own numbers (shaders/inst.hlsl)
	if (cfg.planets && sn.sphere_addr && s.f.planet >= 0 && s.f.planet + 16 <= static_cast<int>(CAM_BYTES) && n + 7 < MAX_REC - MAX_IM)
		for (uint32_t k = 0; k < 7; ++k)
		{
			if (k < 6 && (s.f.planets < 0 || s.f.planets + 96 > static_cast<int>(CAM_BYTES))) continue;
			rec128 r{}; r.draw = ~0u; r.mask = 0x07; memcpy(r.blas, &sn.sphere_addr, 8); const uint64_t ib = sn.sphere.addr + ((sn.sphere_verts * 12ull + 255) & ~255ull); memcpy(r.ib, &ib, 8); memcpy(r.vb, &sn.sphere.addr, 8);
			r.tex = ~0u; r.flags = 0; r.stride = 12; r.vstride = 12; r.vform = 1; r.limit = 0.35f; r.pad[0] = k + 1; recs[n++] = r;
		}
	// the meshes of crowds: records behind those of the objects, instances are made on the card
	uint32_t n_rec = n, n_jobs = 0; uint32_t *const map = reinterpret_cast<uint32_t *>(s.jobs.p); const sdraw *lists = nullptr; memset(map, 0xFF, MAX_IM * 4); sn.n_crowds = 0;
	if (cfg.scene_plants)
	{
		const uint64_t keep = static_cast<uint64_t>(cfg.scene_keep ? cfg.keep_seconds * sn.fps : 2);
		for (uint32_t i = 1; i < MAX_IM; ++i)
		{
			crowd *const c = sn.crowds[i].get(); if (!c) continue;
			if (now - c->last > (c->me ? keep + 60 : 600)) { crowd_drop(i, now); continue; }
			map[i] = ~1u; if (!c->me || c->me->state != M_READY || !c->placed || !c->me->blas_addr) continue;
			rec128 r = rec_of(c->me, ~0u, c->me->blas_addr, c->tex); memcpy(r.m, c->m, 48); r.alpha = (c->flags & 5) == 5; r.limit = c->flags & 16 ? 0.35f : 0.0001f;
			if (r.alpha) { std::lock_guard<std::mutex> lock(sn.tex_m); if (c->tex >= TEX_SLOTS || !sn.tex[c->tex].alive) continue; sn.tex[c->tex].used = now; omm_want(c->me, c->tex, c->flags); }
			c->me->last = now; map[i] = n_rec; recs[n_rec++] = r; ++sn.n_crowds;
		}
		for (const sdraw &x : sn.crowd_last)
		{
			const auto it = sn.crowd_of.find(x.key); if (!x.args || it == sn.crowd_of.end() || n_jobs >= MAX_IM) continue;
			if (!lists) lists = &x; else if (lists->args != x.args || lists->list != x.list || lists->things != x.things || lists->things_off != x.things_off) continue;
			const uint32_t j[4] = { static_cast<uint32_t>(x.args_off), static_cast<uint32_t>(x.list_off), it->second, x.kind == K_MAIN ? 1u : 0u }; memcpy(map + MAX_IM + n_jobs++ * 4, j, 16);
		}
	}
	// what the game's list itself will look at, once its own card work has chosen the things (shaders/plants.hlsl, effects.hpp fx_trace)
	if (cfg.scene_plants && d->plant_jobs && d->injected)
	{
		uint8_t *const at = sn.plant_in.p + (d->ring % RING) * static_cast<uint64_t>(PLANT_IN); uint32_t nj = 0;
		for (const sdraw &x : d->crowds)
		{
			if (nj >= d->plant_jobs) break;
			if (x.args != d->pl_args || x.list != d->pl_list || x.things != d->pl_things || x.things_off != d->pl_things_off) continue;
			const auto it = sn.crowd_of.find(x.key); if (it == sn.crowd_of.end()) continue;
			const uint32_t j[4] = { static_cast<uint32_t>(x.args_off), static_cast<uint32_t>(x.list_off), it->second, x.kind == K_MAIN ? 1u : 0u }; memcpy(at + 16384 + nj++ * 16ull, j, 16);
		}
		const uint32_t h[2] = { static_cast<uint32_t>(now), nj }; memcpy(at, h, 8);
		if (!lists && nj) lists = &d->crowds.front();
	}
	const uint32_t cap = !lists ? 0 : std::min((sn.n_plants + sn.n_plants / 4 + 4096) & ~1023u, MAX_PLANTS);
	if (n_rec) { const VkBufferCopy c{ 0, 0, n_rec * static_cast<uint64_t>(REC) }; vkCmdCopyBuffer(cb, s.up.b, sn.recs.b, 1, &c); }
	full_barrier(cb);

	// ---- builds ----
	params_t pr{}; pr.o2[2] = drawn; pr.o2[3] = n; pr.o0[2] = static_cast<uint32_t>(std::max(s.f.view_pos, 0)); pr.o1[0] = static_cast<uint32_t>(std::max(s.f.sun_dir, 0)); pr.o1[1] = static_cast<uint32_t>(std::max(s.f.sun_col, 0)); pr.o1[2] = static_cast<uint32_t>(std::max(s.f.prev_vp, 0)); pr.step = static_cast<uint32_t>(now); pr.known = static_cast<uint32_t>(sn.learned_frame); { const int o4[3] = { s.f.planet, s.f.planets, s.f.fog_fade }; for (int i = 0; i < 3; ++i) pr.o4[i] = o4[i] >= 0 && o4[i] + 96 <= static_cast<int>(CAM_BYTES) ? static_cast<uint32_t>(o4[i]) : 0u; } uint32_t wide; { std::lock_guard<std::mutex> l(g_learn_m); wide = g_learned.w; }
	const float drop = s.f.view_pos >= 0 && sn.fov[0] > 0 && wide ? cfg.lod_px * sn.lod * 2 / (sn.fov[0] * wide) : 0; pr.lod_drop = drop;
	set_write(ring, SETS - 1, &pr, sizeof(pr), {}, { { 23, reinterpret_cast<uint64_t>(sn.cam_old.b), 0, VK_WHOLE_SIZE } });
	if (!sn.cleared) { vkCmdFillBuffer(cb, sn.cam.b, CAM_BYTES, VK_WHOLE_SIZE, 0); full_barrier(cb); }
	if (sn.cut) { sn.cut = false; vkCmdFillBuffer(cb, sn.store.b, 0, VK_WHOLE_SIZE, 0); }      // somewhere else altogether: the light there is another
	if (s.f.prev_vp >= 0 && s.f.view_pos >= 0) { set_bind(cb, ring, SETS - 1, P_ORIGIN); vkCmdDispatch(cb, 1, 1, 1); full_barrier(cb); }
	if (!jobs.empty())
	{
		for (const build_job &j : jobs) if (j.me->slot) vkCmdFillBuffer(cb, sn.recs.b, MAX_REC * static_cast<uint64_t>(REC) + j.me->slot * 32ull, 32, 0);
		full_barrier(cb); build_all(cb, jobs); set_bind(cb, ring, SETS - 1, P_MEASURE);
		for (const build_job &j : jobs) if (j.me->slot)
		{
			const mesh_key &k = j.me->key; const struct { uint64_t at, list; uint32_t n, stride, form, slot; } c{ sn.geo.addr(j.me->v) + k.pos, k.isize ? sn.geo.addr(j.me->i) : 0, k.count, k.stride, (k.pfmt ? 1u : 0u) | (k.isize == 2 ? 2u : k.isize ? 4u : 0u), j.me->slot };
			vkCmdPushConstants(cb, px.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c); vkCmdDispatch(cb, std::min((c.n + 63) / 64, 4096u), 1, 1);
		}
		if (cfg.lod_compact && sn.packs)
		{
			std::vector<VkAccelerationStructureKHR> as; for (const build_job &j : jobs) if (as.size() < PACKS && (j.in.flags & VK_BUILD_ACCELERATION_STRUCTURE_ALLOW_COMPACTION_BIT_KHR)) { as.push_back(j.as); s.pack.push_back(j.me); }
			if (!as.empty()) { const uint32_t q = ring * PACKS, c = static_cast<uint32_t>(as.size()); vkCmdResetQueryPool(cb, sn.packs, q, c); vkCmdWriteAccelerationStructuresPropertiesKHR(cb, c, as.data(), VK_QUERY_TYPE_ACCELERATION_STRUCTURE_COMPACTED_SIZE_KHR, sn.packs, q); }
		}
		full_barrier(cb);
	}
	if (!skins.empty())
	{
		set_bind(cb, ring, SETS - 1, P_SKIN);
		for (const skin_job &k : skins)
		{
			const mesh_key &m = k.me->key; const uint64_t src = sn.geo.addr(k.me->v), aux = k.me->a ? sn.geo.addr(k.me->a) : src; const uint32_t st = k.me->a ? m.va_stride : m.stride;
			const struct { uint64_t src, joints, weights, dst; uint32_t n, stride, js, ws, jf, wf, pf, draw; } c{ src + m.pos, aux + m.joint, aux + m.weight, k.out, k.me->verts, m.stride, st, st, m.jfmt, m.wfmt, m.pfmt, k.draw };
			static_assert(sizeof(c) == 64);
			vkCmdPushConstants(cb, px.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 64, &c); vkCmdDispatch(cb, (k.me->verts + 63) / 64, 1, 1);
		}
		full_barrier(cb); build_all(cb, skin_builds);
	}
	if (!sn.cleared) { sn.cleared = true; vkCmdFillBuffer(cb, sn.table.b, 0, VK_WHOLE_SIZE, 0); vkCmdFillBuffer(cb, sn.newest.b, 0, VK_WHOLE_SIZE, 0); vkCmdFillBuffer(cb, sn.store.b, 0, VK_WHOLE_SIZE, 0); }
	if (cap) { vkCmdFillBuffer(cb, sn.vkinst.b, n * 64ull, cap * 64ull, 0); full_barrier(cb); }
	set_bind(cb, ring, SETS - 1, P_INST); vkCmdDispatch(cb, (n + 63) / 64, 1, 1);
	if (cap)
	{
		set_write(ring, SETS - 2, &pr, sizeof(pr), {}, { { 21, lists->list, 0, VK_WHOLE_SIZE }, { 22, lists->things, 0, VK_WHOLE_SIZE }, { 26, lists->args, 0, VK_WHOLE_SIZE }, { 23, reinterpret_cast<uint64_t>(sn.table.b), 0, VK_WHOLE_SIZE }, { 24, reinterpret_cast<uint64_t>(sn.newest.b), 0, VK_WHOLE_SIZE }, { 25, reinterpret_cast<uint64_t>(s.jobs.b), 0, VK_WHOLE_SIZE } });
		const struct { uint32_t n_jobs, frame, base, cap, keep, hidden; float range; uint32_t o_vp, o_eye, o_offset, things_at; float drop; } c{ n_jobs, static_cast<uint32_t>(now), n, cap, static_cast<uint32_t>(cfg.scene_keep ? cfg.keep_seconds * sn.fps : 2),
			static_cast<uint32_t>(cfg.hidden_seconds * sn.fps / 4), cfg.plant_range, static_cast<uint32_t>(s.f.vp), static_cast<uint32_t>(s.f.view_pos), static_cast<uint32_t>(std::max(s.f.offset, 0)), static_cast<uint32_t>(lists->things_off), drop };
		set_bind(cb, ring, SETS - 2, P_PLANT_ADD); vkCmdPushConstants(cb, px.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c); if (n_jobs && !cfg.plants_in_list) vkCmdDispatch(cb, n_jobs, 16, 1); full_barrier(cb);
		vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, px.pipe[P_PLANT_EMIT]); vkCmdDispatch(cb, PLANT_TABLE / 64, 1, 1);
	}
	sn.crowd_last.swap(sn.crowd_pending); sn.crowd_pending.clear();
	full_barrier(cb);
	const as_input scene = as_scene(sn.vkinst.addr, n + cap);
	as_build(cb, { { &scene, { reinterpret_cast<uint64_t>(sn.tlas) }, sn.scratch.addr } });
	full_barrier(cb);
	if (const uint64_t nd = s.draw_mesh.size()) { const VkBufferCopy c{ 0, 0, nd * DRAW_BYTES }; vkCmdCopyBuffer(cb, sn.mats.b, s.back.b, 1, &c); }
	const VkBufferCopy c1{ 0, MAX_DRAWS * DRAW_BYTES, CAM_BYTES }, c2{ 0, MAX_DRAWS * DRAW_BYTES + CAM_BYTES, 64 };
	constexpr uint64_t MARKS = MAX_REC * static_cast<uint64_t>(REC) + MAX_SLOT * 32ull; s.marks.swap(sn.mark_ids); sn.mark_ids.swap(sn.rec_ids);      // the marks on the card are those of the frame before
	if (!s.marks.empty()) { const VkBufferCopy cm{ MARKS, MAX_DRAWS * DRAW_BYTES + CAM_BYTES + 64, s.marks.size() * 4 }; vkCmdCopyBuffer(cb, sn.recs.b, s.back.b, 1, &cm); }
	vkCmdCopyBuffer(cb, sn.cam.b, s.back.b, 1, &c1); vkCmdCopyBuffer(cb, sn.stats.b, s.back.b, 1, &c2);     // the check counts of the frame before
	full_barrier(cb); time_end(cb, ring, T_SCENE); vkCmdFillBuffer(cb, sn.stats.b, 0, 256, 0); vkCmdFillBuffer(cb, sn.recs.b, MARKS, MAX_REC * 4ull, 0); full_barrier(cb);
	vkEndCommandBuffer(cb); vkResetFences(gpu.dev, 1, &s.fence);
	auto si = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO); si.commandBufferCount = 1; si.pCommandBuffers = &cb;
	if (vkQueueSubmit(reinterpret_cast<VkQueue>(q->get_native()), 1, &si, s.fence) < 0) { logf("[scene] The card refused the work: switched off."); sn.ok = false; sn.ready = false; return; }
	s.frame = now; s.busy = true; sn.ready = true;
	sn.n_inst = n; sn.n_kept = kept; sn.n_skin = n_skinned; sn.n_posed = static_cast<uint32_t>(skins.size()); sn.n_mesh = static_cast<uint32_t>(sn.meshes.size()); sn.n_wait = waiting; sn.n_extra = extra; sn.n_known = static_cast<uint32_t>(sn.objs.size());
	part(3); QueryPerformanceCounter(&t1); sn.ms = sn.ms * 0.95 + 0.05 * (t1.QuadPart - t0.QuadPart) * 1000.0 / fr.QuadPart;
}
