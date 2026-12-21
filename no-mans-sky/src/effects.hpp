// Follows the game's lists for the scene, and puts the traced effects into its lighting:
//   before its ambient light pass: rays, smoothing, then the occlusion channel of the materials
//   before the pass after that:    sun shadows into the sunlight buffer, which the game adds to the picture later
//   around its lamp pass:          what that pass adds is multiplied by the part of the lamps that is in sight; then the light in the air
// Which pass is which is told by the targets and by the names in the shaders, never by fixed numbers.
#pragma once
#include "rr.hpp"

#pragma warning(disable : 4201)
static constexpr int FX_IMGS = 25;
// bounce light and reflections: made when they are first used
static constexpr int GI_IMGS = 27;
static struct
{
	union { gimg all[GI_IMGS]; struct { gimg a[2], b[2], c[2], shift[3], dup, now, hist[2], len[2], rnow, rhist[2], rlen[2], lit, tmp[2], rtmp[2], sd, ss; }; };
	uint32_t w, h, last; bool fresh;
} gi;
static_assert(sizeof(gi.all) == sizeof(gimg) * GI_IMGS);
static struct
{
	union { gimg all[FX_IMGS]; struct { gimg geo[2], raw, hist[2], tmp[2], lraw, lhist[2], before, vraw, vhist[2], vtmp[2], vlen[2], fraw, fhist[2], ftmp[2], flen[2]; }; };      // from vraw on half as large
	uint32_t w, h; bool fresh; uint32_t n;
} fx;
static_assert(sizeof(fx.all) == sizeof(gimg) * FX_IMGS);
struct old_images { std::vector<gimg> i; uint64_t frame; };
static std::vector<old_images> g_old_imgs;
static std::mutex g_fx_m;
static std::atomic<uint32_t> g_fx_count{ 0 };

static void fx_retire()
{
	old_images o{}; o.i.assign(fx.all, fx.all + FX_IMGS); o.i.insert(o.i.end(), gi.all, gi.all + GI_IMGS); o.frame = sn.n;
	if (fx.geo[0].i || gi.a[0].i) g_old_imgs.push_back(o);
	const uint32_t n = fx.n; memset(&fx, 0, sizeof(fx)); memset(&gi, 0, sizeof(gi)); fx.n = n;
	for (size_t i = 0; i < g_old_imgs.size(); ) if (sn.n - g_old_imgs[i].frame > RING * 2) { for (gimg &g : g_old_imgs[i].i) img_free(g); g_old_imgs.erase(g_old_imgs.begin() + i); } else ++i;
}
// The window's pictures go: at the end that is the last moment our Vulkan calls still get through. On a change of size it only costs a hitch.
static void s_destroy_swapchain(swapchain *sc_, bool resize)
{
	if (resize || !gpu.dev || gpu.dev != reinterpret_cast<VkDevice>(sc_->get_device()->get_native())) return;
	std::lock_guard<std::mutex> lock(g_fx_m); if (!rr.h) return;
	own_scope own; vkDeviceWaitIdle(gpu.dev); rr_drop(true); NVSDK_NGX_VULKAN_Shutdown1(gpu.dev); rr.asked = false;
}
static void fx_forget()      // see scene_forget
{
	std::lock_guard<std::mutex> lock(g_fx_m); g_old_imgs.clear(); memset(&fx, 0, sizeof(fx)); memset(&gi, 0, sizeof(gi)); nrd_drop(false); rr_drop(false);
	std::lock_guard<std::mutex> l2(g_learn_m); g_learned = {}; g_motion_v = g_orig_v = 0;
}
static bool fx_size(uint32_t w, uint32_t h)
{
	if (fx.w == w && fx.h == h) return true;
	fx_retire();
	const VkFormat f4 = VK_FORMAT_R32G32B32A32_SFLOAT, h4 = VK_FORMAT_R16G16B16A16_SFLOAT;
	for (int i = 0; i < FX_IMGS; ++i) { const bool half = i >= 11; if (!img_make(fx.all[i], half ? (w + 1) / 2 : w, half ? (h + 1) / 2 : h, i < 2 ? f4 : h4)) return false; }
	fx.w = w; fx.h = h; fx.fresh = true;
	logf("[effects] %ux%u.", w, h);
	return true;
}

static bool gi_size(uint32_t w, uint32_t h)
{
	if (gi.w == w && gi.h == h) return true;
	const VkFormat f4 = VK_FORMAT_R32G32B32A32_SFLOAT, h4 = VK_FORMAT_R16G16B16A16_SFLOAT;
	for (int i = 0; i < GI_IMGS; ++i) if (!img_make(gi.all[i], w, h, i < 2 ? f4 : i < 4 ? h4 : i < 6 ? VK_FORMAT_R32G32B32A32_UINT : i < 9 ? VK_FORMAT_R32G32_UINT : i == 9 ? VK_FORMAT_R16_SFLOAT : h4)) { for (gimg &g : gi.all) img_free(g); memset(&gi, 0, sizeof(gi)); return false; }
	gi.w = w; gi.h = h; gi.fresh = true; return true;
}

static VkImageLayout layout_of(uint32_t u, VkImageLayout other)
{
	if (u == static_cast<uint32_t>(resource_usage::render_target)) return VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
	if (u == static_cast<uint32_t>(resource_usage::general) || u == static_cast<uint32_t>(resource_usage::unordered_access)) return VK_IMAGE_LAYOUT_GENERAL;
	if (u & static_cast<uint32_t>(resource_usage::shader_resource)) return VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
	return other;
}
static bool tex_writable(uint64_t t) { tex_info i; return tex_get(t, i) && (static_cast<uint32_t>(i.usage) & static_cast<uint32_t>(resource_usage::unordered_access)); }
static VkDescriptorImageInfo mine(const gimg &g) { return { nullptr, g.v, VK_IMAGE_LAYOUT_GENERAL }; }
static VkDescriptorImageInfo game(uint64_t v, bool write = false) { return { nullptr, reinterpret_cast<VkImageView>(v), write ? VK_IMAGE_LAYOUT_GENERAL : VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL }; }

static params_t fx_params(const learned_t &L)
{
	params_t p{}; const shader_facts &f = L.f;
	const int o[12] = { f.inv_proj, f.inv_view, f.view_pos, f.clip, f.sun_dir, f.sun_col, f.prev_vp, f.vp, f.dejitter, f.aa, 0, 0 };
	for (int i = 0; i < 4; ++i) { p.o0[i] = std::max(o[i], 0); p.o1[i] = std::max(o[4 + i], 0); } p.o2[0] = std::max(o[8], 0); p.o2[1] = std::max(o[9], 0); p.o2[2] = fx.n;
	p.size[0] = L.w; p.size[1] = L.h; p.half_size[0] = (L.w + 1) / 2; p.half_size[1] = (L.h + 1) / 2;
	p.ao_radius = cfg.ao_radius; p.ao_strength = cfg.ao_strength; p.sun_angle = std::tan(cfg.sun_angle / 57.29578f); p.sun_range = cfg.sun_range;
	p.ao_rays = cfg.ao_mode || cfg.debug_view == 1 ? cfg.ao_rays : 0; p.sun_rays = cfg.sun_on || cfg.debug_view == 2 ? cfg.sun_rays : 0; p.ao_mode = cfg.ao_mode; p.sun_on = cfg.sun_on;
	p.blur_plane = cfg.blur_plane; p.blur_normal = cfg.blur_normal; p.history = static_cast<float>(cfg.history); p.bias = cfg.bias; p.debug_view = cfg.debug_view; p.alpha_on = cfg.scene_alpha; p.has_orig = L.orig_v != 0;
	p.ao_power = cfg.ao_power; p.fade_start = cfg.ao_range; p.sun_strength = cfg.sun_strength;
	p.lamp_size = cfg.lamp_size; p.lamp_clear = cfg.lamp_clear; p.lamp_strength = cfg.lamp_strength; p.lamp_rays = cfg.lamp_rays;
	p.vol_density = cfg.vol_density; p.vol_range = cfg.vol_range; p.vol_aim = cfg.vol_aim; p.vol_strength = cfg.vol_strength; p.vol_steps = cfg.vol_steps; p.vol_lamps = cfg.vol_lamps;
	const int o3[4] = { f.probe_blend, f.probe_near, f.world_up, f.offset }; for (int i = 0; i < 4; ++i) p.o3[i] = std::max(o3[i], 0);
	const bool env = L.env_v[0] && L.env_v[1] && L.env_v[2] && L.env_v[3] && f.probe_blend >= 0 && f.probe_near >= 0 && f.world_up >= 0;
	p.gi_mode = cfg.gi_mode ? cfg.gi_mode : cfg.debug_view == 7 ? 2 : 0; p.refl_on = cfg.refl_on || cfg.debug_view == 8; p.gi_flags = (env ? 1u : 0u) | (cfg.gi_maps ? 4u : 0u); p.gi_near = cfg.gi_near;
	p.gi_range = cfg.gi_range; p.gi_strength = cfg.gi_strength; p.gi_sky = cfg.gi_sky; p.gi_cap = cfg.gi_cap; p.gi_radius = cfg.gi_radius; p.gi_clamp = cfg.gi_clamp; p.cell = cfg.gi_cell; p.refl_rough = cfg.refl_rough; p.refl_tail = cfg.refl_tail; p.refl_strength = cfg.refl_strength; p.refl_range = cfg.refl_range; p.lod_reach = cfg.lod_reach;
	p.fog_steps = cfg.fog_steps; p.fog_shadow = cfg.debug_view == 10 ? 1 : cfg.fog_shadow; p.fog_range = cfg.fog_range; p.smoke_shadow = cfg.smoke_shadow; p.glow_strength = cfg.glow_strength; p.glow_keep = cfg.glow_seconds * std::clamp(sn.fps, 10.0f, 500.0f);
	p.relief = cfg.relief; p.relief_reach = cfg.relief_reach;
	const int o4[3] = { f.planet, f.planets, f.fog_fade }; for (int i = 0; i < 3; ++i) p.o4[i] = o4[i] >= 0 && o4[i] + 96 <= static_cast<int>(CAM_BYTES) ? static_cast<uint32_t>(o4[i]) : 0u;
	p.o4[3] = (sn.terrain ? 1u : 0u) | (cfg.planets && p.o4[0] ? 2u : 0u); p.snap = cfg.terrain_snap; p.snap_far = cfg.terrain_snap_far; p.lamp_carry = cfg.lamp_carry; p.lamp_carry_clear = cfg.lamp_carry_clear;
	const int air = cfg.debug_view > 6 ? 0 : cfg.debug_view == 6 && !cfg.vol_mode ? 1 : cfg.vol_mode; p.vol_on = air == 1 ? 3 : air == 2 ? 1 : air == 3 ? 2 : 0;
	return p;
}
static std::atomic<bool> g_fx_on{ true };       // the key
static bool fx_wanted() { return g_fx_on && cfg.scene && (cfg.ao_mode || cfg.sun_on || cfg.lamp_on || cfg.vol_mode || cfg.gi_mode || cfg.refl_on || cfg.relief > 0 || cfg.debug_view); }

