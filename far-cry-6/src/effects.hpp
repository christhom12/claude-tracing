// FC6 RTGI: where FC6's glowing effects are (fire, explosions, sparks, muzzle flashes), for ReSTIR (p1_fx.hlsl).
// Included by rtgi_p1.cpp after post_taa.hpp (which calls in from its hooks) and before rr.hpp (which uses the result).
//
//   which      pipelines that blend onto FC6's lit picture (RGBA16F, with a depth buffer it doesn't write): its GPU
//              particles (no vertex layout at all, drawn with ExecuteIndirect) and simpler sprites and ribbons. Meshes
//              (16-bit positions: glass, hair) only if they purely add light. Plain draws are full-screen passes: not followed.
//   depth      each such draw is repeated twice into small depth buffers (1/8 of the render size), with FC6's own
//              vertex shader and no pixel shader: the nearest sprite and the farthest. FC6's state goes back right after.
//   picture    before the frame's first such draw, FC6's lit picture is copied: what the effects add is the difference.
//
// ReShade doesn't tell which command signature an ExecuteIndirect uses, so the function itself is intercepted.
#pragma once
#include <condition_variable>
#include <deque>
#include <functional>
#include <thread>

struct fx_pipe   // what it takes to draw a pipeline's shapes as depth only; kept for the process's life
{
	device *dev = nullptr; pipeline_layout layout = {};
	std::vector<uint8_t> vs, hs, ds; std::string entry, hentry, dentry;
	uint64_t hash = 0; bool by_ref = false; char what[112] = {}; std::atomic<uint32_t> told{ 0 };
	bool water = false;                          // draws water (watershape.hpp): only the nearest, at full size
	std::vector<input_element> il; std::deque<std::string> names;
	rasterizer_desc rs = {}; primitive_topology topo = primitive_topology::triangle_list;
	std::atomic<int> state{ 0 };                 // 0 new, 1 being made, 2 ready, 3 failed
	std::atomic<uint64_t> pso[2] = {};           // nearest, farthest
};

struct fx_state
{
	std::shared_mutex m;                         // the targets below: shared by draws, exclusive when they are replaced
	ID3D12DescriptorHeap *dsvs = nullptr; D3D12_CPU_DESCRIPTOR_HANDLE dsv[2] = {};
	ID3D12Resource *before = nullptr; UINT w = 0, h = 0;   // the copy (kept in COPY_DEST), the render size
	std::atomic<uint64_t> clear_frame{ ~0ull }, before_frame{ ~0ull }, done_frame{ ~0ull }, scene{ 0 };
	std::atomic<uint64_t> want[2] = {};          // the pictures the last two frames were upscaled from: only draws onto those count
	std::mutex pm; std::unordered_map<uint64_t, fx_pipe *> pipes;   // by vertex shader and root signature
	std::mutex qm; std::deque<fx_pipe *> queue; bool working = false, stop = false;
	std::atomic<uint32_t> n_pipes{ 0 }, n_ready{ 0 }, n_failed{ 0 }, n_draws{ 0 }, n_indirect{ 0 }, n_wait{ 0 }, n_late{ 0 };
};
static fx_state fx;
static std::atomic<int> g_fx_on{ 0 };            // settings: fire and explosions light the scene
static std::atomic<float> g_fx_strength{ 1.0f };

// FC6's water: the sea, lakes, rivers and falls. It tests depth but writes none, and marks its pixels with stencil bit 0x20. The
// same shapes are drawn once more into a depth buffer of our own, right after FC6 drew them; water_trace reads it.
struct water_shape
{
	std::shared_mutex m; ID3D12DescriptorHeap *dsvs = nullptr; D3D12_CPU_DESCRIPTOR_HANDLE dsv = {}; ID3D12Resource *depth = nullptr; UINT w = 0, h = 0;
	std::atomic<uint64_t> drawn{ ~0ull };        // the frame that has some in it
	std::atomic<uint32_t> n_pipes{ 0 }, n_ready{ 0 }, n_failed{ 0 }, n_draws{ 0 }, n_wait{ 0 }, n_other{ 0 }, n_told{ 0 };
};
static water_shape ws;
static std::atomic<int> *g_water_on = nullptr;   // rr.hpp's g_water_mode

