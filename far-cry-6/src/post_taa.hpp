// FC6's temporal anti-aliasing: finding it, tracing a frame, and switching it off.
// Included by rtgi_p1.cpp after its helpers (logf, to_d3d12, g_dir, g_frame).
//
// Pipeline handles change every launch, so passes are named by a hash of their pixel/compute shader.
// The TAA is recognised by its structure: a full-screen triangle into one full-resolution RGBA16F target,
// drawn once per frame, whose target alternates between two textures (history ping-pong).
//
// F2: trace one frame (every draw, dispatch, barrier and render-target bind, in submission order) to
//     fc6_rtgi_dump\trace_NN.txt.
// F3: TAA off. A detected temporal pass is skipped and its input (the last full-resolution RGBA16F texture
//     that went from render target to shader read in that command list) is copied into its target.
//     Cycles: on / all temporal passes off / only the 1st off / only the 2nd off.
#pragma once
#include <shared_mutex>
#include <string>
#include "entity_vs.h"

// Things FC6 leaves out of its ray-tracing scene (entities.hpp): what a draw needs to be skinned again.
struct ent_constants   // p1_skin.hlsl's SkinDraw
{
	uint32_t count, first; int32_t voffset; uint32_t out, mode, regs, regs2, pstride, poff, sstride, woff0, ioff0, woff1, ioff1, iboff, draw;
	float origin[3]; uint32_t key;
	float pcam[3], focal, pfwd[3]; uint32_t h0; float hshift[3]; uint32_t hn, hout, bones[4];   // (h: this mesh in the last build) last frame's camera (relative to origin), the main view's focal length, last frame's view direction
};
struct ent_pipe { const entity_vs *vs; uint32_t ps, po, ss, wo[2], io[2], fmts; bool holes; };   // streams and offsets of position, weights, bone indices
struct ent_draw { const entity_vs *vs; uint64_t table, key, vb, sb, ib; uint32_t count, pass; ent_constants c; };   // pass 1 = G-buffer, else a shadow map's
struct ent_mark   // our GI passes are in this list
{
	float *flag = nullptr; uint64_t tlas = 0; ID3D12Resource *pos = nullptr; float origin[3] = {};
	float cam[3] = {}, fwd[3] = {}, right[3] = {}, pcam[3] = {}, pfwd[3] = {}, focal = 0, dt = 0;   // the view, the last one, seconds between them (0 = no last one)
	bool cut = false; uint32_t size = 0;                                                          // the picture cut to another place; its width
	bool body = false;                                                                            // put the player's body in
};
struct fx_pipe;                                                   // effects.hpp
static std::atomic<int> g_entities{ 0 };                          // settings: characters and moving things in the ray tracing
static bool g_ent_hooked = false;                                 // on at start: FC6's draws are being followed
static std::atomic<uint32_t> g_ent_skipped{ 0 }, g_ent_pass{ 1 };

struct __declspec(uuid("6d0b3c1e-2f7a-4c55-9a51-fc6a7a000001")) taa_cl
{
	uint64_t gfx = 0, cs = 0;          // bound pipelines
	uint32_t rt_count = 0;
	uint64_t rt0 = 0, dsv = 0;          // resources
	bool full_draw = false;             // a 3-corner draw went into rt0 since it was bound
	uint64_t last_to_srv = 0;           // last full-res RGBA16F texture: render target -> shader read
	D3D12_RESOURCE_STATES last_to_srv_state = D3D12_RESOURCE_STATE_COMMON;
	int temporal_idx = 0;               // temporal passes seen in this list
	uint64_t layout[2] = {};            // bound root signatures: 0 graphics, 1 compute
	uint64_t tables[2][16] = {};        // bound descriptor tables per root parameter
	std::vector<std::string> lines;     // F2 trace
	// The rest of FC6's root arguments, so its state can be put back after Ray Reconstruction ran in its list
	uint64_t pc_mask[2][16] = {};       // root constants: which dwords are set
	uint32_t pc[2][16][64] = {};
	uint8_t rd_type[2][16] = {};        // root descriptors: 1 CBV, 2 SRV, 3 UAV
	uint64_t rd_va[2][16] = {};
	uint64_t last_pipe = 0;             // last pipeline set (graphics or compute: one slot in D3D12)
	uint64_t last_rt = 0;               // or the last ray tracing state object, if that came after it
	uint64_t rr_color = 0;              // temporal pass #1's input: FC6's composite before SMAA and TAA
	uint64_t tlas_va = 0;               // last acceleration structure FC6 bound as a root SRV in this list
	D3D12_RESOURCE_STATES rr_color_state = D3D12_RESOURCE_STATE_COMMON;
	bool rr_up_pending = false;         // RR upscaled in this list: the next draw should be FC6's upscale pass
	bool pmask_known = false;           // FC6's particle mask (R8 of the forward pass): its state in this list
	D3D12_RESOURCE_STATES pmask_state = D3D12_RESOURCE_STATE_COMMON;
	const ent_pipe *epipe = nullptr;    // the bound pipeline draws single objects (entities.hpp)
	uint32_t epass = 0;                 // 0 = not a pass we take from, 1 = G-buffer, else one number per shadow map
	uint64_t elayout = 0;               // root signature known to have FC6's constant buffer table
	struct { uint64_t res, off; uint32_t stride; } vbs[8] = {};
	uint64_t ibr = 0, ibo = 0; uint32_t ibs = 0;
	std::vector<ent_draw> ent; ent_mark mark;
	int sun = 0; uint64_t sun_mask = 0;   // sun shadows: 1 = traced in this list, waiting for FC6's shadow mask (that texture)
	// glowing effects (effects.hpp): the bound pipeline draws some; FC6's lit picture and its state; targets and viewport, to put them back
	fx_pipe *fx = nullptr, *wet = nullptr; uint32_t fxw = 0, fxh = 0, dsw = 0, dsh = 0;   // wet: it draws water; size of the depth buffer
	uint64_t scene = 0; D3D12_RESOURCE_STATES scene_state = D3D12_RESOURCE_STATE_COMMON;
	uint32_t sref = ~0u;   // the stencil reference, once FC6 sets it in this list
	uint64_t rtvh[8] = {}, dsvh = 0; D3D12_VIEWPORT vp = {}; D3D12_RECT sc = {}; uint32_t n_vp = 0, n_sc = 0;
};
static std::atomic<uint64_t> g_rr_pmask{ 0 };   // FC6's particle / transparency mask (the R8 its TAA reads), for RR
static std::atomic<int> g_rr_pmask_on{ 1 };     // settings: hand it to RR as the "bias current colour" mask
static bool rr_evaluate(command_list *cl, taa_cl *s);   // rr.hpp
static bool rr_upscale_replace(command_list *cl, taa_cl *s, uint32_t vc, uint32_t ic, uint64_t ps_hash);   // rr.hpp
static bool rr_active();                                // rr.hpp
static void lamps_on_dispatch(command_list *cl, uint32_t x, uint32_t y, uint32_t z);   // rr.hpp
// FC6's pipelines that sort its lamps into depth slices [0], and that read the picture's exposure as their first texture [1].
// Which fog shader runs depends on the place; the light shafts' one (ff81861f) ran in every captured frame.
// [2]: the pass that lays fog and haze over the picture, [3]: the one that turns the sky cube into light probes (p1_fog.hlsl).
static std::atomic<uint64_t> g_lamp_pipe[4][16];
static void lamp_pipe_note(uint64_t hash, uint64_t handle)
{
	static const uint64_t expo[] = { 0xff81861f7c8313cbull, 0x58f188aaeb73f5c8ull, 0x0c115c2853fb5c1eull, 0xe8134ecbcb528063ull, 0x9807fa4d1a7b199bull };
	const int k = hash == 0xb134f95c6f7f22dbull ? 0 : hash == 0x5e3cb37dec73b88eull ? 2 : hash == 0x9f37d4da9bef9756ull ? 3 : std::find(std::begin(expo), std::end(expo), hash) != std::end(expo) ? 1 : -1;
	if (k < 0) return;
	static std::atomic<uint32_t> n[4];
	g_lamp_pipe[k][n[k]++ & 15] = handle;
}
static int lamp_pipe_of(uint64_t handle)
{
	for (int k = 0; k < 4; ++k) for (auto &h : g_lamp_pipe[k]) { const uint64_t v = h.load(std::memory_order_relaxed); if (v == handle && v) return k; if (!v) break; }
	return -1;
}
static void sun_on_barrier(command_list *cl, taa_cl *s, uint64_t res, const resource_desc &d, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to);   // rr.hpp
static fx_pipe *fx_pipe_of(device *dev, pipeline_layout layout, uint32_t count, const pipeline_subobject *subs, uint64_t vs_hash);   // effects.hpp
static fx_pipe *water_pipe_of(device *dev, pipeline_layout layout, uint32_t count, const pipeline_subobject *subs, uint64_t vs_hash);   // effects.hpp
static void water_on_draw(command_list *cl, taa_cl *s, uint32_t n, uint32_t ic, uint32_t first, uint32_t fi);   // effects.hpp
static void fx_on_draw(command_list *cl, taa_cl *s, uint32_t n, uint32_t ic, uint32_t first, int32_t vo, uint32_t fi);               // effects.hpp
static bool g_fx_hooked = false;                        // on at start: FC6's effect draws are being followed