// The game's own compute state goes back to what it was.
static void fx_restore(scene_cl *d, VkCommandBuffer cb)
{
	if (d->cs) vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, reinterpret_cast<VkPipeline>(d->cs));
	for (uint32_t i = 0; i < 8; ++i) if (d->cset[i].set)
	{
		const VkDescriptorSet s = reinterpret_cast<VkDescriptorSet>(d->cset[i].set);
		vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, reinterpret_cast<VkPipelineLayout>(d->cset[i].layout), i, 1, &s, static_cast<uint32_t>(d->cset[i].off.size()), d->cset[i].off.data());
	}
}
static const gimg &fx_result(uint32_t k) { const int s = cfg.blur_steps; return s ? fx.tmp[(s - 1) & 1] : fx.hist[k]; }

static void fx_trace(command_list *cl, scene_cl *d, const learned_t &L)
{
	std::lock_guard<std::mutex> lock(g_fx_m);
	own_scope own;
	if (!fx_size(L.w, L.h)) { sn.ok = false; sn.ready = false; logf("[effects] No memory for the images: switched off."); return; }
	const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native());
	const uint32_t n = ++fx.n, k = n & 1, ring = n % RING; d->ring = n;
	params_t p = fx_params(L); p.o2[2] = n;
	if (fx.fresh)
	{
		fx.fresh = false; VkClearColorValue far_{}; for (float &f : far_.float32) f = 1e30f; const VkClearColorValue zero{}; const VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
		for (const gimg *g = fx.all; g != fx.all + FX_IMGS; ++g)
		{
			img_barrier(cb, g->i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL);
			vkCmdClearColorImage(cb, g->i, VK_IMAGE_LAYOUT_GENERAL, g == &fx.geo[0] || g == &fx.geo[1] ? &far_ : &zero, 1, &all);
		}
	}
	time_begin(cb, ring, T_TRACE);
	const uint32_t gx = (L.w + 7) / 8, gy = (L.h + 7) / 8; uint32_t at = 0;
	const auto run = [&](int pass, const params_t &q, const img_list &im) { set_write(ring, at, &q, sizeof(q), im); full_barrier(cb); set_bind(cb, ring, at++, pass); vkCmdDispatch(cb, gx, gy, 1); };
	// The game has just picked its plants and rocks on the card for this frame: note them now, while its lists hold them
	if (cfg.scene_plants && cfg.plants_in_list && !d->crowds.empty() && sn.plant_in.b)
	{
		const sdraw &x0 = d->crowds.front(); uint32_t cnt = 0; bool ok;
		for (const sdraw &x : d->crowds) cnt += x.args == x0.args && x.list == x0.list && x.things == x0.things && x.things_off == x0.things_off && cnt < MAX_IM;
		{ std::shared_lock<std::shared_mutex> l(g_res_m); ok = g_bufs.count(x0.args) && g_bufs.count(x0.list) && g_bufs.count(x0.things); }
		if (ok && cnt)
		{
			d->plant_jobs = cnt; d->pl_args = x0.args; d->pl_list = x0.list; d->pl_things = x0.things; d->pl_things_off = x0.things_off;
			set_write(ring, 81, &p, sizeof(p), {}, { { 21, x0.list, 0, VK_WHOLE_SIZE }, { 22, x0.things, 0, VK_WHOLE_SIZE }, { 26, x0.args, 0, VK_WHOLE_SIZE }, { 23, reinterpret_cast<uint64_t>(sn.table.b), 0, VK_WHOLE_SIZE }, { 24, reinterpret_cast<uint64_t>(sn.newest.b), 0, VK_WHOLE_SIZE }, { 25, reinterpret_cast<uint64_t>(sn.plant_in.b), ring * static_cast<uint64_t>(PLANT_IN), PLANT_IN } });
			const struct { uint32_t n_jobs, frame, base, cap, keep, hidden; float range; uint32_t o_vp, o_eye, o_offset, things_at; float drop; } c{ ~0u, 0, 0, 0, 0, 0, 0, 0, 0, 0, static_cast<uint32_t>(x0.things_off), 0 };
			if (bool can; x0.o_offset >= 0)      // where the game puts them: the number their own shader adds
			{
				{ std::shared_lock<std::shared_mutex> l(g_res_m); can = buf_can(x0.cb, x0.cb_off + x0.o_offset, 12); }
				if (can) { const VkBufferCopy co{ x0.cb_off + x0.o_offset, CAM_BYTES + 1152, 12 }; full_barrier(cb); vkCmdCopyBuffer(cb, reinterpret_cast<VkBuffer>(x0.cb), sn.cam.b, 1, &co); vkCmdFillBuffer(cb, sn.cam.b, CAM_BYTES + 1164, 4, 1); }
			}
			full_barrier(cb); set_bind(cb, ring, 81, P_PLANT_ADD); vkCmdPushConstants(cb, px.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, sizeof(c), &c); vkCmdDispatch(cb, cnt, 16, 1); full_barrier(cb);
		}
	}
	run(P_TRACE, p, { { 5, game(L.depth_v) }, { 6, game(L.normal_v) }, { 10, mine(fx.geo[k]) }, { 11, mine(fx.raw) } });
	run(P_TEMPORAL, p, { { 5, mine(fx.geo[k]) }, { 6, mine(fx.geo[!k]) }, { 7, game(L.motion_v) }, { 8, mine(fx.hist[!k]) }, { 10, mine(fx.raw) }, { 11, mine(fx.hist[k]) } });
	for (int i = 0; i < cfg.blur_steps; ++i)
	{
		p.step = 1u << i;
		run(P_BLUR, p, { { 5, mine(fx.geo[k]) }, { 6, mine(i ? fx.tmp[(i - 1) & 1] : fx.hist[k]) }, { 11, mine(fx.tmp[i & 1]) } });
	}
	if ((cfg.ao_mode || cfg.relief > 0) && tex_writable(L.mat))
	{
		const auto it = d->usage.find(L.mat); const VkImageLayout was = it == d->usage.end() ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL : layout_of(it->second, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL); const VkImage im = reinterpret_cast<VkImage>(L.mat);
		img_barrier(cb, im, was, VK_IMAGE_LAYOUT_GENERAL);
		img_list l = { { 5, mine(fx_result(k)) }, { 6, mine(fx.geo[k]) }, { 10, game(L.mat_v, true) } }; if (L.orig_v) l.push_back({ 9, game(L.orig_v) });
		run(P_APPLY_AO, p, l);
		img_barrier(cb, im, VK_IMAGE_LAYOUT_GENERAL, was);
	}
	full_barrier(cb); time_end(cb, ring, T_TRACE);
	fx_restore(d, cb);
	d->injected = true; ++g_fx_count;
}
static void fx_apply_sun(command_list *cl, scene_cl *d, const learned_t &L)
{
	std::lock_guard<std::mutex> lock(g_fx_m);
	if ((!cfg.sun_on && (!cfg.debug_view || cfg.debug_view > 4)) || !tex_writable(L.sun) || !tex_writable(L.amb) || fx.w != L.w || fx.h != L.h) return;
	own_scope own;
	const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native()); const uint32_t k = d->ring & 1, ring = d->ring % RING;
	params_t p = fx_params(L); p.o2[2] = d->ring; if (p.debug_view > 4) p.debug_view = 0;
	const auto state = [&](uint64_t t) { const auto it = d->usage.find(t); return it == d->usage.end() ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : layout_of(it->second, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL); };
	const VkImage sun = reinterpret_cast<VkImage>(L.sun), amb = reinterpret_cast<VkImage>(L.amb); const VkImageLayout s0 = state(L.sun), a0 = state(L.amb);
	img_barrier(cb, sun, s0, VK_IMAGE_LAYOUT_GENERAL); img_barrier(cb, amb, a0, VK_IMAGE_LAYOUT_GENERAL);
	set_write(ring, SETS - 3, &p, sizeof(p), { { 5, mine(fx_result(k)) }, { 6, mine(fx.geo[k]) }, { 10, game(L.sun_v, true) }, { 11, game(L.amb_v, true) }, { 12, mine(fx.geo[k]) } });
	set_bind(cb, ring, SETS - 3, P_APPLY_SUN); vkCmdDispatch(cb, (L.w + 7) / 8, (L.h + 7) / 8, 1);
	img_barrier(cb, sun, VK_IMAGE_LAYOUT_GENERAL, s0); img_barrier(cb, amb, VK_IMAGE_LAYOUT_GENERAL, a0); full_barrier(cb);
	fx_restore(d, cb);
}