static void fx_worker()
{
	for (;;)
	{
		fx_pipe *p;
		{
			std::lock_guard<std::mutex> lock(fx.qm);
			if (fx.stop || fx.queue.empty()) { fx.working = false; return; }
			p = fx.queue.front(); fx.queue.pop_front();
		}
		bool ok = true;
		for (int i = 0; i < (p->water ? 1 : 2); ++i)
		{
			shader_desc vs = {}; vs.code = p->vs.data(); vs.code_size = p->vs.size(); vs.entry_point = p->entry.empty() ? nullptr : p->entry.c_str();
			depth_stencil_desc ds = {}; ds.depth_enable = true; ds.depth_write_mask = true; ds.depth_func = i ? compare_op::less : compare_op::greater;
			format df = format::d32_float;
			std::vector<pipeline_subobject> so = {
				{ pipeline_subobject_type::vertex_shader, 1, &vs },
				{ pipeline_subobject_type::rasterizer_state, 1, &p->rs },
				{ pipeline_subobject_type::depth_stencil_state, 1, &ds },
				{ pipeline_subobject_type::primitive_topology, 1, &p->topo },
				{ pipeline_subobject_type::depth_stencil_format, 1, &df } };
			if (!p->il.empty()) so.push_back({ pipeline_subobject_type::input_layout, static_cast<uint32_t>(p->il.size()), p->il.data() });
			shader_desc hd = {}, dd = {};
			if (!p->hs.empty() && !p->ds.empty())
			{
				hd.code = p->hs.data(); hd.code_size = p->hs.size(); hd.entry_point = p->hentry.empty() ? nullptr : p->hentry.c_str();
				dd.code = p->ds.data(); dd.code_size = p->ds.size(); dd.entry_point = p->dentry.empty() ? nullptr : p->dentry.c_str();
				so.push_back({ pipeline_subobject_type::hull_shader, 1, &hd }); so.push_back({ pipeline_subobject_type::domain_shader, 1, &dd });
			}
			pipeline out = {};
			if (p->dev->create_pipeline(p->layout, static_cast<uint32_t>(so.size()), so.data(), &out) && out.handle) p->pso[i] = out.handle; else ok = false;
		}
		p->state = ok ? 2 : 3;
		if (!p->water) ++(ok ? fx.n_ready : fx.n_failed);
		else { ++(ok ? ws.n_ready : ws.n_failed); logf("[water] A shape pipeline (vertex shader %016llx) %s.", static_cast<unsigned long long>(shader_hash(p->vs.data(), p->vs.size())), ok ? "is ready" : "could not be made"); }
	}
}
static void fx_want(fx_pipe *p)
{
	int s = 0;
	if (!p->state.compare_exchange_strong(s, 1)) return;
	std::lock_guard<std::mutex> lock(fx.qm);
	if (fx.stop) return;
	fx.queue.push_back(p);
	if (!fx.working) { fx.working = true; std::thread(fx_worker).detach(); }   // ends when the queue is empty
}