struct pipe_info { uint64_t hash = 0; uint8_t kind = 0; const ent_pipe *ent = nullptr; fx_pipe *wet = nullptr; fx_pipe *fx = nullptr; };   // kind 1 = graphics, 2 = compute
struct temporal_info
{
	uint64_t last_frame = ~0ull, last_rt = 0, prev_rt = 0, multi_until = 0;
	uint32_t alternations = 0, this_frame = 0;
	bool logged = false;
};

// Root signatures: which root parameters are descriptor tables, and their ranges (to name what a pass reads).
struct layout_range { uint32_t offset, count, reg, space; uint8_t kind; };   // kind 0 = SRV, 1 = UAV, 2 = other
struct layout_info { std::vector<std::vector<layout_range>> params; };
static std::unordered_map<uint64_t, layout_info> g_layouts;        // guarded by g_pipe_mutex

static std::shared_mutex g_pipe_mutex;
static std::unordered_map<uint64_t, pipe_info> g_pipes;
static std::mutex g_taa_mutex;                                    // guards everything below
static std::unordered_map<uint64_t, temporal_info> g_temporal;    // by pipeline
static std::atomic<uint32_t> g_bb_w{ 0 }, g_bb_h{ 0 };
static std::atomic<int> g_taa_mode{ 0 };                          // F3
static std::atomic<uint32_t> g_taa_skipped{ 0 }, g_taa_failed{ 0 };
#ifdef FC6_RELEASE
static constexpr struct { constexpr bool load(std::memory_order) const { return false; } } g_trace_armed, g_trace_on;   // no frame traces
#else
static std::atomic<bool> g_trace_armed{ false }, g_trace_on{ false };
#endif
static uint64_t g_trace_flush_at = 0;
static std::string g_trace_buf;
static uint32_t g_trace_lines = 0;
static constexpr uint32_t TRACE_MAX_LINES = 60000;

static uint64_t shader_hash(const void *code, size_t size)
{
	const auto *b = static_cast<const uint8_t *>(code);
	if (size >= 20 && memcmp(b, "DXBC", 4) == 0)
	{
		uint64_t a, c;
		memcpy(&a, b + 4, 8); memcpy(&c, b + 12, 8);
		if (a | c) return a ^ (c * 0x9E3779B97F4A7C15ull);
	}
	uint64_t h = 1469598103934665603ull;   // FNV-1a
	for (size_t i = 0; i < size; ++i) { h ^= b[i]; h *= 1099511628211ull; }
	return h;
}

static std::unordered_map<uint64_t, uint8_t> g_ent_layouts;       // root signatures with FC6's table (guarded by g_pipe_mutex)
static std::atomic<uint32_t> g_ent_pipes{ 0 }, g_ent_holes{ 0 }, g_ent_glass{ 0 };

// Does a pixel shader throw pixels away (alpha test)? DXIL names the operations it uses in its symbol table, 6 bits a letter
// at any bit offset: look for "dx.op.discard".
static bool dxil_discards(const void *code, size_t size)
{
	static const uint64_t want = [] { uint64_t v = 0; const char *s = "op.discard"; for (int i = 0; i < 10; ++i) { const char c = s[i]; v |= uint64_t(c >= 'a' && c <= 'z' ? c - 'a' : 62) << (6 * i); } return v; }();
	const auto *b = static_cast<const uint8_t *>(code);
	for (size_t i = 0; i + 9 <= size; ++i)
	{
		uint64_t v; memcpy(&v, b + i, 8);
		const uint64_t hi = b[i + 8];
		for (int s = 0; s < 8; ++s)
			if (((s ? v >> s | hi << (64 - s) : v) & 0x0FFFFFFFFFFFFFFFull) == want) return true;
	}
	return false;
}

// Bytes of an input element; also its size class for p1_skin.hlsl (0 = 8 bit, 1 = 16 bit, 2 = 32 bit, 3 = BGRA8), 15 = not handled
static uint32_t elem_size(format f, uint32_t &cls)
{
	cls = 15;
	switch (f)
	{
	case format::r8g8b8a8_unorm: case format::r8g8b8a8_uint: cls = 0; return 4;
	case format::b8g8r8a8_unorm: cls = 3; return 4;
	case format::r16g16b16a16_unorm: case format::r16g16b16a16_uint: cls = 1; return 8;
	case format::r32g32b32a32_float: case format::r32g32b32a32_uint: cls = 2; return 16;
	case format::r16g16b16a16_sint: case format::r16g16b16a16_snorm: case format::r16g16b16a16_float: case format::r32g32_float: return 8;
	case format::r8g8b8a8_snorm: case format::r8g8b8a8_sint: case format::r10g10b10a2_unorm: case format::r16g16_sint: case format::r16g16_snorm:
	case format::r16g16_unorm: case format::r16g16_float: case format::r32_float: case format::r32_uint: return 4;
	case format::r32g32b32_float: return 12;
	default: return 0;
	}
}