// Before a pass that draws into the picture only, without depth: it may be the lamps.
static void fx_keep(command_list *cl, scene_cl *d, const learned_t &L)
{
	std::lock_guard<std::mutex> lock(g_fx_m);
	if ((!cfg.lamp_on && cfg.debug_view != 5) || !tex_writable(L.amb) || fx.w != L.w || fx.h != L.h) return;
	own_scope own;
	const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native()); const uint32_t ring = d->ring % RING; params_t p = fx_params(L);
	const auto it = d->usage.find(L.amb); const VkImageLayout was = it == d->usage.end() ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : layout_of(it->second, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL); const VkImage im = reinterpret_cast<VkImage>(L.amb);
	// several such passes may come before the lamps: each needs its own set
	if (++d->kept > 2) return;
	const uint32_t nth = 9 + d->kept;
	img_barrier(cb, im, was, VK_IMAGE_LAYOUT_GENERAL);
	set_write(ring, nth, &p, sizeof(p), { { 10, game(L.amb_v, true) }, { 11, mine(fx.before) } });
	set_bind(cb, ring, nth, P_LAMP_KEEP); vkCmdDispatch(cb, (L.w + 7) / 8, (L.h + 7) / 8, 1);
	img_barrier(cb, im, VK_IMAGE_LAYOUT_GENERAL, was); full_barrier(cb);
	fx_restore(d, cb);
}
static std::atomic<uint32_t> g_lamp_count{ 0 }, g_air_count{ 0 }, g_gi_count{ 0 }; static std::atomic<uint32_t> g_lamps_last{ 0 }, g_sun_last{ 0 };      // frames with lamps and light in the air; the last one with lamps
static void fx_lamps_air(command_list *cl, scene_cl *d, const learned_t &L)
{
	std::lock_guard<std::mutex> lock(g_fx_m);
	const bool lamps = d->lamps_drawn && d->l_buf[0] && d->l_buf[1]; const bool first = !d->lamps_done; d->lamps_done = d->air_done = true;
	if (!first || !tex_writable(L.amb) || fx.w != L.w || fx.h != L.h) return;
	const params_t p0 = fx_params(L); const bool do_lamps = lamps && d->kept && d->kept < 3 && d->l_bins && d->l_groups && (cfg.lamp_on || cfg.debug_view == 5), do_air = p0.vol_on && cfg.vol_strength > 0, do_gi = (p0.gi_mode || p0.refl_on) && L.alb_v && gi_size(L.w, L.h);
	if (!do_lamps && !do_air && !do_gi) return;
	std::vector<ext_buf> ext;
	{
		std::shared_lock<std::shared_mutex> l(g_res_m);
		for (uint32_t i = 0; i < 2; ++i)
		{
			const uint64_t need = i ? 8192 : 16384; const auto b = lamps ? g_bufs.find(d->l_buf[i]) : g_bufs.end();
			if (b != g_bufs.end() && d->l_off[i] + need <= b->second.size) ext.push_back({ 21 + i, d->l_buf[i], d->l_off[i], need }); else ext.push_back({ 21 + i, reinterpret_cast<uint64_t>(sn.stats.b), 128, 128 });      // empty
		}
	}
	const bool data = ext[0].size == 16384 && ext[1].size == 8192;
	own_scope own;
	const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native()); const uint32_t k = d->ring & 1, ring = d->ring % RING;
	params_t p = p0; p.o2[2] = d->ring; if (!data) p.vol_on &= 1;
	const auto it = d->usage.find(L.amb); const VkImageLayout was = it == d->usage.end() ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : layout_of(it->second, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL); const VkImage im = reinterpret_cast<VkImage>(L.amb);
	img_barrier(cb, im, was, VK_IMAGE_LAYOUT_GENERAL);
	uint32_t at = 12;
	const auto run = [&](int pass, const params_t &q, const img_list &l, bool half) { set_write(ring, at, &q, sizeof(q), l, ext); full_barrier(cb); set_bind(cb, ring, at++, pass); const uint32_t w = half ? p.half_size[0] : L.w, h = half ? p.half_size[1] : L.h; vkCmdDispatch(cb, (w + 7) / 8, (h + 7) / 8, 1); };
	// the list of the lamps in use comes out of the lamp rays, so they run for the light in the air too
	const bool trace = do_lamps || (((do_air && (p.vol_on & 2)) || (do_gi && cfg.gi_lamps)) && data && d->l_bins && d->l_groups);
	if (trace)
	{
		time_begin(cb, ring, T_LAMPS);
		run(P_LAMP_TRACE, p, { { 5, mine(fx.geo[k]) }, { 7, game(d->l_groups) }, { 9, game(d->l_bins) }, { 11, mine(fx.lraw) } }, false);
		if (do_lamps)
		{
			run(P_TEMPORAL, p, { { 5, mine(fx.geo[k]) }, { 6, mine(fx.geo[!k]) }, { 7, game(L.motion_v) }, { 8, mine(fx.lhist[!k]) }, { 10, mine(fx.lraw) }, { 11, mine(fx.lhist[k]) } }, false);
			const int steps = std::min(cfg.blur_steps, 5);
			for (int i = 0; i < steps; ++i) { p.step = 1u << i; run(P_BLUR, p, { { 5, mine(fx.geo[k]) }, { 6, mine(i ? fx.tmp[(i - 1) & 1] : fx.lhist[k]) }, { 11, mine(fx.tmp[i & 1]) } }, false); }
			run(P_LAMP_APPLY, p, { { 5, mine(steps ? fx.tmp[(steps - 1) & 1] : fx.lhist[k]) }, { 6, mine(fx.before) }, { 10, game(L.amb_v, true) } }, false);
			++g_lamp_count;
		}
		full_barrier(cb); time_end(cb, ring, T_LAMPS);
	}
	if (do_gi)
	{
		if (gi.fresh)
		{
			gi.fresh = false; const VkClearColorValue zero{}; const VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
			for (const gimg &g : gi.all) { img_barrier(cb, g.i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL); vkCmdClearColorImage(cb, g.i, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all); }
		}
		params_t q = p0; q.o2[2] = d->ring; if (data && trace && cfg.gi_lamps) q.gi_flags |= 2;
		img_list base = { { 5, mine(fx.geo[k]) }, { 6, mine(fx.geo[!k]) }, { 7, game(L.motion_v) }, { 27, game(L.alb_v) }, { 28, game(L.mat_v) }, { 40, game(L.normal_v) }, { 33, mine(gi.lit) }, { 39, mine(gi.dup) } };
		if (q.gi_flags & 1) for (uint32_t i = 0; i < 4; ++i) base.push_back({ 29 + i, game(L.env_v[i]) });
		for (uint32_t i = 0; i < 2; ++i) { base.push_back({ 35 | i << 8, mine(gi.a[i]) }); base.push_back({ 36 | i << 8, mine(gi.b[i]) }); base.push_back({ 37 | i << 8, mine(gi.c[i]) }); } for (uint32_t i = 0; i < 3; ++i) base.push_back({ 38 | i << 8, mine(gi.shift[i]) });
		at = 28;
		const auto go = [&](int pass, const img_list &more, uint32_t w = 0, uint32_t h = 0)      // what "more" names again takes the place of the usual
		{
			img_list l; for (const auto &b : base) { bool again = false; for (const auto &m : more) again |= m.first == b.first; if (!again) l.push_back(b); } l.insert(l.end(), more.begin(), more.end());
			set_write(ring, at, &q, sizeof(q), l, ext); full_barrier(cb); set_bind(cb, ring, at++, pass); vkCmdDispatch(cb, w ? w : (L.w + 7) / 8, h ? h : (L.h + 7) / 8, 1);
		};
		const auto smooth = [&](const gimg &noisy, gimg *hist, gimg *len, gimg *tmp, bool mirror, int steps) -> const gimg &
		{
			q.step = mirror; go(P_GI_GATHER, { { 33, mine(noisy) }, { 8, mine(hist[!k]) }, { 10, mine(len[k]) }, { 12, mine(len[!k]) }, { 11, mine(hist[k]) } });
			const uint32_t was_f = q.gi_flags; if (mirror) q.gi_flags |= 8;
			for (int i = 0; i < steps; ++i) { q.step = 1u << i; go(P_GI_SMOOTH, { { 33, mine(i ? tmp[(i - 1) & 1] : hist[k]) }, { 10, mine(len[k]) }, { 11, mine(tmp[i & 1]) } }); }
			q.gi_flags = was_f; return steps ? tmp[(steps - 1) & 1] : hist[k];
		};
		time_begin(cb, ring, T_GI); const gimg *r1 = &gi.sd, *r2 = &gi.ss;
		go(P_GI_RESOLVE, {}, 128, 128);
		if (q.gi_mode)
		{
			const img_list o = { { 11, mine(gi.now) } };
			go(P_GI_INITIAL, o);
			if (q.gi_mode >= 2) go(P_GI_TEMPORAL, o);
			if (q.gi_mode == 2) go(P_GI_SPATIAL, o); else if (q.gi_mode == 3) { go(P_GI_SHIFT, o); go(P_GI_COMBINE, o); go(P_GI_DUP, o); }
		}
		if (q.gi_mode && cfg.glow_on && cfg.glow_strength > 0) go(P_GI_SHINE, { { 11, mine(gi.now) } });
		full_barrier(cb); time_end(cb, ring, T_GI);
		if (q.refl_on) { time_begin(cb, ring, T_REFL); go(P_GI_REFLECT, { { 11, mine(gi.rnow) } }); full_barrier(cb); time_end(cb, ring, T_REFL); }
		time_begin(cb, ring, T_NOISE);
		const bool recon = cfg.denoiser == 3 && rr_make(cb, L.w, L.h), nvidia = !recon && cfg.denoiser && sn.fov[0] > 0 && nrd_make(L.w, L.h, cfg.denoiser == 2 ? 2 : 1); if (nvidia) nrd_first(cb);
		const gimg &sd = nvidia ? nr.in_d : gi.sd, &ss = nvidia ? nr.in_s : gi.ss; q.step = nvidia ? nr.kind : 0;
		go(P_NRD_PREP, { { 33, mine(gi.now) }, { 8, mine(gi.rnow) }, { 11, mine(sd) }, { 12, mine(ss) } });
		bool done = false; const bool reset = sn.jumped || d->ring != gi.last + 1; sn.jumped = false; const float ms = 1000.0f / std::clamp(sn.fps, 10.0f, 500.0f);
		if (recon)
		{
			go(P_RR_IN, { { 6, mine(gi.sd) }, { 8, mine(gi.ss) }, { 11, mine(rr.im[RR_COLOR]) }, { 10, mine(rr.im[RR_DEPTH]) }, { 12, mine(rr.im[RR_NORMAL]) }, { 35, mine(rr.im[RR_ALBEDO]) }, { 35 | 1 << 8, mine(rr.im[RR_SPEC]) }, { 36, mine(rr.im[RR_MV]) }, { 36 | 1 << 8, mine(rr.im[RR_REFL_MV]) } });
			if (rr_run(cb, ms, reset)) { done = true; r1 = &rr.im[RR_OUT]; q.gi_flags |= 16; }
		}
		if (nvidia)
		{
			go(P_NRD_GUIDE, { { 10, mine(nr.viewz) }, { 11, mine(nr.nr) }, { 12, mine(nr.mv) } });
			done = nrd_run(cb, ring, sn.fov[0], sn.fov[1], ms, reset, [&](uint32_t n)
			{
				ext.push_back({ 23, reinterpret_cast<uint64_t>(sn.cam_old.b), 0, VK_WHOLE_SIZE }); ext.push_back({ 24, reinterpret_cast<uint64_t>(nr.cb.b), 0, VK_WHOLE_SIZE });
				set_write(ring, at, &q, sizeof(q), {}, ext); set_bind(cb, ring, at++, P_NRD_PATCH); const uint32_t c[4] = { n, nr.stride, static_cast<uint32_t>(nr.kind), 0 };
				vkCmdPushConstants(cb, px.layout, VK_SHADER_STAGE_COMPUTE_BIT, 0, 16, c); vkCmdDispatch(cb, n, 1, 1); ext.resize(ext.size() - 2);
			});
			if (done) { q.step = nr.kind; go(P_NRD_UNPACK, { { 6, mine(nr.out_d) }, { 8, mine(nr.out_s) }, { 11, mine(gi.sd) }, { 12, mine(gi.ss) } }); }
			else { q.step = 0; go(P_NRD_PREP, { { 33, mine(gi.now) }, { 8, mine(gi.rnow) }, { 11, mine(gi.sd) }, { 12, mine(gi.ss) } }); }
		}
		gi.last = d->ring;
		if (!done) { if (q.gi_mode) r1 = &smooth(gi.sd, gi.hist, gi.len, gi.tmp, false, cfg.gi_blur); if (q.refl_on) r2 = &smooth(gi.ss, gi.rhist, gi.rlen, gi.rtmp, true, std::min(cfg.gi_blur, 4)); }
		full_barrier(cb); time_end(cb, ring, T_NOISE);
		go(P_GI_ADD, { { 6, mine(*r1) }, { 8, mine(*r2) }, { 7, game(L.normal_v) }, { 10, game(L.amb_v, true) }, { 11, mine(gi.lit) } });
		go(P_GI_STORE, {}, (L.w / 4 + 7) / 8, (L.h / 4 + 7) / 8);
		full_barrier(cb); ++g_gi_count; at = 20;
	}
	if (do_air)
	{
		time_begin(cb, ring, T_AIR);
		run(P_VOL_MARCH, p, { { 5, mine(fx.geo[k]) }, { 11, mine(fx.vraw) } }, true);
		run(P_VOL_TEMPORAL, p, { { 5, mine(fx.vraw) }, { 6, mine(fx.vhist[!k]) }, { 7, game(L.motion_v) }, { 8, mine(fx.vlen[!k]) }, { 11, mine(fx.vhist[k]) }, { 12, mine(fx.vlen[k]) } }, true);
		for (int i = 0; i < 3; ++i) { p.step = 1u << i; run(P_VOL_BLUR, p, { { 5, mine(i ? fx.vtmp[(i - 1) & 1] : fx.vhist[k]) }, { 11, mine(fx.vtmp[i & 1]) } }, true); }
		run(P_VOL_APPLY, p, { { 5, mine(fx.vtmp[0]) }, { 6, mine(fx.geo[k]) }, { 10, game(L.amb_v, true) } }, false);
		full_barrier(cb); time_end(cb, ring, T_AIR); ++g_air_count;
	}
	img_barrier(cb, im, VK_IMAGE_LAYOUT_GENERAL, was); full_barrier(cb);
	fx_restore(d, cb);
}