static fx_pipe *water_pipe_of(device *dev, pipeline_layout layout, uint32_t count, const pipeline_subobject *subs, uint64_t vs_hash)
{
	const shader_desc *vs = nullptr, *hs = nullptr, *dom = nullptr; const depth_stencil_desc *ds = nullptr; const rasterizer_desc *rs = nullptr;
	const pipeline_subobject *il = nullptr, *rt = nullptr; primitive_topology topo = primitive_topology::triangle_list; bool ps = false, other = false;
	for (uint32_t i = 0; i < count; ++i)
	{
		const pipeline_subobject &s = subs[i];
		if (!s.count || !s.data) continue;
		const auto code = [&]() -> const shader_desc * { const auto *d = static_cast<const shader_desc *>(s.data); return d->code && d->code_size ? d : nullptr; };
		switch (s.type)
		{
		case pipeline_subobject_type::vertex_shader: vs = code(); break;
		case pipeline_subobject_type::hull_shader: hs = code(); break;
		case pipeline_subobject_type::domain_shader: dom = code(); break;
		case pipeline_subobject_type::geometry_shader: other |= code() != nullptr; break;
		case pipeline_subobject_type::pixel_shader: ps = code() != nullptr; break;
		case pipeline_subobject_type::depth_stencil_state: ds = static_cast<const depth_stencil_desc *>(s.data); break;
		case pipeline_subobject_type::rasterizer_state: rs = static_cast<const rasterizer_desc *>(s.data); break;
		case pipeline_subobject_type::input_layout: il = &s; break;
		case pipeline_subobject_type::render_target_formats: rt = &s; break;
		case pipeline_subobject_type::primitive_topology: topo = *static_cast<const primitive_topology *>(s.data); break;
		default: break;
		}
	}
	// the mark can come with the colour or from a pass of its own before it (no pixel shader, no target)
	if (!vs || other || !ds || !ds->depth_enable || !hs != !dom || (rt && rt->count > 3)) return nullptr;
	const format f0 = rt ? *static_cast<const format *>(rt->data) : format::unknown;
	// FC6 draws its waves right after the G-buffer, as patches into normals (RG16), motion (RG16F) and a mask (R8)
	const bool waves = rt && rt->count == 3;
	if (waves && f0 != format::r16g16_unorm && f0 != format::r16g16_snorm && f0 != format::r16g16_typeless) return nullptr;
	const bool patches = waves && hs;   // nothing else is tessellated there, whatever its mark
	if (!ds->stencil_enable && !patches) return nullptr;
	if (f0 == format::r8g8b8a8_unorm || f0 == format::r8g8b8a8_unorm_srgb || f0 == format::r8g8b8a8_typeless || f0 == format::b8g8r8a8_unorm) return nullptr;   // the G-buffer
	if (ds->depth_write_mask && f0 == format::unknown) return nullptr;   // shadow maps, depth
	const auto marks = [](stencil_op o, uint8_t m) { return (m & 0x20) && o != stencil_op::keep && o != stencil_op::zero; };
	if (!marks(ds->front_stencil_pass_op, ds->front_stencil_write_mask) && !marks(ds->back_stencil_pass_op, ds->back_stencil_write_mask) && !patches) return nullptr;
	const uint32_t n = il ? il->count : 0; const auto *el = il ? static_cast<const input_element *>(il->data) : nullptr;
	for (uint32_t i = 0; i < n; ++i) if (!el[i].semantic) return nullptr;
	const uint64_t key = ~(vs_hash ^ (layout.handle * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(topo) << 56) ^ n ^ (dom ? shader_hash(dom->code, dom->code_size) * 3 : 0));
	std::lock_guard<std::mutex> lock(fx.pm);
	auto &e = fx.pipes[key];
	if (e) return e;
	e = new fx_pipe; e->water = true; e->hash = vs_hash; e->by_ref = !patches && (marks(ds->front_stencil_pass_op, ds->front_stencil_write_mask) ? ds->front_stencil_pass_op : ds->back_stencil_pass_op) == stencil_op::replace;
	snprintf(e->what, sizeof(e->what), "%s, target format %u, depth %s, stencil op %u mask %02x", ps ? "pixel shader" : "no pixel shader", static_cast<uint32_t>(f0), ds->depth_write_mask ? "written" : "tested", static_cast<uint32_t>(ds->front_stencil_pass_op), ds->front_stencil_write_mask); e->dev = dev; e->layout = layout; e->topo = topo;
	const auto keep = [](const shader_desc *d, std::vector<uint8_t> &to, std::string &entry) { if (!d) return; to.assign(static_cast<const uint8_t *>(d->code), static_cast<const uint8_t *>(d->code) + d->code_size); if (d->entry_point) entry = d->entry_point; };
	keep(vs, e->vs, e->entry); keep(hs, e->hs, e->hentry); keep(dom, e->ds, e->dentry);
	for (uint32_t i = 0; i < n; ++i) { e->il.push_back(el[i]); e->names.push_back(el[i].semantic); e->il.back().semantic = e->names.back().c_str(); }
	if (rs) e->rs = *rs;
	e->rs.cull_mode = cull_mode::none; e->rs.depth_bias = 0; e->rs.slope_scaled_depth_bias = 0; e->rs.multisample_enable = false; e->rs.conservative_rasterization = false;
	++ws.n_pipes;
	return e;
}