// Is this one of FC6's vertex shaders that draw a single object (entity_vs.h)? Then where its vertex data is.
static const ent_pipe *ent_pipe_of(uint64_t vs_hash, const pipeline_subobject *layout, bool holes)
{
	const entity_vs *b = g_entity_vs, *e = g_entity_vs + sizeof(g_entity_vs) / sizeof(g_entity_vs[0]);
	const entity_vs *v = std::lower_bound(b, e, vs_hash, [](const entity_vs &x, uint64_t h) { return x.hash < h; });
	if (v == e || v->hash != vs_hash || !layout || !layout->data) return nullptr;
	ent_pipe p = {}; p.vs = v;
	const auto *el = static_cast<const input_element *>(layout->data);
	uint32_t next[16] = {}, got = 0, wf = 15, bf = 15;
	bool ok = true;
	for (uint32_t i = 0; i < layout->count && ok; ++i)
	{
		if (el[i].buffer_binding >= 16 || !el[i].semantic) { ok = false; break; }
		uint32_t c = 15; const uint32_t size = elem_size(el[i].format, c);
		const uint32_t at = el[i].offset == 0xffffffffu ? next[el[i].buffer_binding] : el[i].offset;
		next[el[i].buffer_binding] = at + size;
		const uint32_t si = el[i].semantic_index;
		const auto is = [&](const char *n) { return _stricmp(el[i].semantic, n) == 0; };
		if (is("CS_Position") && si == 0) { ok = el[i].format == format::r16g16b16a16_sint && el[i].instance_step_rate == 0; p.ps = el[i].buffer_binding; p.po = at; got |= 1; }
		else if (is("CS_BlendWeights") && si < 2) { ok = c != 15 && (wf == 15 || wf == c); wf = c; p.wo[si] = at; if (got & 6) ok = ok && p.ss == el[i].buffer_binding; p.ss = el[i].buffer_binding; got |= 2u << (si * 2); }
		else if (is("CS_BlendIndices") && si < 2) { ok = c != 15 && (bf == 15 || bf == c); bf = c; p.io[si] = at; if (got & 6) ok = ok && p.ss == el[i].buffer_binding; p.ss = el[i].buffer_binding; got |= 4u << (si * 2); }
	}
	const uint32_t mode = v->mode & 3, need = mode < 2 ? 1u : mode == 2 ? 7u : 31u;
	if (!ok || (got & need) != need || p.ps >= 8 || p.ss >= 8)
	{
		static std::atomic<int> logs{ 0 };
		if (logs.fetch_add(1) < 6)
		{
			std::string t;
			for (uint32_t i = 0; i < layout->count; ++i) { char x[96]; snprintf(x, sizeof(x), " %s%u:f%u@%u/%u", el[i].semantic ? el[i].semantic : "?", el[i].semantic_index, static_cast<uint32_t>(el[i].format), el[i].offset, el[i].buffer_binding); t += x; }
			logf("[entities] Vertex layout not handled, vs %016llx:%s", static_cast<unsigned long long>(vs_hash), t.c_str());
		}
		++g_ent_skipped;
		return nullptr;
	}
	if (mode < 2) { p.ss = p.ps; wf = bf = 0; }
	p.fmts = wf << 8 | bf << 12; p.holes = holes; if (holes) ++g_ent_holes;
	++g_ent_pipes;
	return new ent_pipe(p);   // kept for the process's life: command lists point at them (a few thousand x 48 bytes)
}

static void on_init_pipeline(device *dev, pipeline_layout layout, uint32_t count, const pipeline_subobject *subs, pipeline p)
{
	pipe_info info;
	if (g_ent_hooked || g_fx_hooked)
	{
		const pipeline_subobject *il = nullptr; const shader_desc *pd = nullptr; uint64_t vs = 0; bool blends = false, writes = true;
		for (uint32_t i = 0; i < count; ++i)
		{
			if (subs[i].type == pipeline_subobject_type::input_layout && subs[i].count) il = &subs[i];
			else if (subs[i].type == pipeline_subobject_type::pixel_shader && subs[i].count && subs[i].data) pd = static_cast<const shader_desc *>(subs[i].data);
			else if (subs[i].type == pipeline_subobject_type::blend_state && subs[i].count && subs[i].data) blends = static_cast<const blend_desc *>(subs[i].data)->blend_enable[0];
			else if (subs[i].type == pipeline_subobject_type::depth_stencil_state && subs[i].count && subs[i].data) writes = static_cast<const depth_stencil_desc *>(subs[i].data)->depth_write_mask;
			else if (subs[i].type == pipeline_subobject_type::vertex_shader && subs[i].count && subs[i].data)
			{
				const auto *d = static_cast<const shader_desc *>(subs[i].data);
				if (d->code && d->code_size) vs = shader_hash(d->code, d->code_size);
			}
		}
		// what is blended over the picture without depth (glass, dirt, stickers) is no shape that blocks light
		if (vs && il && g_ent_hooked)
		{
			if (blends && !writes) ++g_ent_glass;
			else info.ent = ent_pipe_of(vs, il, pd && pd->code && pd->code_size && dxil_discards(pd->code, pd->code_size));
		}
		if (vs && g_fx_hooked) { info.wet = water_pipe_of(dev, layout, count, subs, vs); info.fx = fx_pipe_of(dev, layout, count, subs, vs); }
	}
	for (uint32_t i = 0; i < count; ++i)
	{
		const bool ps = subs[i].type == pipeline_subobject_type::pixel_shader, cs = subs[i].type == pipeline_subobject_type::compute_shader;
		if (!(ps || cs) || subs[i].count == 0 || subs[i].data == nullptr) continue;
		const auto *d = static_cast<const shader_desc *>(subs[i].data);
		if (d->code == nullptr || d->code_size == 0) continue;
		info.hash = shader_hash(d->code, d->code_size);
		info.kind = ps ? 1 : 2;
	}
	if (info.kind == 2) lamp_pipe_note(info.hash, p.handle);
	if (info.kind == 0 && !info.ent && !info.fx && !info.wet) return;
	std::unique_lock<std::shared_mutex> lock(g_pipe_mutex);
	g_pipes[p.handle] = info;
}

// Descriptor tracking: which resource each CBV/SRV/UAV heap slot holds. ReShade only remembers this for
// views created in place, not for copies into the shader-visible heap, so copies are followed here.
static std::mutex g_desc_mutex;
static std::unordered_map<uint64_t, std::vector<uint64_t>> g_desc;   // heap -> resource per slot
static std::atomic<uint64_t> g_desc_copies{ 0 }, g_desc_updates{ 0 };

static uint64_t *desc_slot(uint64_t heap, uint32_t off)
{
	auto &v = g_desc[heap];
	if (off >= v.size())
	{
		if (off >= (1u << 21)) return nullptr;
		size_t n = reinterpret_cast<ID3D12DescriptorHeap *>(heap)->GetDesc().NumDescriptors;
		if (n <= off) n = off + 1;
		v.resize(n, 0);
	}
	return &v[off];
}

static bool on_update_tables(device *dev, uint32_t count, const descriptor_table_update *updates)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		const descriptor_table_update &u = updates[i];
		if (u.table.handle == 0 || u.count == 0) continue;
		descriptor_heap heap = { 0 }; uint32_t off = 0;
		dev->get_descriptor_heap_offset(u.table, u.binding, 0, &heap, &off);
		if (heap.handle == 0) continue;
		const bool view = u.type == descriptor_type::shader_resource_view || u.type == descriptor_type::unordered_access_view ||
			u.type == descriptor_type::buffer_shader_resource_view || u.type == descriptor_type::buffer_unordered_access_view;
		uint64_t res[64];
		const uint32_t n = u.count < 64 ? u.count : 64;
		for (uint32_t k = 0; k < n; ++k)
		{
			const resource_view v = view ? static_cast<const resource_view *>(u.descriptors)[k] : resource_view{ 0 };
			res[k] = v.handle ? dev->get_resource_from_view(v).handle : 0;
		}
		std::lock_guard<std::mutex> lock(g_desc_mutex);
		for (uint32_t k = 0; k < n; ++k)
			if (uint64_t *d = desc_slot(heap.handle, off + k)) *d = res[k];
		++g_desc_updates;
	}
	return false;
}