// ---- fog, smoke, glowing effects ----
static VkImageLayout use_of(const scene_cl *d, uint64_t t) { const auto it = d->usage.find(t); return it == d->usage.end() ? VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL : layout_of(it->second, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL); }
static bool is_read(const scene_cl *d, uint64_t t) { const auto it = d->usage.find(t); return it != d->usage.end() && layout_of(it->second, VK_IMAGE_LAYOUT_UNDEFINED) == VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL; }
static std::atomic<uint32_t> g_fog_count{ 0 }, g_smoke_count{ 0 }, g_glow_count{ 0 };
// From here on an image of the game may be read and written by us; its own layout comes back at the end.
struct borrow
{
	VkCommandBuffer cb; VkImage i; VkImageLayout was;
	borrow(VkCommandBuffer c, const scene_cl *d, uint64_t t) : cb(c), i(reinterpret_cast<VkImage>(t)), was(use_of(d, t)) { if (i) img_barrier(cb, i, was, VK_IMAGE_LAYOUT_GENERAL); }
	~borrow() { if (i) img_barrier(cb, i, VK_IMAGE_LAYOUT_GENERAL, was); }
	borrow(const borrow &) = delete; borrow &operator=(const borrow &) = delete;
};
// Before the game lays its fog over the picture.
static void fx_fog(command_list *cl, scene_cl *d, const learned_t &L)
{
	std::lock_guard<std::mutex> lock(g_fx_m); d->fog_done = true;
	if (!(cfg.fog_shadow > 0 || cfg.debug_view == 10) || !tex_writable(d->fog) || fx.w != L.w || fx.h != L.h) return;
	own_scope own; const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native()); const uint32_t k = d->ring & 1, ring = d->ring % RING; uint32_t at = 64;
	params_t p = fx_params(L); p.o2[2] = d->ring; p.vol_range = cfg.fog_range;
	time_begin(cb, ring, T_FOG);
	{
		const borrow b(cb, d, d->fog);
		const auto run = [&](int pass, const img_list &l) { set_write(ring, at, &p, sizeof(p), l); full_barrier(cb); set_bind(cb, ring, at++, pass); vkCmdDispatch(cb, (p.half_size[0] + 7) / 8, (p.half_size[1] + 7) / 8, 1); };
		run(P_FOG, { { 5, mine(fx.geo[k]) }, { 6, game(d->fog_v, true) }, { 11, mine(fx.fraw) } });
		run(P_VOL_TEMPORAL, { { 5, mine(fx.fraw) }, { 6, mine(fx.fhist[!k]) }, { 7, game(L.motion_v) }, { 8, mine(fx.flen[!k]) }, { 11, mine(fx.fhist[k]) }, { 12, mine(fx.flen[k]) } });
		for (int i = 0; i < 3; ++i) { p.step = 1u << i; run(P_VOL_BLUR, { { 5, mine(i ? fx.ftmp[(i - 1) & 1] : fx.fhist[k]) }, { 11, mine(fx.ftmp[i & 1]) } }); }
		run(P_FOG_SHADE, { { 5, mine(fx.ftmp[0]) }, { 10, game(d->fog_v, true) } }); full_barrier(cb);
	}
	time_end(cb, ring, T_FOG); ++g_fog_count; fx_restore(d, cb);
}
// Before the game lays its smoke and particles over the picture.
static void fx_smoke(command_list *cl, scene_cl *d, const learned_t &L)
{
	std::lock_guard<std::mutex> lock(g_fx_m); d->smoke_done = true;
	if (!(cfg.smoke_shadow > 0) || !tex_writable(d->smoke) || fx.w != L.w || fx.h != L.h) return;
	own_scope own; const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native()); const uint32_t ring = d->ring % RING; params_t p = fx_params(L); p.o2[2] = d->ring;
	time_begin(cb, ring, T_SMOKE);
	{
		const borrow a(cb, d, d->smoke), b(cb, d, d->mom[0]), c(cb, d, d->mom[1]); img_list l = { { 10, game(d->smoke_v, true) }, { 6, game(d->mom_v[0], true) }, { 7, game(d->mom_v[1], true) } }; for (uint32_t i = 0; i < 2 && (p.gi_flags & 1); ++i) l.push_back({ 31 + i, game(L.env_v[2 + i]) });
		set_write(ring, 70, &p, sizeof(p), l); full_barrier(cb); set_bind(cb, ring, 70, P_SMOKE); vkCmdDispatch(cb, (p.half_size[0] + 7) / 8, (p.half_size[1] + 7) / 8, 1); full_barrier(cb);
	}
	time_end(cb, ring, T_SMOKE); ++g_smoke_count; fx_restore(d, cb);
}
static bool glow_wanted() { return cfg.glow_on && cfg.glow_strength > 0 && cfg.gi_mode; }
// The picture before the first effect, and the list of lights after them.
static void fx_glow(command_list *cl, scene_cl *d, const learned_t &L, bool after)
{
	std::lock_guard<std::mutex> lock(g_fx_m); if (fx.w != L.w || fx.h != L.h || !fx.before.i || !tex_writable(L.amb)) return;
	own_scope own; const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native()); const uint32_t k = d->ring & 1, ring = d->ring % RING; params_t p = fx_params(L); p.o2[2] = d->ring;
	if (!after)
	{
		const borrow b(cb, d, L.amb); const uint32_t at = 71 + d->glow_kept++;
		set_write(ring, at, &p, sizeof(p), { { 10, game(L.amb_v, true) }, { 11, mine(fx.before) } }); full_barrier(cb); set_bind(cb, ring, at, P_LAMP_KEEP); vkCmdDispatch(cb, (L.w + 7) / 8, (L.h + 7) / 8, 1); full_barrier(cb);
	}
	else
	{
		const uint32_t nth = d->glow_made++; if (!nth) time_begin(cb, ring, T_GLOW);
		{
			const borrow b(cb, d, L.amb), m(cb, d, d->mom[0]); p.step = d->mom[0] != 0;
			const uint32_t at = 76 + nth; img_list l = { { 5, mine(fx.geo[k]) }, { 6, mine(fx.before) }, { 7, game(L.amb_v, true) } }; if (d->mom[0]) l.push_back({ 8, game(d->mom_v[0], true) });
			set_write(ring, at, &p, sizeof(p), l); const auto go = [&](int pass, uint32_t x, uint32_t y) { full_barrier(cb); set_bind(cb, ring, at, pass); vkCmdDispatch(cb, x, y, 1); };
			go(P_GLOW_CARRY, GLOW_ROWS * 4, 1); go(P_GLOW_CELLS, 32, 26); go(P_GLOW_ROWS, GLOW_ROWS, 1); go(P_GLOW_SUM, 1, 1); full_barrier(cb);
		}
		if (!nth) { time_end(cb, ring, T_GLOW); ++g_glow_count; }
	}
	fx_restore(d, cb);
}