// From on_init_pipeline: one of FC6's effect pipelines?
static fx_pipe *fx_pipe_of(device *dev, pipeline_layout layout, uint32_t count, const pipeline_subobject *subs, uint64_t vs_hash)
{
	const shader_desc *vs = nullptr; const blend_desc *bl = nullptr; const depth_stencil_desc *ds = nullptr; const rasterizer_desc *rs = nullptr;
	const pipeline_subobject *il = nullptr, *rt = nullptr; format df = format::unknown; primitive_topology topo = primitive_topology::triangle_list;
	bool other = false, ps = false;
	for (uint32_t i = 0; i < count; ++i)
	{
		const pipeline_subobject &s = subs[i];
		if (!s.count || !s.data) continue;
		const auto code = [&] { const auto *d = static_cast<const shader_desc *>(s.data); return d->code && d->code_size; };
		switch (s.type)
		{
		case pipeline_subobject_type::vertex_shader: if (code()) vs = static_cast<const shader_desc *>(s.data); break;
		case pipeline_subobject_type::pixel_shader: ps = code(); break;
		case pipeline_subobject_type::hull_shader: case pipeline_subobject_type::domain_shader: case pipeline_subobject_type::geometry_shader: other |= code(); break;
		case pipeline_subobject_type::blend_state: bl = static_cast<const blend_desc *>(s.data); break;
		case pipeline_subobject_type::depth_stencil_state: ds = static_cast<const depth_stencil_desc *>(s.data); break;
		case pipeline_subobject_type::rasterizer_state: rs = static_cast<const rasterizer_desc *>(s.data); break;
		case pipeline_subobject_type::input_layout: il = &s; break;
		case pipeline_subobject_type::render_target_formats: rt = &s; break;
		case pipeline_subobject_type::depth_stencil_format: df = *static_cast<const format *>(s.data); break;
		case pipeline_subobject_type::primitive_topology: topo = *static_cast<const primitive_topology *>(s.data); break;
		default: break;
		}
	}
	if (!vs || !ps || other || !bl || !ds || !rt || df == format::unknown || rt->count > 2 || ds->depth_write_mask || !bl->blend_enable[0]) return nullptr;
	if (*static_cast<const format *>(rt->data) != format::r16g16b16a16_float) return nullptr;
	const blend_factor src = bl->source_color_blend_factor[0], dst = bl->dest_color_blend_factor[0];
	const bool adds = dst == blend_factor::one;
	if (!(adds || dst == blend_factor::one_minus_source_alpha) || !(src == blend_factor::one || src == blend_factor::source_alpha)) return nullptr;
	const auto *el = il ? static_cast<const input_element *>(il->data) : nullptr;
	const uint32_t n = il ? il->count : 0;
	for (uint32_t i = 0; i < n; ++i)
		if (!el[i].semantic) return nullptr;
		else if (_stricmp(el[i].semantic, "CS_Position") == 0 && el[i].format == format::r16g16b16a16_sint && !adds) return nullptr;
	const uint64_t key = vs_hash ^ (layout.handle * 0x9E3779B97F4A7C15ull) ^ (static_cast<uint64_t>(topo) << 56) ^ n;
	std::lock_guard<std::mutex> lock(fx.pm);
	auto &e = fx.pipes[key];
	if (e) return e;
	e = new fx_pipe; e->dev = dev; e->layout = layout; e->topo = topo;
	e->vs.assign(static_cast<const uint8_t *>(vs->code), static_cast<const uint8_t *>(vs->code) + vs->code_size);
	if (vs->entry_point) e->entry = vs->entry_point;
	for (uint32_t i = 0; i < n; ++i) { e->il.push_back(el[i]); e->names.push_back(el[i].semantic); e->il.back().semantic = e->names.back().c_str(); }
	if (rs) e->rs = *rs;
	e->rs.cull_mode = cull_mode::none; e->rs.depth_bias = 0; e->rs.slope_scaled_depth_bias = 0; e->rs.multisample_enable = false; e->rs.conservative_rasterization = false;
	++fx.n_pipes;
	return e;
}