static bool on_copy_tables(device *dev, uint32_t count, const descriptor_table_copy *copies)
{
	// Per-frame copies into the shader-visible heap only matter for a trace: follow them only from the F2
	// press until the traced frame is over (views created at load time are always followed, that's rare).
	if (!g_trace_armed.load(std::memory_order_relaxed) && !g_trace_on.load(std::memory_order_relaxed))
		return false;
	std::lock_guard<std::mutex> lock(g_desc_mutex);
	for (uint32_t i = 0; i < count; ++i)
	{
		const descriptor_table_copy &c = copies[i];
		descriptor_heap sh = { 0 }, dh = { 0 }; uint32_t so = 0, dof = 0;
		dev->get_descriptor_heap_offset(c.source_table, c.source_binding, 0, &sh, &so);
		dev->get_descriptor_heap_offset(c.dest_table, c.dest_binding, 0, &dh, &dof);
		if (sh.handle == 0 || dh.handle == 0) continue;
		if (dh.handle == sh.handle && dof == so) continue;
		for (uint32_t k = 0; k < c.count; ++k)
		{
			uint64_t *src = desc_slot(sh.handle, so + k);
			uint64_t *dst = desc_slot(dh.handle, dof + k);   // may reallocate the same heap's vector: read after
			if (!dst) break;
			src = desc_slot(sh.handle, so + k);
			*dst = src ? *src : 0;
		}
		g_desc_copies += c.count;
	}
	return false;
}

static void on_init_layout(device *, uint32_t count, const pipeline_layout_param *params, pipeline_layout layout)
{
	layout_info li;
	li.params.resize(count);
	for (uint32_t i = 0; i < count; ++i)
	{
		const pipeline_layout_param &p = params[i];
		uint32_t n = 0; const uint8_t *r = nullptr; size_t stride = 0;
		if (p.type == pipeline_layout_param_type::descriptor_table) { n = p.descriptor_table.count; r = reinterpret_cast<const uint8_t *>(p.descriptor_table.ranges); stride = sizeof(descriptor_range); }
		else if (p.type == pipeline_layout_param_type::descriptor_table_with_flags) { n = p.descriptor_table_with_flags.count; r = reinterpret_cast<const uint8_t *>(p.descriptor_table_with_flags.ranges); stride = sizeof(descriptor_range_with_flags); }
		for (uint32_t k = 0; k < n && r; ++k)
		{
			const auto *d = reinterpret_cast<const descriptor_range *>(r + k * stride);
			const uint8_t kind = (d->type == descriptor_type::shader_resource_view || d->type == descriptor_type::buffer_shader_resource_view) ? 0 :
				(d->type == descriptor_type::unordered_access_view || d->type == descriptor_type::buffer_unordered_access_view) ? 1 : 2;
			li.params[i].push_back({ d->binding, d->count, d->dx_register_index, d->dx_register_space, kind });
		}
	}
	// FC6's object shaders all use one root signature: parameter 1 is a table with the constant buffers b0..b14
	const bool ent = count > 1 && li.params[1].size() == 1 && li.params[1][0].kind == 2 && li.params[1][0].reg == 0 && li.params[1][0].space == 0 &&
		li.params[1][0].count == 15 && li.params[1][0].offset == 0;
	std::unique_lock<std::shared_mutex> lock(g_pipe_mutex);
	if (ent) g_ent_layouts[layout.handle] = 1; else g_ent_layouts.erase(layout.handle);
	g_layouts[layout.handle] = std::move(li);
}

static void on_destroy_layout(device *, pipeline_layout layout)
{
	std::unique_lock<std::shared_mutex> lock(g_pipe_mutex);
	g_layouts.erase(layout.handle); g_ent_layouts.erase(layout.handle);
}

static void on_destroy_pipeline(device *, pipeline p)
{
	std::unique_lock<std::shared_mutex> lock(g_pipe_mutex);
	g_pipes.erase(p.handle);
}

static pipe_info pipe_of(uint64_t p)
{
	std::shared_lock<std::shared_mutex> lock(g_pipe_mutex);
	auto it = g_pipes.find(p);
	return it == g_pipes.end() ? pipe_info{} : it->second;
}

static taa_cl *taa_state(command_list *cl)
{
	taa_cl *s = cl->get_private_data<taa_cl>();
	return s ? s : cl->create_private_data<taa_cl>();
}

static void on_destroy_cl(command_list *cl)
{
	if (cl->get_private_data<taa_cl>()) cl->destroy_private_data<taa_cl>();
}

static void trace(taa_cl *s, const char *fmt, ...)
{
	char buf[4096];
	va_list a; va_start(a, fmt); vsnprintf(buf, sizeof(buf), fmt, a); va_end(a);
	if (s->lines.size() < 20000) s->lines.emplace_back(buf);
}

static const char *fmt_name(format f)
{
	switch (f)
	{
	case format::r16g16b16a16_float: case format::r16g16b16a16_typeless: return "RGBA16F";
	case format::r11g11b10_float: return "R11G11B10F";
	case format::r8g8b8a8_unorm: case format::r8g8b8a8_typeless: case format::r8g8b8a8_unorm_srgb: return "RGBA8";
	case format::r10g10b10a2_unorm: case format::r10g10b10a2_typeless: return "RGB10A2";
	case format::r16g16_float: return "RG16F";
	case format::r16g16_unorm: return "RG16";
	case format::r8g8_unorm: case format::r8g8_typeless: return "RG8";
	case format::r16_float: return "R16F";
	case format::r32_float: return "R32F";
	case format::r8_unorm: return "R8";
	case format::r32_uint: return "R32U";
	case format::r32g32_float: return "RG32F";
	case format::d32_float_s8_uint: case format::r32_g8_typeless: return "D32S8";
	case format::d32_float: case format::r32_typeless: return "D32/R32";
	case format::d16_unorm: case format::r16_typeless: return "D16";
	default: return nullptr;
	}
}

static std::string res_str(device *dev, uint64_t h)
{
	if (h == 0) return "-";
	const resource_desc d = dev->get_resource_desc(resource{ h });
	char b[96];
	if (d.type == resource_type::buffer)
		snprintf(b, sizeof(b), "%llx buffer %llu B", static_cast<unsigned long long>(h), static_cast<unsigned long long>(d.buffer.size));
	else
	{
		const char *n = fmt_name(d.texture.format);
		if (n) snprintf(b, sizeof(b), "%llx %ux%u %s", static_cast<unsigned long long>(h), d.texture.width, d.texture.height, n);
		else snprintf(b, sizeof(b), "%llx %ux%u fmt%u", static_cast<unsigned long long>(h), d.texture.width, d.texture.height, static_cast<uint32_t>(d.texture.format));
	}
	return b;
}

// FC6's TAA runs at the render size (the G-buffer's), which isn't always the back buffer's
static uint32_t taa_size_w() { const uint32_t w = g_render_w.load(std::memory_order_relaxed); return w ? w : g_bb_w.load(std::memory_order_relaxed); }
static uint32_t taa_size_h() { const uint32_t h = g_render_h.load(std::memory_order_relaxed); return h ? h : g_bb_h.load(std::memory_order_relaxed); }

static bool is_full_rgba16f(const resource_desc &d)
{
	return d.type == resource_type::texture_2d &&
		(d.texture.format == format::r16g16b16a16_float || d.texture.format == format::r16g16b16a16_typeless) &&
		d.texture.width == taa_size_w() && d.texture.height == taa_size_h();
}