// ---- events -------------------------------------------------------------------------------------------------
static void s_init_cl(command_list *cl) { if (!g_own && ours(cl->get_device())) cl->create_private_data<scene_cl>(); }
static void s_destroy_cl(command_list *cl) { if (cl->get_private_data<scene_cl>()) cl->destroy_private_data<scene_cl>(); }
static void s_reset_cl(command_list *cl) { if (scene_cl *d = sdata(cl)) d->reset(); }

static void s_init_pipeline(device *dev, pipeline_layout, uint32_t n, const pipeline_subobject *so, pipeline p)
{
	if (g_own || !ours(dev)) return;
	auto f = std::make_unique<pfacts>(); bool gfx = false, patches = false; format odd = format::unknown; uint32_t odd_stride = 0;
	for (uint32_t k = 0; k < n; ++k)
	{
		if (!so[k].data || !so[k].count) continue;
		const auto facts = [&] { const shader_desc &s = *static_cast<const shader_desc *>(so[k].data); return s.code ? spirv_facts(static_cast<const uint32_t *>(s.code), s.code_size / 4) : shader_facts(); };
		if (so[k].type == pipeline_subobject_type::vertex_shader) { f->vs = facts(); gfx = true; }
		else if (so[k].type == pipeline_subobject_type::pixel_shader) { f->ps = facts(); f->has_ps = true; gfx = true; }
		else if (so[k].type == pipeline_subobject_type::hull_shader) patches = true;
		else if ( so[k].type == pipeline_subobject_type::geometry_shader) f->list = false;
		else if (so[k].type == pipeline_subobject_type::primitive_topology)
		{
			// the ground comes in patches of six points, two triangles side by side: any patch of whole triangles is read as a list of them
			const uint32_t t = static_cast<uint32_t>(*static_cast<const primitive_topology *>(so[k].data)), cp = t >= 33 && t <= 64 ? t - 32 : 0;
			const bool ok = t == static_cast<uint32_t>(primitive_topology::triangle_list) || (cp && cp % 3 == 0); f->list = f->list && ok;
			if (!ok) { static std::set<uint32_t> told; std::unique_lock<std::shared_mutex> lock(g_pf_m); if (told.insert(t).second) logf("[scene] Draws of the form %u%s are left out.", cp ? cp : t, cp ? " points a patch" : " (not a list of triangles)"); }
		}
		else if (so[k].type == pipeline_subobject_type::input_layout)
			for (uint32_t e = 0; e < so[k].count; ++e)
			{
				const input_element &x = static_cast<const input_element *>(so[k].data)[e]; const elem y{ x.location, x.buffer_binding, x.offset, x.stride, x.instance_step_rate, x.format };
				if (x.buffer_binding >= 16 || x.instance_step_rate) continue;
				if (x.location == 0) { odd = x.format; odd_stride = x.stride; }
				if (x.location == 0 && pos_fmt(x.format) != 255) { f->pos = y; f->has_pos = true; }
				if (x.location == 1 && (x.format == format::r16g16b16a16_float || x.format == format::r16g16_float || x.format == format::r32g32_float || x.format == format::r32g32b32a32_float)) { f->uv = y; f->has_uv = true; }
				if (x.location == 5) f->joint = y;
				if (x.location == 6) { f->weight = y; f->has_skin = true; }
			}
	}
	if (!gfx) return;
	f->terrain = patches;      // the game tessellates only its ground
	if (f->vs.world >= 0 && (patches || (odd != format::unknown && !f->has_pos)))
	{
		static std::set<std::string> told; const std::string s = strf("position %s, stride %u%s", fmt_str(odd).c_str(), odd_stride, patches ? ", tessellated" : "");
		std::unique_lock<std::shared_mutex> lock(g_pf_m); if (told.insert(s).second) logf("[scene] Meshes of the form: %s%s.", s.c_str(), f->has_pos ? "" : " (not understood: left out)");
	}
	f->has_skin = f->has_skin && f->joint.location == 5 && f->joint.binding == f->weight.binding && skin_fmt(f->joint.fmt) != 255 && skin_fmt(f->weight.fmt) != 255;
	if (f->vs.skinned && f->vs.world >= 0)
	{
		static std::set<std::string> told; const std::string s = strf("joints %s +%u b%u, weights %s +%u b%u", fmt_str(f->joint.fmt).c_str(), f->joint.offset, f->joint.binding, fmt_str(f->weight.fmt).c_str(), f->weight.offset, f->weight.binding);
		std::unique_lock<std::shared_mutex> lock(g_pf_m); if (told.insert(s).second) logf("[scene] Characters: %s%s.", s.c_str(), f->has_skin ? "" : " (not understood: left out)");
	}
	std::unique_lock<std::shared_mutex> lock(g_pf_m);
	g_pf[p.handle] = std::move(f);
}
static void s_destroy_pipeline(device *dev, pipeline p) { if (g_own || !ours(dev)) return; std::unique_lock<std::shared_mutex> lock(g_pf_m); g_pf.erase(p.handle); }