// Is this draw the water of the frame's picture? Why not is told once per pipeline and reason, for the log.
static bool water_usable(command_list *cl, taa_cl *s)
{
	fx_pipe *w = s->wet;
	if (!w || !g_water_on || !g_water_on->load(std::memory_order_relaxed) || g_taa_mode.load(std::memory_order_relaxed) != 4) return false;
	if (!s->dsv || !s->last_pipe || s->last_pipe != s->gfx || fx.done_frame.load() == g_present_count.load(std::memory_order_relaxed)) return false;
	const uint32_t ref = s->sref;
	const bool mark = !w->by_ref || (ref & 0x20), size = s->dsw == taa_size_w() && s->dsh == taa_size_h(),
		view = s->n_vp >= 1 && s->vp.TopLeftX == 0 && s->vp.TopLeftY == 0 && std::fabs(s->vp.Width - s->dsw) <= 1 && std::fabs(s->vp.Height - s->dsh) <= 1;
	const uint32_t why = mark && size && view ? 1 : !mark ? 2 : !size ? 4 : 8;
	if (!(w->told.fetch_or(why) & why) && ws.n_told.fetch_add(1) < 60)
		logf("[water] Vertex shader %016llx (%s): %s; stencil reference %02x, depth %ux%u, view %.0fx%.0f.", static_cast<unsigned long long>(w->hash), w->what,
			why == 1 ? "water" : why == 2 ? "another mark" : why == 4 ? "another size" : "another view", ref, s->dsw, s->dsh, s->vp.Width, s->vp.Height);
	if (why != 1) { ++ws.n_other; return false; }
	device *dev = cl->get_device();
	if ((s->rt_count && dev->get_resource_from_view(resource_view{ s->rtvh[0] }).handle != s->rt0) || dev->get_resource_from_view(resource_view{ s->dsvh }).handle != s->dsv) return false;
	const int st = w->state.load();
	if (st == 0) fx_want(w);
	if (st < 2) ++ws.n_wait;
	return st == 2;
}
// Is this draw part of the frame's lit picture, with everything in place to follow it?
static bool fx_usable(command_list *cl, taa_cl *s)
{
	if (!s->fx || !s->fxw || !s->dsv || s->n_vp != 1 || !s->last_pipe || s->last_pipe != s->gfx ||   // (a compute pipeline came after it: an indirect dispatch)
		 !g_fx_on.load(std::memory_order_relaxed)) return false;
	const uint64_t now = g_present_count.load(std::memory_order_relaxed);
	if (fx.clear_frame.load() != now || fx.done_frame.load() == now) return false;   // no GI this frame, or the picture is already being upscaled (menus)
	if (!s->scene || (s->scene != fx.want[0].load(std::memory_order_relaxed) && s->scene != fx.want[1].load(std::memory_order_relaxed))) return false;   // an earlier picture (lighting)
	if (s->vp.TopLeftX != 0 || s->vp.TopLeftY != 0 || std::fabs(s->vp.Width - s->fxw) > 1 || std::fabs(s->vp.Height - s->fxh) > 1) return false;
	// the views get bound again afterwards: they must still be what FC6 bound
	device *dev = cl->get_device();
	if (!s->rt_count || dev->get_resource_from_view(resource_view{ s->rtvh[0] }).handle != s->rt0 || dev->get_resource_from_view(resource_view{ s->dsvh }).handle != s->dsv) return false;
	const int st = s->fx->state.load();
	if (st == 0) fx_want(s->fx);
	if (st < 2) ++fx.n_wait;
	return st == 2;
}
// Before the first one: FC6's picture without them
static void fx_before(taa_cl *s, ID3D12GraphicsCommandList *l)
{
	const uint64_t now = g_present_count.load(std::memory_order_relaxed);
	uint64_t seen = fx.before_frame.load();
	if (seen == now) return;
	if (!s->scene) { ++fx.n_late; return; }
	std::shared_lock<std::shared_mutex> lock(fx.m);
	if (!fx.before || fx.w != taa_size_w() || fx.h != taa_size_h() || !fx.before_frame.compare_exchange_strong(seen, now)) return;
	auto *src = reinterpret_cast<ID3D12Resource *>(s->scene);
	fx.scene = s->scene;
	D3D12_RESOURCE_BARRIER b = {}; b.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
	b.Transition.pResource = src; b.Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
	b.Transition.StateBefore = s->scene_state; b.Transition.StateAfter = D3D12_RESOURCE_STATE_COPY_SOURCE;
	const bool move = !(s->scene_state & D3D12_RESOURCE_STATE_COPY_SOURCE);
	if (move) l->ResourceBarrier(1, &b);
	l->CopyResource(fx.before, src);
	std::swap(b.Transition.StateBefore, b.Transition.StateAfter);
	if (move) l->ResourceBarrier(1, &b);
}
static void fx_back(taa_cl *s, ID3D12GraphicsCommandList *l)
{
	D3D12_CPU_DESCRIPTOR_HANDLE rt[8], ds = { static_cast<SIZE_T>(s->dsvh) };
	for (uint32_t i = 0; i < s->rt_count && i < 8; ++i) rt[i].ptr = static_cast<SIZE_T>(s->rtvh[i]);
	l->OMSetRenderTargets(std::min(s->rt_count, 8u), rt, FALSE, s->dsvh ? &ds : nullptr);
	l->SetPipelineState(reinterpret_cast<ID3D12PipelineState *>(s->last_pipe));
}
template<class D> static void water_replay(taa_cl *s, ID3D12GraphicsCommandList *l, D draw)
{
	std::shared_lock<std::shared_mutex> lock(ws.m);
	if (!ws.depth || ws.w != s->dsw || ws.h != s->dsh) return;
	const uint64_t now = g_present_count.load();
	if (ws.drawn.exchange(now) != now) l->ClearDepthStencilView(ws.dsv, D3D12_CLEAR_FLAG_DEPTH, 0, 0, 0, nullptr);   // the frame's first water
	l->OMSetRenderTargets(0, nullptr, FALSE, &ws.dsv);
	l->SetPipelineState(reinterpret_cast<ID3D12PipelineState *>(s->wet->pso[0].load()));
	draw();
	fx_back(s, l);
	++ws.n_draws;
}
template<class D> static void fx_replay(taa_cl *s, ID3D12GraphicsCommandList *l, D draw)
{
	std::shared_lock<std::shared_mutex> lock(fx.m);
	if (!fx.before || fx.w != taa_size_w() || fx.h != taa_size_h() || fx.before_frame.load() != g_present_count.load()) return;
	D3D12_VIEWPORT v = s->vp; v.Width = fx.w / 8.0f; v.Height = fx.h / 8.0f;
	const D3D12_RECT r = { 0, 0, static_cast<LONG>((fx.w + 7) / 8), static_cast<LONG>((fx.h + 7) / 8) };
	l->RSSetViewports(1, &v); l->RSSetScissorRects(1, &r);
	for (int i = 0; i < 2; ++i)
	{
		l->OMSetRenderTargets(0, nullptr, FALSE, &fx.dsv[i]);
		l->SetPipelineState(reinterpret_cast<ID3D12PipelineState *>(s->fx->pso[i].load()));
		draw();
	}
	// FC6's state again
	fx_back(s, l);
	l->RSSetViewports(1, &s->vp);
	if (s->n_sc) l->RSSetScissorRects(1, &s->sc);
	++fx.n_draws;
}