static void on_bind_pipeline(command_list *cl, pipeline_stage stages, pipeline p)
{
	taa_cl *s = taa_state(cl);
	if (!s) return;
	// a ray tracing state object (SetPipelineState1) cannot go back through SetPipelineState
	if (stages == pipeline_stage::all_ray_tracing) { s->last_rt = p.handle; s->last_pipe = 0; return; }
	s->last_pipe = p.handle; s->last_rt = 0;
	if (stages == pipeline_stage::compute_shader) { s->cs = p.handle; return; }
	if (stages == pipeline_stage::all)
	{
		const pipe_info pi = pipe_of(p.handle);
		if (pi.kind == 2) s->cs = p.handle; else { s->gfx = p.handle; s->epipe = pi.ent; s->fx = pi.fx; s->wet = pi.wet; }
		return;
	}
	if ((static_cast<uint32_t>(stages) & static_cast<uint32_t>(pipeline_stage::pixel_shader)) != 0) { s->gfx = p.handle; s->epipe = nullptr; s->fx = s->wet = nullptr; }
}

static void on_bind_vbs(command_list *cl, uint32_t first, uint32_t count, const resource *buffers, const uint64_t *offsets, const uint32_t *strides)
{
	taa_cl *s = taa_state(cl);
	if (!s) return;
	for (uint32_t i = 0; i < count && first + i < 8; ++i) s->vbs[first + i] = { buffers[i].handle, offsets[i], strides ? strides[i] : 0 };
}
static void on_bind_ib(command_list *cl, resource buffer, uint64_t offset, uint32_t index_size)
{
	if (taa_cl *s = taa_state(cl)) { s->ibr = buffer.handle; s->ibo = offset; s->ibs = index_size; }
}
static void on_bind_viewports(command_list *cl, uint32_t first, uint32_t count, const viewport *v)
{
	taa_cl *s = taa_state(cl);   // shadow atlases: one tile after the other in the same target
	if (s && first == 0 && count && v) { s->vp = { v->x, v->y, v->width, v->height, v->min_depth, v->max_depth }; s->n_vp = count; }
	if (s && s->epass >= 2) s->epass = std::max(2u, ++g_ent_pass);
}

// A draw of a single object into the G-buffer or a shadow map: note what it takes to skin it again.
static void ent_note(taa_cl *s, uint32_t n, uint32_t ic, uint32_t first, int32_t vo)
{
	const ent_pipe &e = *s->epipe;
	if ((ic != 1 && !(e.vs->mode & 32)) || n < 3 || s->tables[0][1] == 0 || s->ibr == 0 || s->vbs[e.ps].res == 0 || s->vbs[e.ss].res == 0 || s->ent.size() >= 4096) return;
	if (s->elayout != s->layout[0])
	{
		std::shared_lock<std::shared_mutex> lock(g_pipe_mutex);
		if (g_ent_layouts.find(s->layout[0]) == g_ent_layouts.end()) return;
		s->elayout = s->layout[0];
	}
	const auto va = [](uint64_t res, uint64_t off) { return reinterpret_cast<ID3D12Resource *>(res)->GetGPUVirtualAddress() + off; };
	ent_draw d = {};
	d.vs = e.vs; d.table = s->tables[0][1]; d.pass = s->epass; d.count = n / 3 * 3;
	const uint64_t pv = va(s->vbs[e.ps].res, s->vbs[e.ps].off), sv = va(s->vbs[e.ss].res, s->vbs[e.ss].off), iv = va(s->ibr, s->ibo);
	d.vb = pv & ~3ull; d.sb = sv & ~3ull; d.ib = iv & ~3ull;
	ent_constants &c = d.c;
	c.count = d.count; c.first = first; c.voffset = vo; c.mode = (s->ibs == 4 ? 0x10u : 0u) | (e.holes ? 0x100u : 0u) | (e.vs->mode & 32 ? 0x200u : 0u); c.regs2 = e.fmts;
	c.pstride = s->vbs[e.ps].stride; c.poff = e.po + static_cast<uint32_t>(pv & 3); c.sstride = s->vbs[e.ss].stride;
	const uint32_t sl = static_cast<uint32_t>(sv & 3);
	c.woff0 = e.wo[0] + sl; c.ioff0 = e.io[0] + sl; c.woff1 = e.wo[1] + sl; c.ioff1 = e.io[1] + sl; c.iboff = static_cast<uint32_t>(iv & 3);
	uint64_t h = iv * 0x9E3779B97F4A7C15ull; h = (h ^ h >> 29) + first * 0xBF58476D1CE4E5B9ull; h = (h ^ h >> 31) * 0x94D049BB133111EBull + n; d.key = h ^ h >> 30;   // the mesh: where its indices are
	if ((c.pstride | c.poff) & 3) { ++g_ent_skipped; return; }
	s->ent.push_back(d);
}

// A new root signature resets every root argument.
static void touch_layout(taa_cl *s, int k, uint64_t layout)
{
	if (s->layout[k] == layout) return;
	s->layout[k] = layout;
	memset(s->tables[k], 0, sizeof(s->tables[k])); memset(s->pc_mask[k], 0, sizeof(s->pc_mask[k]));
	memset(s->rd_type[k], 0, sizeof(s->rd_type[k]));
}

static void on_bind_tables(command_list *cl, shader_stage stages, pipeline_layout layout, uint32_t first, uint32_t count, const descriptor_table *tables, uint32_t, const uint32_t *)
{
	taa_cl *s = taa_state(cl);
	if (!s) return;
	const uint32_t st = static_cast<uint32_t>(stages);
	for (int k = 0; k < 2; ++k)
	{
		if (!(st & (k ? 0x20u : 0x10u))) continue;
		touch_layout(s, k, layout.handle);
		for (uint32_t i = 0; i < count && first + i < 16; ++i) s->tables[k][first + i] = tables[i].handle;
	}
}

static void on_push_constants(command_list *cl, shader_stage stages, pipeline_layout layout, uint32_t param, uint32_t first, uint32_t count, const void *values)
{
	if (param >= 16 || first + count > 64) return;
	taa_cl *s = taa_state(cl);
	if (!s) return;
	const uint32_t st = static_cast<uint32_t>(stages);
	for (int k = 0; k < 2; ++k)
	{
		if (!(st & (k ? 0x20u : 0x10u))) continue;
		touch_layout(s, k, layout.handle);
		memcpy(&s->pc[k][param][first], values, count * 4);
		s->pc_mask[k][param] |= (count >= 64 ? ~0ull : ((1ull << count) - 1)) << first;
	}
}

static void on_push_descriptors(command_list *cl, shader_stage stages, pipeline_layout layout, uint32_t param, const descriptor_table_update &u)
{
	if (param >= 16 || u.count != 1 || u.descriptors == nullptr) return;
	uint8_t type = 0; uint64_t va = 0;
	if (u.type == descriptor_type::constant_buffer)
	{
		const auto &r = *static_cast<const buffer_range *>(u.descriptors);
		if (r.buffer.handle == 0) return;
		type = 1; va = reinterpret_cast<ID3D12Resource *>(r.buffer.handle)->GetGPUVirtualAddress() + r.offset;
	}
	else if (u.type == descriptor_type::buffer_shader_resource_view || u.type == descriptor_type::acceleration_structure)
	{ type = 2; va = *static_cast<const uint64_t *>(u.descriptors); }
	else if (u.type == descriptor_type::buffer_unordered_access_view)
	{ type = 3; va = *static_cast<const uint64_t *>(u.descriptors); }
	else return;
	taa_cl *s = taa_state(cl);
	if (!s) return;
	const uint32_t st = static_cast<uint32_t>(stages);
	for (int k = 0; k < 2; ++k)
	{
		if (!(st & (k ? 0x20u : 0x10u))) continue;
		touch_layout(s, k, layout.handle);
		s->rd_type[k][param] = type; s->rd_va[k][param] = va;
	}
	if (u.type == descriptor_type::acceleration_structure) s->tlas_va = va;
}