static void s_bind_pipeline(command_list *cl, pipeline_stage st, pipeline p)
{
	scene_cl *d = sdata(cl); if (!d) return;
	if (st == pipeline_stage::all_compute) { d->cs = p.handle; return; }
	std::shared_lock<std::shared_mutex> lock(g_pf_m); const auto it = g_pf.find(p.handle); d->pf = it == g_pf.end() ? nullptr : it->second.get();
}
static void s_bind_ib(command_list *cl, resource b, uint64_t off, uint32_t size) { if (scene_cl *d = sdata(cl)) { d->ib = b.handle; d->ib_off = off; d->ib_size = size; } }
static void s_bind_vbs(command_list *cl, uint32_t first, uint32_t count, const resource *b, const uint64_t *off, const uint32_t *strides)
{
	scene_cl *d = sdata(cl); if (!d) return;
	for (uint32_t i = 0; i < count && first + i < 16; ++i) { d->vb[first + i] = b[i].handle; d->vb_off[first + i] = off ? off[i] : 0; d->vb_stride[first + i] = strides ? strides[i] : 0; }
}
static void s_bind_sets(command_list *cl, shader_stage st, pipeline_layout l, uint32_t first, uint32_t count, const descriptor_table *t, uint32_t n_off, const uint32_t *off)
{
	scene_cl *d = sdata(cl); if (!d) return;
	if (st == shader_stage::all_compute)
	{
		// which set an offset belongs to isn't said; a call with several sets and offsets is put back for the first one
		for (uint32_t i = 0; i < count && first + i < 8; ++i) { auto &c = d->cset[first + i]; c.layout = l.handle; c.set = t[i].handle; c.off.clear(); if (!i && n_off) c.off.assign(off, off + n_off); }
		return;
	}
	for (uint32_t i = 0; i < count && first + i < 4; ++i) d->set[first + i] = t[i].handle;
	if (first == 0 && n_off) d->dyn0 = off[0];
	if (first == 3 && n_off) { d->dyn3 = off[0]; d->dyn3b = n_off > 1 ? off[1] : 0; }
}
static bool light_fmt(format f) { return f == format::r11g11b10_float || f == format::r16g16b16a16_float; }      // the second: upgraded by RenoDX
static bool half_of(const tex_info &t, const learned_t &L) { return t.w * 2 >= L.w && t.w * 2 <= L.w + 2 && t.h * 2 >= L.h && t.h * 2 <= L.h + 2; }
static std::atomic<uint32_t> g_water_count{ 0 };
// After the game's water.
static void fx_water(command_list *cl, scene_cl *d, const learned_t &L)
{
	std::lock_guard<std::mutex> lock(g_fx_m); d->water_done = true;
	if (!cfg.water_on || !tex_writable(d->water) || fx.w != L.w || fx.h != L.h || gi.w != L.w || gi.fresh || gi.last != d->ring) return;
	const auto there = [](uint64_t v) { return v && view_tex({ v }); }; if (!there(d->w_view[0]) || !there(d->w_view[1])) return;
	own_scope own; const VkCommandBuffer cb = reinterpret_cast<VkCommandBuffer>(cl->get_native()); const uint32_t k = d->ring & 1, ring = d->ring % RING; params_t p = fx_params(L); p.o2[2] = d->ring; p.o1[2] = p.o1[3];      // the picture rays look at is this frame's
	p.step = there(d->w_view[2]); time_begin(cb, ring, T_WATER);
	{
		const borrow a(cb, d, d->water);
		img_list l = { { 6, mine(fx.geo[k]) }, { 7, game(d->w_view[0]) }, { 8, game(d->w_view[1]) }, { 10, game(d->water_v, true) }, { 33, mine(gi.lit) } }; if (p.step) l.push_back({ 9, game(d->w_view[2]) }); if (p.gi_flags & 1) for (uint32_t i = 0; i < 4; ++i) l.push_back({ 29 + i, game(L.env_v[i]) });
		set_write(ring, 80, &p, sizeof(p), l); full_barrier(cb); set_bind(cb, ring, 80, P_WATER); vkCmdDispatch(cb, (L.w + 7) / 8, (L.h + 7) / 8, 1); full_barrier(cb);
	}
	time_end(cb, ring, T_WATER); ++g_water_count; fx_restore(d, cb);
}
// After the lamps: which of the passes to come collects fog, which smoke, which lays them over the picture.
static void effect_pass(command_list *cl, scene_cl *d, const learned_t &L, const tex_info *t, uint32_t n, bool depth)
{
	if (d->rt[0] == L.amb)
	{
		if (d->fog && !d->fog_done && n == 1 && is_read(d, d->fog)) fx_fog(cl, d, L);
		if (d->smoke && !d->smoke_done && n == 1 && is_read(d, d->smoke)) fx_smoke(cl, d, L);
		if (n == 2 && t[1].fmt == format::r8_unorm && depth) { if (glow_wanted() && !d->glow_drawn && d->glow_kept < 4) fx_glow(cl, d, L, false); d->kind = K_EFFECT; }
		else if (n == 1 && depth && d->glow_kept) d->kind = K_EFFECT;
		return;
	}
	const auto take = [&](int i, uint64_t &tx, uint64_t &v) { tx = d->rt[i]; v = d->rtv[i]; d->usage[tx] = static_cast<uint32_t>(resource_usage::render_target); };
	if (n == 2 && half_of(t[0], L) && t[0].fmt == format::r16g16b16a16_float && t[1].fmt == format::r16_float && !d->fog_done) take(0, d->fog, d->fog_v);
	else if (n == 2 && half_of(t[0], L) && t[0].fmt == format::r32g32b32a32_float && t[1].fmt == format::r32_float) { take(0, d->mom[0], d->mom_v[0]); take(1, d->mom[1], d->mom_v[1]); }
	else if (n == 1 && depth && d->mom[0] && half_of(t[0], L) && t[0].fmt == format::r16g16b16a16_float && !d->smoke_done) take(0, d->smoke, d->smoke_v);
	else if (n == 1 && d->glow_kept && light_fmt(t[0].fmt) && t[0].w * 2 <= L.w + 2 && t[0].fmt != format::r16g16b16a16_float) d->glow_over = true;      // the bloom: the picture is finished
}
static bool s_begin_pass(command_list *cl, uint32_t count, const render_pass_render_target_desc *rts, const render_pass_depth_stencil_desc *ds, render_pass_flags)
{
	scene_cl *d = sdata(cl); if (!d) return false;
	learned_t L; { std::lock_guard<std::mutex> lock(g_learn_m); L = g_learned; }
	if (d->ambient_done)
	{
		d->ambient_done = false;
		if (d->injected && L.ok) fx_apply_sun(cl, d, L);
	}
	if (!d->lamps_done && L.ok && (d->lamps_drawn || (d->sun_drawn && d->injected && d->ring - g_lamps_last > 8))) fx_lamps_air(cl, d, L);
	if (d->water_here) { d->water_here = false; if (++d->water_n >= scene_cl::water_of_frame && !d->water_done && L.ok && d->lamps_done) fx_water(cl, d, L); }      // it may take several passes: after the last one, going by the frame before
	d->kind = K_OTHER; d->w = d->h = 0; tex_info t[8]{}; uint32_t n = 0;
	for (uint32_t i = 0; i < count && i < 8; ++i)
	{
		if (!rts[i].view.handle) continue;
		const uint64_t tx = view_tex(rts[i].view); tex_get(tx, t[n]);
		if (n < 3) { d->rt[n] = tx; d->rtv[n] = rts[i].view.handle; }
		++n;
	}
	if (!n)
	{
		// the sun's shadow map: what throws shadows from out of view is drawn here
		tex_info z; if (cfg.scene_shadow && ds && ds->view.handle && tex_get(view_tex(ds->view), z) && z.h >= 1024 && z.w >= z.h && !(z.w == L.w && z.h == L.h)) { d->kind = K_SHADOW; d->w = z.w; d->h = z.h; }
		return false;
	}
	d->w = t[0].w; d->h = t[0].h; const bool depth = ds && ds->view.handle, big = d->w >= 640 && d->h >= 360;
	if (n >= 6 && depth && big) d->kind = K_MAIN;
	else if (n == 4 && depth && d->w == d->h && d->w <= 1024) d->kind = K_PROBE;
	else if (n == 2 && big && light_fmt(t[0].fmt) && light_fmt(t[1].fmt) && depth) d->kind = K_AMBIENT;
	else if (n == 2 && big && t[0].fmt == format::r16g16_float && t[1].fmt == format::r16g16_float && !depth) { std::lock_guard<std::mutex> lock(g_learn_m); g_motion_v = d->rtv[0]; }
	if (d->kind == K_AMBIENT && L.ok && !d->injected && d->primary && sn.ready && fx_wanted() && L.amb == d->rt[0] && L.sun == d->rt[1]) fx_trace(cl, d, L);
	if (d->injected && L.ok && d->rt[0] == L.amb && d->kind == K_OTHER && !d->lamps_done)
	{
		if (n == 1 && !depth) fx_keep(cl, d, L);
		else if (d->ring - g_lamps_last > 8 && (d->sun_drawn || d->ring - g_sun_last > 8)) fx_lamps_air(cl, d, L);      // no lamps here
	}
	if (d->injected && L.ok && d->lamps_done) effect_pass(cl, d, L, t, n, depth);
	return false;
}
static bool s_end_pass(command_list *cl) { if (scene_cl *d = sdata(cl)) { if (d->kind == K_AMBIENT && d->has_cam) d->ambient_done = true; d->kind = K_NONE; } return false; }