// ---- ExecuteIndirect --------------------------------------------------------------------------------------
using exec_indirect_fn = void (STDMETHODCALLTYPE *)(ID3D12GraphicsCommandList *, ID3D12CommandSignature *, UINT, ID3D12Resource *, UINT64, ID3D12Resource *, UINT64);
static constexpr int VT_EXECUTE_INDIRECT = 59;   // place in ID3D12GraphicsCommandList's function table (tests/test_effects.cpp checks it)
struct fx_vt { std::atomic<void **> vt{ nullptr }; exec_indirect_fn orig = nullptr; };
static fx_vt g_fx_vt[4]; static std::mutex g_fx_vt_m;
static thread_local struct { ID3D12GraphicsCommandList *l; taa_cl *s; bool wet, glow; } t_fx = {};

static exec_indirect_fn fx_orig(void **vt) { for (auto &e : g_fx_vt) if (e.vt.load() == vt) return e.orig; return nullptr; }
static void STDMETHODCALLTYPE fx_execute_indirect(ID3D12GraphicsCommandList *l, ID3D12CommandSignature *sig, UINT n, ID3D12Resource *args, UINT64 off, ID3D12Resource *cnt, UINT64 coff)
{
	const exec_indirect_fn orig = fx_orig(*reinterpret_cast<void ***>(l));
	if (!orig) return;   // can't be: only patched tables lead here
	orig(l, sig, n, args, off, cnt, coff);
	if (t_fx.l != l) return;
	taa_cl *s = t_fx.s; const bool wet = t_fx.wet, glow = t_fx.glow; t_fx = {};
	if (wet) water_replay(s, l, [&] { orig(l, sig, n, args, off, cnt, coff); });
	if (glow) { fx_replay(s, l, [&] { orig(l, sig, n, args, off, cnt, coff); }); ++fx.n_indirect; }
}
static bool fx_patch(void **vt, void *f)
{
	DWORD old;
	if (!VirtualProtect(&vt[VT_EXECUTE_INDIRECT], sizeof(void *), PAGE_READWRITE, &old)) return false;
	InterlockedExchangePointer(&vt[VT_EXECUTE_INDIRECT], f);
	VirtualProtect(&vt[VT_EXECUTE_INDIRECT], sizeof(void *), old, &old);
	return true;
}
static bool fx_hook(ID3D12GraphicsCommandList *l)
{
	void **vt = *reinterpret_cast<void ***>(l);
	if (fx_orig(vt)) return true;
	std::lock_guard<std::mutex> lock(g_fx_vt_m);
	if (fx_orig(vt)) return true;
	for (auto &e : g_fx_vt)
	{
		if (e.vt.load()) continue;
		e.orig = reinterpret_cast<exec_indirect_fn>(vt[VT_EXECUTE_INDIRECT]); e.vt = vt;
		if (fx_patch(vt, reinterpret_cast<void *>(&fx_execute_indirect))) { logf("[fx] Following FC6's GPU particles."); return true; }
		e.vt = nullptr; return false;
	}
	return false;
}
static void fx_unhook()
{
	std::lock_guard<std::mutex> lock(g_fx_vt_m);
	for (auto &e : g_fx_vt)
		if (void **vt = e.vt.load()) { if (vt[VT_EXECUTE_INDIRECT] == reinterpret_cast<void *>(&fx_execute_indirect)) fx_patch(vt, reinterpret_cast<void *>(e.orig)); }
}