// Put FC6's pipeline state back after our own work (and NGX's) in its command list: descriptor heaps, root
// signatures, root arguments and the pipeline. Native calls: ReShade's own cache of the root signature and
// heaps still holds FC6's values (NGX bypasses it), so its API would skip them.
static void restore_state(command_list *cl, taa_cl *s)
{
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	device *dev = cl->get_device();
	ID3D12DescriptorHeap *heaps[2] = {}; UINT n = 0;
	for (int k = 0; k < 2; ++k)
		for (int i = 0; i < 16 && n < 2; ++i)
		{
			if (s->tables[k][i] == 0) continue;
			descriptor_heap h = {};
			dev->get_descriptor_heap_offset(descriptor_table{ s->tables[k][i] }, 0, 0, &h, nullptr);
			auto *hp = reinterpret_cast<ID3D12DescriptorHeap *>(h.handle);
			if (hp && hp != heaps[0] && (n == 0 || hp->GetDesc().Type != heaps[0]->GetDesc().Type)) heaps[n++] = hp;
		}
	if (n) l->SetDescriptorHeaps(n, heaps);
	for (int k = 1; k >= 0; --k)
	{
		if (s->layout[k] == 0) continue;
		auto *rs = reinterpret_cast<ID3D12RootSignature *>(s->layout[k]);
		if (k) l->SetComputeRootSignature(rs); else l->SetGraphicsRootSignature(rs);
		for (UINT i = 0; i < 16; ++i)
		{
			if (s->tables[k][i])
			{
				const D3D12_GPU_DESCRIPTOR_HANDLE h = { s->tables[k][i] };
				if (k) l->SetComputeRootDescriptorTable(i, h); else l->SetGraphicsRootDescriptorTable(i, h);
			}
			if (const uint64_t m = s->pc_mask[k][i])
				for (UINT b = 0; b < 64;)
				{
					if (!(m >> b & 1)) { ++b; continue; }
					UINT e = b; while (e < 64 && (m >> e & 1)) ++e;
					if (k) l->SetComputeRoot32BitConstants(i, e - b, &s->pc[k][i][b], b); else l->SetGraphicsRoot32BitConstants(i, e - b, &s->pc[k][i][b], b);
					b = e;
				}
			const uint64_t va = s->rd_va[k][i];
			switch (s->rd_type[k][i])
			{
			case 1: if (k) l->SetComputeRootConstantBufferView(i, va); else l->SetGraphicsRootConstantBufferView(i, va); break;
			case 2: if (k) l->SetComputeRootShaderResourceView(i, va); else l->SetGraphicsRootShaderResourceView(i, va); break;
			case 3: if (k) l->SetComputeRootUnorderedAccessView(i, va); else l->SetGraphicsRootUnorderedAccessView(i, va); break;
			default: break;
			}
		}
	}
	if (s->last_pipe) l->SetPipelineState(reinterpret_cast<ID3D12PipelineState *>(s->last_pipe));
	else if (s->last_rt)
	{
		ID3D12GraphicsCommandList4 *l4 = nullptr;
		if (SUCCEEDED(l->QueryInterface(IID_PPV_ARGS(&l4)))) { l4->SetPipelineState1(reinterpret_cast<ID3D12StateObject *>(s->last_rt)); l4->Release(); }
	}
}

// Name the textures a pass reads (t) and writes (u), from its bound descriptor tables.
static void trace_inputs(command_list *cl, taa_cl *s, int k)
{
	device *dev = cl->get_device();
	std::vector<std::vector<layout_range>> params;
	{
		std::shared_lock<std::shared_mutex> lock(g_pipe_mutex);
		auto it = g_layouts.find(s->layout[k]);
		if (it == g_layouts.end()) { trace(s, "    (root signature unknown)"); return; }
		params = it->second.params;
	}
	std::string line;
	for (size_t p = 0; p < params.size() && p < 16; ++p)
	{
		if (params[p].empty() || s->tables[k][p] == 0) continue;
		descriptor_heap heap = { 0 }; uint32_t base = 0;
		dev->get_descriptor_heap_offset(descriptor_table{ s->tables[k][p] }, 0, 0, &heap, &base);
		if (heap.handle == 0) continue;
		auto *h = reinterpret_cast<ID3D12DescriptorHeap *>(heap.handle);
		const D3D12_DESCRIPTOR_HEAP_DESC hd = h->GetDesc();
		if (hd.Type != D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV) continue;
		char hdr[96];
		snprintf(hdr, sizeof(hdr), "    root %zu: heap slot %u\n", p, base);
		line += hdr;
		for (const layout_range &r : params[p])
		{
			if (r.kind == 2) continue;
			const uint32_t n = r.count > 24 ? 24 : r.count;   // unbounded (bindless) ranges: first 24 only
			for (uint32_t i = 0; i < n; ++i)
			{
				const uint32_t slot = base + r.offset + i;
				if (slot >= hd.NumDescriptors) break;
				resource res = { 0 };
				{
					std::lock_guard<std::mutex> lock(g_desc_mutex);
					if (uint64_t *d = desc_slot(heap.handle, slot)) res.handle = *d;
				}
				if (res.handle == 0) continue;
				const resource_desc d = dev->get_resource_desc(res);
				if (d.type == resource_type::buffer) continue;
				char b[160];
				snprintf(b, sizeof(b), "      %c%u%s: %s\n", r.kind ? 'u' : 't', r.reg + i, r.space ? "(s)" : "", res_str(dev, res.handle).c_str());
				line += b;
			}
		}
	}
	if (!line.empty()) { line.pop_back(); trace(s, "%s", line.c_str()); }
}

static void taa_on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv)
{
	taa_cl *s = taa_state(cl);
	if (!s) return;
	device *dev = cl->get_device();
	const uint64_t had = s->rt_count == 1 && s->dsv == 0 && s->full_draw ? s->rt0 : 0; s->full_draw = false;
	s->rt_count = count;
	s->rt0 = count && rtvs[0].handle ? dev->get_resource_from_view(rtvs[0]).handle : 0;
	s->dsv = dsv.handle ? dev->get_resource_from_view(dsv).handle : 0;
	// tone mapping drew this picture, now it's bound with a depth buffer: the HUD comes next
	if (had && s->dsv && count == 1 && s->rt0 == had && fg_running()) fg_before_hud(reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native()), reinterpret_cast<ID3D12Resource *>(had));
	s->epass = 0; s->fxw = s->fxh = 0;
	if (g_fx_hooked)
	{
		for (uint32_t i = 0; i < count && i < 8; ++i) s->rtvh[i] = rtvs[i].handle;
		s->dsvh = dsv.handle; s->dsw = s->dsh = 0;
		if (s->dsv && count <= 3) { const resource_desc d = dev->get_resource_desc(resource{ s->dsv }); s->dsw = d.texture.width; s->dsh = d.texture.height; }
		if (s->dsv && s->rt0 && count <= 2)
		{
			const resource_desc d = dev->get_resource_desc(resource{ s->rt0 });
			if (d.texture.format == format::r16g16b16a16_float || d.texture.format == format::r16g16b16a16_typeless) { s->fxw = d.texture.width; s->fxh = d.texture.height; }
			if (is_full_rgba16f(d)) { s->scene = s->rt0; s->scene_state = D3D12_RESOURCE_STATE_RENDER_TARGET; }
		}
	}
	if (s->dsv && count == 0)
	{
		const resource_desc d = dev->get_resource_desc(resource{ s->dsv });
		if (d.texture.format == format::d16_unorm || d.texture.format == format::r16_typeless) s->epass = std::max(2u, ++g_ent_pass);
	}
	else if (s->dsv && count == 4 && s->rt0)
	{
		const resource_desc d = dev->get_resource_desc(resource{ s->rt0 });
		if (d.texture.width == taa_size_w() && d.texture.height == taa_size_h()) s->epass = 1;
	}
	if (g_trace_on.load(std::memory_order_relaxed))
	{
		std::string t = "RT";
		for (uint32_t i = 0; i < count; ++i)
			t += " [" + res_str(dev, rtvs[i].handle ? dev->get_resource_from_view(rtvs[i]).handle : 0) + "]";
		t += " DS [" + res_str(dev, s->dsv) + "]";
		trace(s, "%s", t.c_str());
	}
}