static std::atomic<uint32_t> g_left[6];      // draws of the picture: all, and the ones the scene leaves out, by reason
enum draw_form { D_INDEXED, D_PLAIN, D_CROWD };
static bool s_record(scene_cl *d, draw_form form, uint32_t idx, uint32_t insts, uint32_t first, int32_t voff, resource args = {}, uint64_t args_off = 0)
{
	if ( (d->kind != K_MAIN && d->kind != K_PROBE && d->kind != K_SHADOW) || !d->pf || (form != D_CROWD && idx < 3)) return false;
	const pfacts &p = *d->pf; const elem &pe = p.pos; const bool main = d->kind == K_MAIN;
	if (d->kind != K_SHADOW && (!p.has_ps || !p.ps.writes)) return false;      // depth only: drawn again with colours
	if (main) ++g_left[0];
	if (const int why = form == D_CROWD ? (p.vs.instanced ? 0 : 1) : insts != 1 || p.vs.instanced ? 1 : 0; why) { if (main) ++g_left[why]; return false; }
	if (const int why = !p.list || !p.has_pos ? 2 : p.vs.world < 0 ? 3 : p.vs.skinned && !p.has_skin ? 4 : (form != D_PLAIN && ((d->ib_size != 2 && d->ib_size != 4) || !d->ib)) || !d->vb[pe.binding] ? 5 : 0) { if (main) ++g_left[why]; return false; }
	if (d->set[0] != d->c_table) { desc_entry e; if (!desc_find(d->set[0], 0, e)) return false; d->c_table = d->set[0]; d->c_buf = e.handle; d->c_off = e.offset; }
	sdraw x{}; mesh_key &k = x.key;
	x.vb = d->vb[pe.binding]; x.ib = form == D_PLAIN ? 0 : d->ib; x.cb = d->c_buf; x.cb_off = d->c_off + d->dyn0; x.o_world = p.vs.world; x.o_flags = p.vs.flags; x.o_skin = p.vs.skin_row; x.o_offset = p.vs.offset; x.kind = static_cast<uint8_t>(d->kind);
	k.vb_off = d->vb_off[pe.binding]; k.ib_off = form == D_PLAIN ? 0 : d->ib_off; k.first = first; k.count = idx; k.voff = voff; k.stride = pe.stride ? pe.stride : d->vb_stride[pe.binding]; k.pos = pe.offset; k.isize = static_cast<uint8_t>(form == D_PLAIN ? 0 : d->ib_size); k.pfmt = pos_fmt(pe.fmt); k.pad = p.terrain ? 1 : 0;
	if (!k.stride) return false;
	if (p.has_uv && p.uv.binding == pe.binding) { k.uv_ok = 1; k.uv = p.uv.offset; k.uvfmt = p.uv.fmt == format::r32g32_float || p.uv.fmt == format::r32g32b32a32_float; }
	else if (p.has_uv && !p.vs.skinned && d->vb[p.uv.binding])      // where the texture sits is in another buffer
	{
		k.va_stride = p.uv.stride ? p.uv.stride : d->vb_stride[p.uv.binding]; k.uvfmt = p.uv.fmt == format::r32g32_float || p.uv.fmt == format::r32g32b32a32_float;
		if (k.va_stride) { k.uv_ok = 2; k.uv = p.uv.offset; x.va = d->vb[p.uv.binding]; k.va_off = d->vb_off[p.uv.binding]; }
	}
	if (p.vs.skinned && form != D_INDEXED) return false;
	if (p.vs.skinned)
	{
		k.skinned = 1; k.jfmt = skin_fmt(p.joint.fmt); k.wfmt = skin_fmt(p.weight.fmt); k.joint = p.joint.offset; k.weight = p.weight.offset;
		if (p.joint.binding != pe.binding) { x.va = d->vb[p.joint.binding]; k.va_off = d->vb_off[p.joint.binding]; k.va_stride = p.joint.stride ? p.joint.stride : d->vb_stride[p.joint.binding]; if (!x.va || !k.va_stride) return false; }
		if (d->set[3] != d->r_table) { desc_entry e; if (!desc_find(d->set[3], 0, e)) return false; d->r_table = d->set[3]; d->r_buf = e.handle; d->r_off = e.offset; }
		x.rows = d->r_buf; x.rows_off = d->r_off + d->dyn3;
	}
	if (p.ps.diffuse >= 0)
	{
		if (d->set[1] != d->v_table || p.ps.diffuse != d->v_bind)
		{
			desc_entry e; d->v_table = d->set[1]; d->v_bind = p.ps.diffuse; d->v_view = desc_find(d->set[1], static_cast<uint32_t>(p.ps.diffuse), e) ? e.handle : 0;
			if (d->v_view) { std::shared_lock<std::shared_mutex> lock(g_res_m); if (!g_flat_views.count(d->v_view)) d->v_view = 0; }
		}
		x.view = d->v_view;
	}
	{
		std::shared_lock<std::shared_mutex> lock(g_res_m);
		const auto v = g_bufs.find(x.vb), i = x.ib ? g_bufs.find(x.ib) : v, a = x.va ? g_bufs.find(x.va) : g_bufs.end();
		if (v == g_bufs.end() || i == g_bufs.end() || (x.va && a == g_bufs.end())) return false;
		k.vb = v->second.id; k.ib = x.ib ? i->second.id : 0; k.va = x.va ? a->second.id : 0;
	}
	if (form == D_CROWD)
	{
		desc_entry e0, e1; if (p.vs.skinned || !desc_find(d->set[3], 0, e0) || !desc_find(d->set[3], 1, e1)) return false;
		x.args = args.handle; x.args_off = args_off; x.things = e0.handle; x.things_off = e0.offset + d->dyn3; x.list = e1.handle; x.list_off = e1.offset + d->dyn3b;
		if (d->crowds.size() < MAX_IM) d->crowds.push_back(x);
	}
	else if (d->draws.size() < MAX_DRAWS) d->draws.push_back(x);
	return false;
}
static bool s_draw_indexed(command_list *cl, uint32_t idx, uint32_t insts, uint32_t first, int32_t voff, uint32_t) { scene_cl *d = sdata(cl); if (d && d->kind == K_EFFECT) d->glow_drawn = true; return d ? s_record(d, D_INDEXED, idx, insts, first, voff) : false; }
static bool s_indirect(command_list *cl, indirect_command type, resource b, uint64_t off, uint32_t count, uint32_t stride)
{
	scene_cl *d = sdata(cl); if (!d || type != indirect_command::draw_indexed || !cfg.scene_plants) return false;
	for (uint32_t i = 0; i < count && i < 64; ++i) s_record(d, D_CROWD, 0, 1, 0, 0, b, off + static_cast<uint64_t>(i) * stride);
	return false;
}
static bool s_draw(command_list *cl, uint32_t verts, uint32_t insts, uint32_t first, uint32_t)
{
	scene_cl *d = sdata(cl);
	if (d && d->pf && d->pf->vs.world >= 0 && verts >= 3) s_record(d, D_PLAIN, verts, insts, 0, static_cast<int32_t>(first));      // the ground
	if (!d || !d->pf || verts > 6 || !d->pf->has_ps) return false;
	const shader_facts &f = d->pf->ps; desc_entry e;
	if (f.orig >= 0 && d->w >= 640 && desc_find(d->set[1], f.orig, e)) { std::lock_guard<std::mutex> lock(g_learn_m); g_orig_v = e.handle; }
	if (f.water && d->injected && d->kind != K_MAIN)
	{
		learned_t L; { std::lock_guard<std::mutex> lock(g_learn_m); L = g_learned; }
		if (L.ok && d->w == L.w && d->h == L.h && d->water_done) d->water_here = true;      // counted only
		else if (L.ok && d->w == L.w && d->h == L.h)
		{
			d->water = d->rt[0]; d->water_v = d->rtv[0]; d->water_here = true; const int8_t at[3] = { f.w_depth, f.w_mask, f.w_refl }; for (int i = 0; i < 3; ++i) if (at[i] >= 0) d->w_view[i] = desc_find(d->set[1], static_cast<uint32_t>(at[i]), e) ? e.handle : 0;
			static bool told = false; if (!told) { told = true; logf("[effects] Water found: depth %d, mask %d, its own mirroring of the picture %d, drawn %s.", d->w_view[0] != 0, d->w_view[1] != 0, d->w_view[2] != 0, d->water == L.amb ? "into the picture" : "elsewhere"); }
		}
	}
	if (f.sun && d->injected && d->kind == K_OTHER) { d->sun_drawn = true; g_sun_last = d->ring; }
	if (f.lamps && d->kind == K_OTHER && !d->lamps_drawn)
	{
		learned_t L; { std::lock_guard<std::mutex> lock(g_learn_m); L = g_learned; }
		if (L.ok && d->injected && d->rt[0] == L.amb)
		{
			d->lamps_drawn = true; g_lamps_last = d->ring; d->l_bins = desc_find(d->set[1], f.bins, e) ? e.handle : 0; d->l_groups = desc_find(d->set[1], f.gbuf[4], e) ? e.handle : 0;
			for (uint32_t i = 0; i < 2; ++i) { const bool there = desc_find(d->set[3], i, e); d->l_buf[i] = there ? e.handle : 0; d->l_off[i] = there ? e.offset + (i ? d->dyn3b : d->dyn3) : 0; }
			static bool told = false; if (!told) { told = true; logf("[effects] Lamp pass found: list %d, groups %d, places %d, colours %d.", d->l_bins != 0, d->l_groups != 0, d->l_buf[0] != 0, d->l_buf[1] != 0); }
		}
		return false;
	}
	if (!f.ambient || d->kind != K_AMBIENT || !desc_find(d->set[0], 0, e)) return false;
	d->cam = e.handle; d->cam_off = e.offset + d->dyn0; d->has_cam = true;
	learned_t L; L.w = d->w; L.h = d->h; L.amb = d->rt[0]; L.sun = d->rt[1]; L.amb_v = d->rtv[0]; L.sun_v = d->rtv[1]; L.f = f;
	const auto view = [&](int b) { desc_entry x; return b >= 0 && desc_find(d->set[1], static_cast<uint32_t>(b), x) ? x.handle : 0; };
	L.depth_v = view(f.gbuf[1]); L.normal_v = view(f.gbuf[2]); L.mat_v = view(f.gbuf[3]); L.mat = view_tex({ L.mat_v }); L.alb_v = view(f.gbuf[0]); for (int i = 0; i < 4; ++i) L.env_v[i] = view(f.env[i]);
	std::lock_guard<std::mutex> lock(g_learn_m);
	L.motion_v = g_motion_v; L.orig_v = g_orig_v;
	const auto there = [](uint64_t v) { return v && view_tex({ v }); };
	if (!there(L.orig_v)) L.orig_v = 0;
	if (!there(L.alb_v)) L.alb_v = 0;
	for (uint64_t &v : L.env_v) if (!there(v)) v = 0;
	L.ok = there(L.depth_v) && there(L.normal_v) && L.mat && there(L.motion_v) && f.inv_proj >= 0 && f.inv_view >= 0 && f.view_pos >= 0 && f.clip >= 0 && f.sun_dir >= 0 && f.sun_col >= 0 && f.vp >= 0 && f.dejitter >= 0 && f.aa >= 0;
	static int told = -1; const int state = L.ok;
	if (told != state)
	{
		told = state; logf("[effects] Lighting pass found, %ux%u: %s (depth %d, normals %d, materials %d, motion %d, painted occlusion %d, colours %d, surroundings %d %d %d %d, their blend %d %d, world-up %d).", L.w, L.h, L.ok ? "all there" : "something is missing", there(L.depth_v), there(L.normal_v), L.mat != 0, there(L.motion_v), L.orig_v != 0, L.alb_v != 0, L.env_v[0] != 0, L.env_v[1] != 0, L.env_v[2] != 0, L.env_v[3] != 0, f.probe_blend, f.probe_near, f.world_up);
		logf("[effects] Places in its constants: inverse projection %d, inverse view %d, eye %d, clip %d, sun %d, sun colour %d, view-projection %d, jitter %d, anti-aliasing %d, render offset %d.", f.inv_proj, f.inv_view, f.view_pos, f.clip, f.sun_dir, f.sun_col, f.vp, f.dejitter, f.aa, f.offset);
	}
	g_learned = L;
	return false;
}
static void s_barrier(command_list *cl, uint32_t n, const resource *r, const resource_usage *, const resource_usage *b)
{
	scene_cl *d = sdata(cl); if (!d) return;
	learned_t L; { std::lock_guard<std::mutex> lock(g_learn_m); L = g_learned; } const uint64_t a = L.amb, s = L.sun, m = L.mat;
	for (uint32_t i = 0; i < n; ++i)
	{
		const uint64_t h = r[i].handle; if (!h) continue;
		// the picture is about to be read with effects in it
		if (h == a && d->glow_kept && d->glow_drawn && !d->glow_over && d->glow_made < 4 && L.ok && d->kind == K_NONE && (static_cast<uint32_t>(b[i]) & static_cast<uint32_t>(resource_usage::shader_resource)) && use_of(d, a) == VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL) fx_glow(cl, d, L, true);
		if (h == a || h == s || h == m || h == d->fog || h == d->smoke || h == d->mom[0] || h == d->mom[1]) d->usage[h] = static_cast<uint32_t>(b[i]);
	}
}
static void s_execute_secondary(command_list *cl, command_list *sec)
{
	scene_cl *d = sdata(cl), *const s = sdata(sec);
	if (!d || !s) return;
	d->draws.insert(d->draws.end(), s->draws.begin(), s->draws.end()); d->crowds.insert(d->crowds.end(), s->crowds.begin(), s->crowds.end());
	if (s->has_cam) { d->cam = s->cam; d->cam_off = s->cam_off; d->has_cam = true; }
}
static void s_execute(command_queue *q, command_list *cl)
{
	scene_cl *d = sdata(cl); if (!d) return;
	d->primary = true;
	if (!fx_wanted()) { sn.ready = false; sn.pending.clear(); sn.crowd_pending.clear(); return; }
	if (!(static_cast<uint32_t>(q->get_type()) & static_cast<uint32_t>(command_queue_type::graphics))) return;
	sn.pending.insert(sn.pending.end(), d->draws.begin(), d->draws.end());
	sn.crowd_pending.insert(sn.crowd_pending.end(), d->crowds.begin(), d->crowds.end());
	if (d->has_cam) scene_submit(q, d);
	else if (sn.pending.size() > MAX_DRAWS * 2) { sn.pending.clear(); sn.crowd_pending.clear(); }
}
static bool s_copy_buffer(command_list *cl, resource, uint64_t, resource t, uint64_t, uint64_t)
{
	// written again: from here on another mesh
	if (g_own || !sn.ok) return false;
	constexpr uint32_t geo = static_cast<uint32_t>(resource_usage::vertex_buffer) | static_cast<uint32_t>(resource_usage::index_buffer);
	std::unique_lock<std::shared_mutex> lock(g_res_m);
	const auto it = g_bufs.find(t.handle);
	if (it == g_bufs.end() || !(static_cast<uint32_t>(it->second.usage) & geo)) return false;
	{ std::lock_guard<std::mutex> l(g_dead_m); g_dead.push_back(it->second.id); }
	it->second.id = ++g_buf_ids;
	return false;
}
// What is about to be deleted must not be used by the next list.
static void s_view_gone(uint64_t v)
{
	scene_view_gone(v);
	std::lock_guard<std::mutex> lock(g_learn_m);
	const learned_t &L = g_learned;
	if (v == L.amb_v || v == L.sun_v || v == L.mat_v || v == L.depth_v || v == L.normal_v || v == L.motion_v || v == L.orig_v || v == L.alb_v || v == L.env_v[0] || v == L.env_v[1] || v == L.env_v[2] || v == L.env_v[3]) g_learned.ok = false;
	if (v == g_motion_v) g_motion_v = 0;
	if (v == g_orig_v) g_orig_v = 0;
}
static void scene_log()
{
	if (!sn.ok) return;
	const uint64_t v = std::max<uint64_t>(sn.verify[0], 1);
	const std::string s = strf("%u objects (%u out of view, %u characters, %u of them out of view), %u meshes, %u waiting, %u too small to matter (under %.1f px), %llu MB (%llu MB saved by packing), %.2f ms on the processor, %u frames traced, %u with lamps, %u with light in the air, %u with bounce light and reflections. On the card: scene %.2f ms, occlusion and sun %.2f, lamps %.2f, air %.2f, bounce light %.2f, reflections %.2f, their denoiser %.2f, fog %.2f, smoke %.2f, glow %.2f, water %.2f (%u, %u, %u, %u frames)", sn.n_inst, sn.n_kept, sn.n_skin, sn.n_seen2, sn.n_mesh, sn.n_wait, sn.n_small, cfg.lod_px * sn.lod, static_cast<ull>(gpu.used >> 20), static_cast<ull>(sn.saved >> 20), sn.ms, g_fx_count.exchange(0), g_lamp_count.exchange(0), g_air_count.exchange(0), g_gi_count.exchange(0), g_gpu_ms[T_SCENE], g_gpu_ms[T_TRACE], g_gpu_ms[T_LAMPS], g_gpu_ms[T_AIR], g_gpu_ms[T_GI], g_gpu_ms[T_REFL], g_gpu_ms[T_NOISE], g_gpu_ms[T_FOG], g_gpu_ms[T_SMOKE], g_gpu_ms[T_GLOW], g_gpu_ms[T_WATER], g_fog_count.exchange(0), g_smoke_count.exchange(0), g_glow_count.exchange(0), g_water_count.exchange(0));
	const std::string c = sn.verify[0] ? strf("%.1f%% of the picture fits the scene (in front of it %.1f%%, behind %.1f%%, nothing there %.1f%%)", sn.verify[1] * 100.0 / v, sn.verify[2] * 100.0 / v, sn.verify[3] * 100.0 / v, sn.verify[4] * 100.0 / v) : "not checked yet";
	logf("[scene] %s. Check: %s.", s.c_str(), c.c_str());
	uint32_t l[6]; for (int i = 0; i < 6; ++i) l[i] = g_left[i].exchange(0);
	logf("[scene] The processor's part: reading back %.2f ms, the game's draws %.2f, objects %.2f, the rest %.2f.", sn.part[0], sn.part[1], sn.part[2], sn.part[3]);
	logf("[scene] %u plants and other things in crowds, %u meshes of them. %u pieces of ground. %u meshes with opacity micromaps%s. Crowds: %u draws with things in them, %u things; no room for %u, place changed for %u, left for another form %u, too far %u. Taken out because the picture shows what is behind them: %u remembered, %u drawn. %u characters posed anew.", sn.n_plants, sn.n_crowds, sn.n_terrain, sn.n_omm, sn.omm ? "" : " (not on this card)", sn.crowd_st[0], sn.crowd_st[1], sn.crowd_st[2], sn.crowd_st[3], sn.crowd_st[4], sn.crowd_st[5], sn.n_stale, sn.n_ghost, sn.n_posed);
	if (sn.planet[3] > 0) { const float dx = sn.eye[0] - sn.planet[0], dy = sn.eye[1] - sn.planet[1], dz = sn.eye[2] - sn.planet[2]; logf("[scene] Planet: radius %.0f m, %.0f m above it; its fog fades %.0f..%.0f m, %.0f..%.0f m. %u planets for rays.", sn.planet[3], std::sqrt(dx * dx + dy * dy + dz * dz) - sn.planet[3], sn.fade[0], sn.fade[0] + sn.fade[1], sn.fade[2], sn.fade[2] + sn.fade[3], sn.n_planets); }
	logf("[scene] %u objects remembered. Left out of %u draws: %u instanced, %u of another form, %u without a place, %u characters, %u other.", sn.n_known, l[0], l[1], l[2], l[3], l[4], l[5]);
	memset(sn.verify, 0, sizeof(sn.verify));
	std::lock_guard<std::mutex> lock(g_ui_m); g_ui_scene = s + ". " + c + ".";
}