// ---- from FC6's draws -------------------------------------------------------------------------------------
static void fx_on_draw(command_list *cl, taa_cl *s, uint32_t n, uint32_t ic, uint32_t first, int32_t vo, uint32_t fi)
{
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	if (water_usable(cl, s)) water_replay(s, l, [&] { l->DrawIndexedInstanced(n, ic, first, vo, fi); });
	if (!fx_usable(cl, s)) return;
	fx_before(s, l);
	fx_replay(s, l, [&] { l->DrawIndexedInstanced(n, ic, first, vo, fi); });
}
// The same without an index buffer: FC6's water patches
static void water_on_draw(command_list *cl, taa_cl *s, uint32_t n, uint32_t ic, uint32_t first, uint32_t fi)
{
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	if (water_usable(cl, s)) water_replay(s, l, [&] { l->DrawInstanced(n, ic, first, fi); });
}
static bool on_draw_indirect(command_list *cl, indirect_command, resource, uint64_t, uint32_t, uint32_t)
{
	t_fx = {};
	taa_cl *s = taa_state(cl);
	if (!s || (!s->fx && !s->wet)) return false;
	const bool wet = water_usable(cl, s), glow = fx_usable(cl, s);
	if (!wet && !glow) return false;
	auto *l = reinterpret_cast<ID3D12GraphicsCommandList *>(cl->get_native());
	if (!fx_hook(l)) return false;
	if (glow) fx_before(s, l);
	t_fx = { l, s, wet, glow };   // the call itself follows on this thread (fx_execute_indirect)
	return false;
}
static void on_bind_states(command_list *cl, uint32_t count, const dynamic_state *st, const uint32_t *v)
{
	taa_cl *s = taa_state(cl);
	for (uint32_t i = 0; s && i < count; ++i) if (st[i] == dynamic_state::front_stencil_reference_value) s->sref = v[i];
}
static void on_bind_scissors(command_list *cl, uint32_t first, uint32_t count, const rect *r)
{
	taa_cl *s = taa_state(cl);
	if (s && first == 0 && count) { s->sc = { r->left, r->top, r->right, r->bottom }; s->n_sc = count; }
}