static void taa_on_barrier(command_list *cl, uint32_t count, const resource *res, const resource_usage *olds, const resource_usage *news)
{
	taa_cl *s = taa_state(cl);
	if (!s) return;
	device *dev = cl->get_device();
	const bool tr = g_trace_on.load(std::memory_order_relaxed);
	uint32_t buffers = 0;
	for (uint32_t i = 0; i < count; ++i)
	{
		if (res[i].handle == 0) { if (tr) trace(s, "  B (UAV/global)"); continue; }
		const resource_desc d = dev->get_resource_desc(res[i]);
		if (d.type == resource_type::buffer) { ++buffers; continue; }
		const D3D12_RESOURCE_STATES o = to_d3d12(olds[i]), n = to_d3d12(news[i]);
		if (s->sun) sun_on_barrier(cl, s, res[i].handle, d, o, n);
		if (res[i].handle == s->scene) s->scene_state = n;
		if (res[i].handle == s->rr_color) s->rr_color_state = n;
		if (res[i].handle == s->last_to_srv)   // moved on: keep the state current, forget it once unreadable
		{
			s->last_to_srv_state = n;
			if (!(n & (D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE))) s->last_to_srv = 0;
		}
		if ((o & D3D12_RESOURCE_STATE_RENDER_TARGET) && (n & (D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE)) && is_full_rgba16f(d))
		{
			s->last_to_srv = res[i].handle;
			s->last_to_srv_state = n;
		}
		if (tr) trace(s, "  B %s  %x -> %x", res_str(dev, res[i].handle).c_str(), static_cast<unsigned>(o), static_cast<unsigned>(n));
	}
	if (tr && buffers) trace(s, "  B (+%u buffers)", buffers);
}

static void taa_on_reset(command_list *cl)
{
	taa_cl *s = taa_state(cl);
	if (!s) return;
	s->gfx = s->cs = s->rt0 = s->dsv = s->last_to_srv = s->last_pipe = s->last_rt = s->rr_color = 0;
	s->rt_count = 0; s->temporal_idx = 0; s->rr_up_pending = false; s->pmask_known = false;
	memset(s->layout, 0, sizeof(s->layout)); memset(s->tables, 0, sizeof(s->tables));
	memset(s->pc_mask, 0, sizeof(s->pc_mask)); memset(s->rd_type, 0, sizeof(s->rd_type));
	s->lines.clear();
	s->epipe = nullptr; s->epass = 0; s->elayout = 0; memset(s->vbs, 0, sizeof(s->vbs)); s->ibr = 0; s->ent.clear(); s->mark = {};
	s->sun = 0; s->sun_mask = 0; s->fx = s->wet = nullptr; s->sref = 0; s->dsw = s->dsh = 0; s->scene = 0; s->n_vp = s->n_sc = 0; s->fxw = s->fxh = 0; s->dsvh = 0;
}

static void taa_on_execute(command_queue *queue, command_list *cl)
{
	taa_cl *s = cl->get_private_data<taa_cl>();
	if (!s || s->lines.empty()) return;
	std::lock_guard<std::mutex> lock(g_taa_mutex);
	if (g_trace_lines < TRACE_MAX_LINES)
	{
		char h[96];
		const bool gfx = (static_cast<uint32_t>(queue->get_type()) & static_cast<uint32_t>(command_queue_type::graphics)) != 0;
		snprintf(h, sizeof(h), "=== list %llx (%s queue)\n", static_cast<unsigned long long>(reinterpret_cast<uint64_t>(cl)), gfx ? "graphics" : "compute");
		g_trace_buf += h;
		for (const auto &l : s->lines) { g_trace_buf += l; g_trace_buf += '\n'; }
		g_trace_lines += static_cast<uint32_t>(s->lines.size()) + 1;
	}
	s->lines.clear();
}

// Bypass one temporal pass: copy its input into its target instead of drawing.
static bool taa_bypass(command_list *cl, taa_cl *s)
{
	const uint64_t src = s->last_to_srv, dst = s->rt0;
	if (src == 0 || src == dst) return false;
	device *dev = cl->get_device();
	const resource_desc a = dev->get_resource_desc(resource{ src }), b = dev->get_resource_desc(resource{ dst });
	if (a.texture.width != b.texture.width || a.texture.height != b.texture.height || a.texture.format != b.texture.format ||
		a.texture.levels != b.texture.levels || a.texture.depth_or_layers != b.texture.depth_or_layers || a.texture.samples != b.texture.samples)
		return false;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	D3D12_RESOURCE_BARRIER br[2] = {};
	for (auto &x : br) { x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; x.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES; }
	br[0].Transition.pResource = reinterpret_cast<ID3D12Resource *>(src);
	br[0].Transition.StateBefore = s->last_to_srv_state; br[0].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
	br[1].Transition.pResource = reinterpret_cast<ID3D12Resource *>(dst);
	br[1].Transition.StateBefore = D3D12_RESOURCE_STATE_RENDER_TARGET; br[1].Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_DEST;
	l->ResourceBarrier(2, br);
	l->CopyResource(br[1].Transition.pResource, br[0].Transition.pResource);
	for (auto &x : br) std::swap(x.Transition.StateBefore, x.Transition.StateAfter);
	l->ResourceBarrier(2, br);
	return true;
}

static bool on_draw(command_list *cl, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi)
{
	taa_cl *s = taa_state(cl);
	if (!s) return false;
	if (s->wet) water_on_draw(cl, s, vc, ic, fv, fi);
	const bool tr = g_trace_on.load(std::memory_order_relaxed);
	const bool candidate = vc == 3 && ic == 1 && s->rt_count == 1 && s->dsv == 0 && s->rt0 != 0 &&
		is_full_rgba16f(cl->get_device()->get_resource_desc(resource{ s->rt0 }));
	s->full_draw |= candidate;
	bool temporal = false;
	int idx = -1;
	pipe_info pi;
	if (candidate || tr) pi = pipe_of(s->gfx);
	if (candidate)
	{
		std::lock_guard<std::mutex> lock(g_taa_mutex);
		temporal_info &t = g_temporal[s->gfx];
		const uint64_t f = g_frame;
		if (t.last_frame == f)
		{
			if (++t.this_frame > 1) { t.multi_until = f + 240; t.alternations = 0; }
		}
		else
		{
			// ping-pong: this frame's target is the one from two frames ago, not last frame's
			if (t.last_rt != 0 && s->rt0 != t.last_rt && s->rt0 == t.prev_rt) ++t.alternations;
			else t.alternations = 0;
			t.prev_rt = t.last_rt; t.last_rt = s->rt0; t.last_frame = f; t.this_frame = 1;
		}
		temporal = t.alternations >= 4 && f >= t.multi_until;
		if (temporal)
		{
			idx = s->temporal_idx++;
			if (!t.logged)
			{
				t.logged = true;
				logf("[taa] Temporal full-screen pass #%d in its list: ps=%016llx pipe=%llx, targets %llx / %llx, input %llx.",
					idx + 1, static_cast<unsigned long long>(pi.hash), static_cast<unsigned long long>(s->gfx),
					static_cast<unsigned long long>(t.last_rt), static_cast<unsigned long long>(t.prev_rt), static_cast<unsigned long long>(s->last_to_srv));
			}
		}
	}
	bool skip = false;
	const int mode = g_taa_mode.load(std::memory_order_relaxed);
	// RR upscaling: the draw right after RR in this list is FC6's render size -> screen upscale
	if (s->rr_up_pending && !temporal)
	{
		if (!candidate && !tr) pi = pipe_of(s->gfx);
		skip = rr_upscale_replace(cl, s, vc, ic, pi.hash);
	}
	if (temporal && (mode == 1 || (mode == 2 && idx == 0) || (mode == 3 && idx == 1)))
	{
		skip = taa_bypass(cl, s);
		++(skip ? g_taa_skipped : g_taa_failed);
	}
	// F3 mode 4: Ray Reconstruction. Pass #1's input is FC6's composite (before SMAA); at pass #2 (the TAA
	// resolve) RR runs on it instead and its result goes into the resolve's target.
	if (temporal && mode == 4 && idx == 0)
	{
		s->rr_color = s->last_to_srv; s->rr_color_state = s->last_to_srv_state;
		// FC6's SMAA blend always runs, even though RR doesn't use its result: menus, the map and the phone camera
		// draw this pass but no TAA resolve after it, and the next pass reads the result (skipping it showed an old
		// picture there). FC6's anti-aliasing must stay on: these passes are where RR hooks in.
	}
	if (temporal && mode == 4 && idx == 1)
	{
		skip = rr_evaluate(cl, s);
		++(skip ? g_taa_skipped : g_taa_failed);
	}
	if (tr)
		trace(s, "DRAW %u x%u (first %u/%u) ps=%016llx pipe=%llx%s%s", vc, ic, fv, fi, static_cast<unsigned long long>(pi.hash),
			static_cast<unsigned long long>(s->gfx), temporal ? "  <TEMPORAL>" : "", skip ? " (skipped: input copied)" : "");
	if (tr && vc <= 6 && ic == 1) trace_inputs(cl, s, 0);
	return skip;
}

// Frame generation: the game's last draw (4 corners, picture with the HUD -> screen). Registered late, so add-ons that swap shaders when a draw
// begins (RenoDX) have done it and the picture without the HUD gets the same shader and constants.
static bool fg_on_draw(command_list *cl, uint32_t vc, uint32_t ic, uint32_t fv, uint32_t fi)
{
	if (vc < 3 || vc > 6 || ic != 1 || !fg_running()) return false;
	taa_cl *s = taa_state(cl);
	if (!s || s->rt_count != 1 || s->dsv || !s->last_to_srv || !fg_is_screen(s->rt0)) return false;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	fg_last_draw(l, reinterpret_cast<uint64_t>(cl), reinterpret_cast<ID3D12Resource *>(s->last_to_srv), s->last_to_srv_state, reinterpret_cast<ID3D12Resource *>(s->rt0), [&] { l->DrawInstanced(vc, ic, fv, fi); });
	return false;
}

// With DumpShaders=1: pipeline -> vertex shader hash, so the trace names every geometry draw (which draws are characters?)
static std::shared_mutex g_vs_mutex;
static std::unordered_map<uint64_t, uint64_t> g_vs_of;
static std::atomic<bool> g_trace_draws{ false };
static bool on_draw_indexed(command_list *cl, uint32_t n, uint32_t ic, uint32_t first, int32_t vo, uint32_t fi)
{
	taa_cl *s = taa_state(cl);
	if (!s) return false;
	if (s->epipe && s->epass && g_entities.load(std::memory_order_relaxed) && g_taa_mode.load(std::memory_order_relaxed) == 4) ent_note(s, n, ic, first, vo);
	if (s->fx || s->wet) fx_on_draw(cl, s, n, ic, first, vo, fi);
	if (!g_trace_on.load(std::memory_order_relaxed)) return false;
	if (g_trace_draws.load(std::memory_order_relaxed))
	{
		uint64_t vs = 0;
		{ std::shared_lock<std::shared_mutex> lock(g_vs_mutex); if (auto it = g_vs_of.find(s->gfx); it != g_vs_of.end()) vs = it->second; }
		trace(s, "DI %u x%u vs=%016llx ps=%016llx", n, ic, static_cast<unsigned long long>(vs), static_cast<unsigned long long>(pipe_of(s->gfx).hash));
		return false;
	}
	// geometry draws: count them instead of listing every one
	if (!s->lines.empty() && s->lines.back().rfind("  ... ", 0) == 0)
	{
		unsigned c = 0;
		sscanf(s->lines.back().c_str(), "  ... %u", &c);
		char b[64]; snprintf(b, sizeof(b), "  ... %u indexed draws", c + 1);
		s->lines.back() = b;
	}
	else trace(s, "  ... 1 indexed draws");
	(void)n; (void)ic;
	return false;
}

static bool on_dispatch(command_list *cl, uint32_t x, uint32_t y, uint32_t z)
{
	lamps_on_dispatch(cl, x, y, z);
	if (!g_trace_on.load(std::memory_order_relaxed)) return false;
	taa_cl *s = taa_state(cl);
	if (!s) return false;
	trace(s, "DISPATCH %ux%ux%u cs=%016llx pipe=%llx", x, y, z, static_cast<unsigned long long>(pipe_of(s->cs).hash), static_cast<unsigned long long>(s->cs));
	trace_inputs(cl, s, 1);
	return false;
}

static void taa_on_rays(command_list *cl, uint32_t w, uint32_t h)
{
	if (!g_trace_on.load(std::memory_order_relaxed)) return;
	if (taa_cl *s = taa_state(cl)) trace(s, "DISPATCH_RAYS %ux%u", w, h);
}

// Called at every Present (frame boundary).
static void taa_on_present(swapchain *sc, uint64_t frame)
{
	const resource_desc d = sc->get_device()->get_resource_desc(sc->get_current_back_buffer());
	g_bb_w = d.texture.width; g_bb_h = d.texture.height;
#ifndef FC6_RELEASE
	if (g_trace_on)
	{
		g_trace_on = false;
		std::lock_guard<std::mutex> lock(g_taa_mutex);
		g_trace_flush_at = frame + 3;   // lists of this frame may still be submitted
	}
	else if (g_trace_armed.exchange(false))
	{
		std::lock_guard<std::mutex> lock(g_taa_mutex);
		g_trace_buf.clear(); g_trace_lines = 0; g_trace_flush_at = 0;
		g_trace_on = true;
	}
	std::string out;
	{
		std::lock_guard<std::mutex> lock(g_taa_mutex);
		if (g_trace_flush_at == 0 || frame < g_trace_flush_at) return;
		g_trace_flush_at = 0;
		out.swap(g_trace_buf);
	}
	CreateDirectoryW((g_dir + L"fc6_rtgi_dump").c_str(), nullptr);
	for (int n = 0; n < 100; ++n)
	{
		wchar_t name[64]; swprintf(name, 64, L"fc6_rtgi_dump\\trace_%02d.txt", n);
		if (GetFileAttributesW((g_dir + name).c_str()) != INVALID_FILE_ATTRIBUTES) continue;
		if (FILE *f = _wfopen((g_dir + name).c_str(), L"wb"))
		{
			fwrite(out.data(), 1, out.size(), f);
			fclose(f);
			logf("[F2] Wrote %ls (%zu KB). Descriptors followed so far: %llu created, %llu copied.", name, out.size() / 1024,
				static_cast<unsigned long long>(g_desc_updates.load()), static_cast<unsigned long long>(g_desc_copies.load()));
		}
		break;
	}
#endif
}