// ---- from rr.hpp ------------------------------------------------------------------------------------------
// The two depth targets and the copy belong to rr's textures; here are their views. Called with them replaced (null = gone).
static void fx_targets(ID3D12Device *dev, ID3D12Resource *d0, ID3D12Resource *d1, ID3D12Resource *before, UINT w, UINT h)
{
	std::unique_lock<std::shared_mutex> lock(fx.m);
	fx.before = nullptr; fx.clear_frame = fx.before_frame = ~0ull;
	if (!dev || !d0 || !d1 || !before) return;
	if (!fx.dsvs)
	{
		D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV; hd.NumDescriptors = 2;
		if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&fx.dsvs)))) return;
	}
	const UINT inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_DSV);
	D3D12_DEPTH_STENCIL_VIEW_DESC vd = {}; vd.Format = DXGI_FORMAT_D32_FLOAT; vd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
	for (int i = 0; i < 2; ++i)
	{
		fx.dsv[i] = fx.dsvs->GetCPUDescriptorHandleForHeapStart(); fx.dsv[i].ptr += static_cast<SIZE_T>(i) * inc;
		dev->CreateDepthStencilView(i ? d1 : d0, &vd, fx.dsv[i]);
	}
	fx.before = before; fx.w = w; fx.h = h;
}
static void ws_target(ID3D12Device *dev, ID3D12Resource *depth, UINT w, UINT h)
{
	std::unique_lock<std::shared_mutex> lock(ws.m);
	ws.depth = nullptr; ws.drawn = ~0ull;
	if (!dev || !depth) return;
	if (!ws.dsvs)
	{
		D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_DSV; hd.NumDescriptors = 1;
		if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&ws.dsvs)))) return;
	}
	ws.dsv = ws.dsvs->GetCPUDescriptorHandleForHeapStart();
	D3D12_DEPTH_STENCIL_VIEW_DESC vd = {}; vd.Format = DXGI_FORMAT_D32_FLOAT; vd.ViewDimension = D3D12_DSV_DIMENSION_TEXTURE2D;
	dev->CreateDepthStencilView(depth, &vd, ws.dsv);
	ws.depth = depth; ws.w = w; ws.h = h;
}
// A frame's GI is being recorded (before any effect is drawn): empty targets
static void fx_begin(ID3D12GraphicsCommandList *l)
{
	std::shared_lock<std::shared_mutex> lock(fx.m);
	if (!fx.before) return;
	l->ClearDepthStencilView(fx.dsv[0], D3D12_CLEAR_FLAG_DEPTH, 0, 0, 0, nullptr);
	l->ClearDepthStencilView(fx.dsv[1], D3D12_CLEAR_FLAG_DEPTH, 1, 0, 0, nullptr);
	fx.clear_frame = g_present_count.load();
}
static void fx_shutdown()
{
	{ std::lock_guard<std::mutex> lock(fx.qm); fx.stop = true; fx.queue.clear(); }
	for (int i = 0; i < 400; ++i) { { std::lock_guard<std::mutex> lock(fx.qm); if (!fx.working) break; } Sleep(5); }
	fx_targets(nullptr, nullptr, nullptr, nullptr, 0, 0);
	if (fx.dsvs) { fx.dsvs->Release(); fx.dsvs = nullptr; }
	ws_target(nullptr, nullptr, 0, 0); if (ws.dsvs) { ws.dsvs->Release(); ws.dsvs = nullptr; }
	{
		std::lock_guard<std::mutex> lock(fx.pm);   // the device goes away: start over with its pipelines
		for (auto &e : fx.pipes)
		{
			for (auto &p : e.second->pso) if (const uint64_t h = p.exchange(0)) reinterpret_cast<ID3D12PipelineState *>(h)->Release();
			e.second->state = 3;
		}
		fx.pipes.clear();
	}
	std::lock_guard<std::mutex> lock(fx.qm); fx.stop = false;
}
