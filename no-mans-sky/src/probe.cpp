// Claude Tracing (claudetracingnms0.8): world-space path tracing for No Man's Sky (Vulkan), a ReShade add-on.
//
// rt_device.hpp switches ray tracing on, scene.hpp builds the world for rays, effects.hpp traces and puts the results into the game's lighting.
// This file: the hooks, and the frame probe. The probe answers what the rest needs to know about the game:
//   * which pass is the G-buffer, and can its meshes be read from the draws (or does the GPU decide what is drawn)?
//   * where does each draw's transform come from, and what do the vertices look like?
//   * where is the camera: projection, jitter, view, previous frame?
//   * which passes and textures come between the G-buffer and the final picture?
//
// Rules taken over from the Far Cry 6 add-on:
//   * passes are named by a hash of their shader code: handles change every start;
//   * the frame is written in the order of submission, not of recording;
//   * per-draw work only while a trace runs;
//   * nothing the game may free is still being read when it can free it (FC6 crashed on that after its menu).
// New for Vulkan:
//   * ReShade reports no memory mapping here, so constants are copied on the GPU and searched in the copy;
//   * command lists may be recorded long before they run, so a trace has warm-up frames.
// Next to RenoDX and other add-ons:
//   * devices that aren't Vulkan are ignored (RenoDX can make a D3D one of its own to present with);
//   * nothing is recognized by its format: RenoDX upgrades formats;
//   * shaders are named by CRC32, as RenoDX does. If it replaces a shader, the name may be the replacement's.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include "settings.hpp"
#include "matrix_scan.hpp"
#include "camera_dump.hpp"

#include <windows.h>
#include <share.h>
#include <array>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <mutex>
#include <set>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace reshade::api;
typedef unsigned long long ull;

extern "C" __declspec(dllexport) const char *NAME = "Claude Tracing";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
	"Frame probe for world-space ray tracing in No Man's Sky. Changes nothing in the picture; writes claudetracingnms.log.";

// ---- log --------------------------------------------------------------------------------------------------
static std::mutex g_log_m;
static FILE *g_log;
static std::wstring g_dir;

static void logs(const std::string &s)
{
	std::lock_guard<std::mutex> lock(g_log_m);
	if (!g_log) return;
	fwrite(s.data(), 1, s.size(), g_log);
	fputc('\n', g_log);
	fflush(g_log);
}
static std::string strf(const char *fmt, ...)
{
	char b[1024];
	va_list a; va_start(a, fmt); vsnprintf(b, sizeof(b), fmt, a); va_end(a);
	return b;
}
#define logf(...) logs(strf(__VA_ARGS__))
// Set while we call Vulkan ourselves: the events of these calls aren't the game's.
static thread_local bool g_own = false;
struct own_scope { bool was = g_own; own_scope() { g_own = true; } ~own_scope() { g_own = was; } };

#include "rt_device.hpp"
#include "rt_selftest.hpp"

static std::wstring dump_dir()
{
	const std::wstring d = g_dir + L"claudetracingnms_dump";
	CreateDirectoryW(d.c_str(), nullptr);
	return d + L"\\";
}

// ---- names ------------------------------------------------------------------------------------------------
static std::string fmt_str(format f)
{
	switch (f)
	{
	case format::unknown: return "unknown";
	case format::r32g32b32a32_float: return "RGBA32F";
	case format::r32g32b32_float: return "RGB32F";
	case format::r32g32_float: return "RG32F";
	case format::r32_float: return "R32F";
	case format::r32_uint: return "R32UI";
	case format::r16g16b16a16_float: return "RGBA16F";
	case format::r16g16b16a16_unorm: return "RGBA16";
	case format::r16g16b16a16_snorm: return "RGBA16S";
	case format::r16g16b16a16_sint: return "RGBA16I";
	case format::r16g16b16a16_uint: return "RGBA16UI";
	case format::r16g16_float: return "RG16F";
	case format::r16g16_unorm: return "RG16";
	case format::r16g16_snorm: return "RG16S";
	case format::r16_float: return "R16F";
	case format::r16_unorm: return "R16";
	case format::r10g10b10a2_unorm: return "RGB10A2";
	case format::b10g10r10a2_unorm: return "BGR10A2";
	case format::r11g11b10_float: return "R11G11B10F";
	case format::r8g8b8a8_unorm: return "RGBA8";
	case format::r8g8b8a8_unorm_srgb: return "RGBA8_SRGB";
	case format::r8g8b8a8_snorm: return "RGBA8S";
	case format::r8g8b8a8_uint: return "RGBA8UI";
	case format::b8g8r8a8_unorm: return "BGRA8";
	case format::b8g8r8a8_unorm_srgb: return "BGRA8_SRGB";
	case format::b8g8r8a8_typeless: return "BGRA8 (typeless)";
	case format::r8g8b8a8_typeless: return "RGBA8 (typeless)";
	case format::r10g10b10a2_typeless: return "RGB10A2 (typeless)";
	case format::r16g16b16a16_typeless: return "RGBA16 (typeless)";
	case format::r8g8_unorm: return "RG8";
	case format::r8_unorm: return "R8";
	case format::r8_uint: return "R8UI";
	case format::d32_float: return "D32F";
	case format::d32_float_s8_uint: return "D32F_S8";
	case format::d24_unorm_s8_uint: return "D24S8";
	case format::d16_unorm: return "D16";
	default: return "fmt#" + std::to_string(static_cast<uint32_t>(f));
	}
}
static std::string usage_str(resource_usage u)
{
	const uint32_t v = static_cast<uint32_t>(u);
	if (v == 0) return "undefined";
	if (v == 0x80000000u) return "general";
	if (u == resource_usage::present) return "present";
	std::string s;
	static const struct { uint32_t bit; const char *name; } bits[] = {
		{ 0x4, "RT" }, { 0x8, "UAV" }, { 0x10, "DEPTH_W" }, { 0x20, "DEPTH_R" }, { 0x40, "SRV_cs" }, { 0x80, "SRV_ps" },
		{ 0x400, "COPY_DST" }, { 0x800, "COPY_SRC" }, { 0x1000, "RESOLVE_DST" }, { 0x2000, "RESOLVE_SRC" },
		{ 0x8000, "CB" }, { 0x1, "VB" }, { 0x2, "IB" }, { 0x200, "INDIRECT" }, { 0x400000, "ACCEL" } };
	for (const auto &b : bits) if (v & b.bit) { if (!s.empty()) s += '|'; s += b.name; }
	return s;
}
static const char *heap_str(memory_heap h)
{
	switch (h)
	{
	case memory_heap::default_: return "GPU";
	case memory_heap::upload: return "CPU->GPU";
	case memory_heap::readback: return "GPU->CPU";
	default: return "unknown memory";
	}
}
static bool ours(device *dev) { return !g_own && dev->get_api() == device_api::vulkan; }

// ---- what the game has made --------------------------------------------------------------------------------
struct buf_info { uint64_t size; resource_usage usage; memory_heap heap; uint64_t id; };   // id: handles are used again, this isn't
struct tex_info { uint32_t w, h, layers; format fmt; resource_usage usage; uint16_t samples; };
struct elem { uint32_t location, binding, offset, stride, rate; format fmt; };
struct pipe_info { uint32_t vs = 0, ps = 0, cs = 0; bool mesh = false; std::vector<elem> in; };

static std::shared_mutex g_res_m;
static std::unordered_map<uint64_t, buf_info> g_bufs;
static std::unordered_map<uint64_t, tex_info> g_texs;
static std::unordered_map<uint64_t, uint64_t> g_views;   // view -> texture
static std::unordered_set<uint64_t> g_flat_views;        // those that are plain 2D pictures
static uint64_t g_buf_ids = 0;                           // under g_res_m
static std::shared_mutex g_pipe_m;
static std::unordered_map<uint64_t, pipe_info> g_pipes;

static uint32_t crc32_of(const void *p, size_t n)
{
	static const auto table = []
	{
		std::array<uint32_t, 256> t{};
		for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; t[i] = c; }
		return t;
	}();
	uint32_t c = ~0u;
	for (const uint8_t *b = static_cast<const uint8_t *>(p); n; --n, ++b) c = table[(c ^ *b) & 255] ^ (c >> 8);
	return ~c;
}
static pipe_info pipe_get(uint64_t p)
{
	std::shared_lock<std::shared_mutex> lock(g_pipe_m);
	const auto it = g_pipes.find(p);
	return it == g_pipes.end() ? pipe_info{} : it->second;
}
// Textures and views by our own notes, never by asking ReShade or the driver: descriptor sets still hold views the game has deleted, and
// a question about one of those reads, and can write, freed memory in the driver (likely the crash of the first trace in the game).
static bool tex_get(uint64_t r, tex_info &t)
{
	std::shared_lock<std::shared_mutex> lock(g_res_m);
	const auto it = g_texs.find(r);
	if (it == g_texs.end()) return false;
	t = it->second;
	return true;
}
static uint64_t view_tex(resource_view v)
{
	std::shared_lock<std::shared_mutex> lock(g_res_m);
	const auto it = g_views.find(v.handle);
	return it == g_views.end() ? 0 : it->second;
}
static std::string tex_str(resource r)
{
	if (r.handle == 0) return "-";
	tex_info t;
	if (!tex_get(r.handle, t)) return strf("%llx (buffer or deleted)", static_cast<ull>(r.handle));
	std::string s = strf("%llx %ux%u %s", static_cast<ull>(r.handle), t.w, t.h, fmt_str(t.fmt).c_str());
	if (t.layers > 1) s += strf(" x%u", t.layers);
	if (t.samples > 1) s += strf(" %ux MSAA", t.samples);
	return s;
}
static std::string view_str(resource_view v)
{
	if (!v.handle) return "-";
	const uint64_t t = view_tex(v);
	return t ? tex_str(resource{ t }) : "(deleted)";
}

// ---- descriptor sets ---------------------------------------------------------------------------------------
struct desc_entry { uint32_t binding; descriptor_type type; uint64_t handle, offset, size; };
struct desc_shard { std::mutex m; std::unordered_map<uint64_t, std::vector<desc_entry>> t; };
static desc_shard g_desc[64];
static desc_shard &shard_of(uint64_t table) { return g_desc[(table * 0x9E3779B97F4A7C15ull) >> 58]; }
static constexpr uint32_t DESC_MAX_ARRAY = 32;   // elements kept of one array (bindless arrays have thousands)

static bool desc_read(const descriptor_table_update &u, uint32_t i, desc_entry &e)
{
	e = { u.binding, u.type, 0, 0, 0 };
	switch (u.type)
	{
	case descriptor_type::sampler_with_resource_view: e.handle = static_cast<const sampler_with_resource_view *>(u.descriptors)[i].view.handle; return true;
	case descriptor_type::shader_resource_view:
	case descriptor_type::unordered_access_view: e.handle = static_cast<const resource_view *>(u.descriptors)[i].handle; return true;
	case descriptor_type::constant_buffer:
	case descriptor_type::constant_buffer_with_dynamic_offset:
	case descriptor_type::shader_storage_buffer:
	case descriptor_type::shader_storage_buffer_with_dynamic_offset:
	{
		const buffer_range &r = static_cast<const buffer_range *>(u.descriptors)[i];
		e.handle = r.buffer.handle; e.offset = r.offset; e.size = r.size;
		return true;
	}
	default: return false;
	}
}
static void desc_store(std::vector<desc_entry> &v, const desc_entry &e, uint32_t nth)
{
	for (desc_entry &x : v)
		if (x.binding == e.binding && nth-- == 0) { x = e; return; }
	v.push_back(e);
}
static bool on_update_descriptors(device *dev, uint32_t count, const descriptor_table_update *ups)
{
	if (!ours(dev)) return false;
	for (uint32_t k = 0; k < count; ++k)
	{
		const descriptor_table_update &u = ups[k];
		if (u.table.handle == 0 || u.descriptors == nullptr) continue;
		desc_shard &s = shard_of(u.table.handle);
		std::lock_guard<std::mutex> lock(s.m);
		if (s.t.size() > 20000) s.t.clear();   // sets of destroyed pools are never reported: start over
		auto &v = s.t[u.table.handle];
		desc_entry e;
		for (uint32_t i = 0; i < u.count && u.array_offset + i < DESC_MAX_ARRAY; ++i)
			if (desc_read(u, i, e)) desc_store(v, e, u.array_offset + i);
	}
	return false;
}
static bool on_copy_descriptors(device *dev, uint32_t count, const descriptor_table_copy *cs)
{
	if (!ours(dev)) return false;
	for (uint32_t k = 0; k < count; ++k)
	{
		const descriptor_table_copy &c = cs[k];
		std::vector<desc_entry> src;
		{
			desc_shard &s = shard_of(c.source_table.handle);
			std::lock_guard<std::mutex> lock(s.m);
			const auto it = s.t.find(c.source_table.handle);
			if (it == s.t.end()) continue;
			for (const desc_entry &e : it->second) if (e.binding == c.source_binding) src.push_back(e);
		}
		desc_shard &s = shard_of(c.dest_table.handle);
		std::lock_guard<std::mutex> lock(s.m);
		auto &v = s.t[c.dest_table.handle];
		for (uint32_t i = 0; i < c.count && c.source_array_offset + i < src.size() && c.dest_array_offset + i < DESC_MAX_ARRAY; ++i)
		{
			desc_entry e = src[c.source_array_offset + i];
			e.binding = c.dest_binding;
			desc_store(v, e, c.dest_array_offset + i);
		}
	}
	return false;
}

// ---- command lists -----------------------------------------------------------------------------------------
// Where the transform of a draw can come from: counted per pass.
struct pass_rec
{
	std::string targets;
	uint32_t colors = 0, w = 0, h = 0; bool depth = false;
	format color_fmt[8] = {};
	uint32_t draws = 0, indexed = 0, indirect_calls = 0, indirect_draws = 0, mesh = 0, instanced = 0, dispatches = 0;
	uint64_t tris = 0, instances = 0;
	uint32_t by_push = 0, by_offset = 0, by_set = 0, by_first_instance = 0, by_instance_stream = 0, by_nothing = 0;
	std::set<uint64_t> pipes, vbs;
	std::map<std::string, uint32_t> positions;   // layout of the first vertex attribute -> draws
	std::map<std::string, uint32_t> vb_memory;   // where indexed draws read their vertices from -> draws

	void add(const pass_rec &o)
	{
		draws += o.draws; indexed += o.indexed; indirect_calls += o.indirect_calls; indirect_draws += o.indirect_draws; mesh += o.mesh;
		instanced += o.instanced; dispatches += o.dispatches; tris += o.tris; instances += o.instances;
		by_push += o.by_push; by_offset += o.by_offset; by_set += o.by_set; by_first_instance += o.by_first_instance;
		by_instance_stream += o.by_instance_stream; by_nothing += o.by_nothing;
		pipes.insert(o.pipes.begin(), o.pipes.end()); vbs.insert(o.vbs.begin(), o.vbs.end());
		for (const auto &p : o.positions) positions[p.first] += p.second;
		for (const auto &p : o.vb_memory) vb_memory[p.first] += p.second;
	}
	uint32_t all() const { return draws + indexed + indirect_calls + mesh; }
};
struct bound_set { uint64_t table = 0; std::vector<uint32_t> offsets; };

struct __declspec(uuid("5d0f9f1e-6b1c-4f57-9a3e-1c7a2b9e4d10")) cl_data
{
	bool recorded = false, in_pass = false;
	uint32_t draw_lines = 0, draw_lines_cut = 0;
	std::vector<std::string> lines;
	std::vector<pass_rec> passes;
	pass_rec cur, loose;      // loose: outside a pass, or (secondary lists) inside the caller's pass
	uint64_t gfx = 0, cs = 0; pipe_info gi, ci;
	std::unordered_set<uint64_t> inputs_written;
	uint64_t ib = 0, ib_off = 0; uint32_t ib_size = 0;
	uint64_t vb[16] = {}, vb_off[16] = {}; uint32_t vb_stride[16] = {};
	bound_set sets[2][8];     // [graphics, compute]
	bool d_push = false, d_offset = false, d_set = false;
	uint32_t push_bytes = 0, last_first_instance = 0;
};
static cl_data *data_of(command_list *cl) { return cl->get_private_data<cl_data>(); }

static void on_init_cl(command_list *cl) { if (ours(cl->get_device())) cl->create_private_data<cl_data>(); }
static void on_destroy_cl(command_list *cl) { if (data_of(cl)) cl->destroy_private_data<cl_data>(); }

// ---- trace state -------------------------------------------------------------------------------------------
enum { T_IDLE, T_ARMED, T_WARMUP, T_WRITE };
static std::atomic<int> g_trace{ T_IDLE };
static std::atomic<bool> g_rec{ false };       // command lists that begin now are recorded
static int g_trace_left = 0, g_trace_no = 0;
static std::mutex g_frame_m;                   // the frame being put together, in submission order
static std::vector<std::string> g_frame_lines;
static std::vector<pass_rec> g_frame_passes;
static std::atomic<uint32_t> g_lists_seen{ 0 }, g_lists_missed{ 0 };

static std::atomic<uint32_t> g_n_draws{ 0 }, g_n_indirect{ 0 }, g_n_dispatch{ 0 }, g_n_passes{ 0 };
static std::atomic<uint64_t> g_frame{ 0 };
static std::atomic<uint32_t> g_bb_w{ 0 }, g_bb_h{ 0 };

// for the window
static std::mutex g_ui_m;
static std::vector<std::string> g_ui_verdict, g_ui_passes, g_ui_camera;
static std::string g_ui_device, g_ui_mods, g_ui_rt, g_ui_rtest;
static uint32_t g_ui_draws, g_ui_indirect, g_ui_dispatch, g_ui_passes_n; static float g_ui_fps;

// Recorded data of a list, or null when it isn't traced.
static cl_data *rec(command_list *cl)
{
	if (g_own || !g_rec.load(std::memory_order_relaxed)) return nullptr;
	cl_data *d = data_of(cl);
	return d && d->recorded ? d : nullptr;
}
static void on_reset_cl(command_list *cl)
{
	cl_data *d = data_of(cl);
	if (!d) return;
	const bool now = g_rec.load();
	if (!now && !d->recorded) return;
	*d = cl_data();
	d->recorded = now;
}

static std::string elem_str(const elem &e, uint32_t stride)
{
	return strf("loc%u %s +%u/%u b%u%s", e.location, fmt_str(e.fmt).c_str(), e.offset, stride ? stride : e.stride, e.binding, e.rate ? " per instance" : "");
}
static std::string pipe_str(const pipe_info &p)
{
	if (p.cs) return strf("cs 0x%08X", p.cs);
	std::string s = strf("%s 0x%08X", p.mesh ? "ms" : "vs", p.vs);
	s += p.ps ? strf(" ps 0x%08X", p.ps) : " no ps";
	return s;
}
static uint64_t pipe_key(const pipe_info &p) { return static_cast<uint64_t>(p.vs) << 32 | p.ps; }

// What the bound descriptor sets hold, once per shader and list.
static void write_inputs(command_list *cl, cl_data *d, bool compute)
{
	if (!cfg.inputs || !cfg.descriptor_hooks) return;
	const uint64_t pipe = compute ? d->cs : d->gfx;
	if (pipe == 0 || !d->inputs_written.insert(pipe).second) return;
	std::string s;
	for (uint32_t i = 0; i < 8; ++i)
	{
		const bound_set &b = d->sets[compute][i];
		if (!b.table) continue;
		std::vector<desc_entry> v;
		{
			desc_shard &sh = shard_of(b.table);
			std::lock_guard<std::mutex> lock(sh.m);
			const auto it = sh.t.find(b.table);
			if (it != sh.t.end()) v = it->second;
		}
		uint32_t last = ~0u, same = 0;
		for (const desc_entry &e : v)
		{
			if (!e.handle) continue;
			same = e.binding == last ? same + 1 : 0; last = e.binding;
			if (same == 4) s += strf("\n          set%u.%u ... array", i, e.binding);
			if (same >= 4) continue;
			const bool storage = e.type == descriptor_type::shader_storage_buffer || e.type == descriptor_type::shader_storage_buffer_with_dynamic_offset;
			const bool constants = e.type == descriptor_type::constant_buffer || e.type == descriptor_type::constant_buffer_with_dynamic_offset;
			if (storage || constants)
				s += strf("\n          set%u.%u %s %llx +%llu, %lld bytes", i, e.binding, storage ? "storage" : "constants", static_cast<ull>(e.handle), static_cast<ull>(e.offset), static_cast<long long>(e.size));
			else
				s += strf("\n          set%u.%u %s %s", i, e.binding, e.type == descriptor_type::unordered_access_view ? "image rw" : "texture", view_str(resource_view{ e.handle }).c_str());
		}
		if (!b.offsets.empty())
		{
			s += strf("\n          dynamic offsets from set%u on:", i);
			for (uint32_t o : b.offsets) s += strf(" %u", o);
		}
	}
	if (!s.empty()) d->lines.push_back("        inputs of " + pipe_str(compute ? d->ci : d->gi) + s);
}

// ---- events: passes ----------------------------------------------------------------------------------------
static bool on_begin_pass(command_list *cl, uint32_t count, const render_pass_render_target_desc *rts, const render_pass_depth_stencil_desc *ds, render_pass_flags)
{
	g_n_passes.fetch_add(1, std::memory_order_relaxed);
	cl_data *d = rec(cl);
	if (!d) return false;
	d->in_pass = true;
	d->cur = pass_rec();
	pass_rec &p = d->cur;
	for (uint32_t i = 0; i < count && i < 8; ++i)
	{
		if (!rts[i].view.handle) continue;
		const resource r{ view_tex(rts[i].view) };
		tex_info t{}; tex_get(r.handle, t);
		p.color_fmt[p.colors++] = t.fmt; p.w = t.w; p.h = t.h;
		p.targets += strf(" | RT%u %s%s", i, tex_str(r).c_str(), rts[i].load_op == render_pass_load_op::clear ? " (clear)" : rts[i].load_op == render_pass_load_op::load ? "" : " (discard)");
	}
	if (ds && ds->view.handle)
	{
		const resource r{ view_tex(ds->view) };
		tex_info t{}; tex_get(r.handle, t);
		p.depth = true;
		if (!p.colors) { p.w = t.w; p.h = t.h; }
		p.targets += " | depth " + tex_str(r);
		if (ds->depth_load_op == render_pass_load_op::clear) p.targets += strf(" (clear %.3f)", ds->clear_depth);
	}
	d->lines.push_back("  PASS" + p.targets);
	return false;
}
static std::string pass_summary(const pass_rec &p)
{
	std::string s = strf("%u draws, %u indexed (%.1f k triangles, %u instanced, %llu instances)", p.draws, p.indexed, p.tris / 1000.0, p.instanced, static_cast<ull>(p.instances));
	if (p.indirect_calls) s += strf(", %u INDIRECT calls (up to %u draws)", p.indirect_calls, p.indirect_draws);
	if (p.mesh) s += strf(", %u mesh-shader draws", p.mesh);
	s += strf(", %zu shader pairs, %zu vertex buffers", p.pipes.size(), p.vbs.size());
	return s;
}
static bool on_end_pass(command_list *cl)
{
	cl_data *d = rec(cl);
	if (!d || !d->in_pass) return false;
	d->in_pass = false;
	d->lines.push_back("  END  " + pass_summary(d->cur));
	d->passes.push_back(d->cur);
	return false;
}

// ---- events: bindings --------------------------------------------------------------------------------------
static void on_bind_pipeline(command_list *cl, pipeline_stage stages, pipeline p)
{
	cl_data *d = rec(cl);
	if (!d) return;
	if (stages == pipeline_stage::all_compute) { d->cs = p.handle; d->ci = pipe_get(p.handle); }
	else if (d->gfx != p.handle) { d->gfx = p.handle; d->gi = pipe_get(p.handle); }
}
static void on_bind_ib(command_list *cl, resource b, uint64_t off, uint32_t size)
{
	if (cl_data *d = rec(cl)) { d->ib = b.handle; d->ib_off = off; d->ib_size = size; }
}
static void on_bind_vbs(command_list *cl, uint32_t first, uint32_t count, const resource *b, const uint64_t *off, const uint32_t *strides)
{
	cl_data *d = rec(cl);
	if (!d) return;
	for (uint32_t i = 0; i < count && first + i < 16; ++i)
	{
		d->vb[first + i] = b[i].handle; d->vb_off[first + i] = off ? off[i] : 0; d->vb_stride[first + i] = strides ? strides[i] : 0;
	}
}
static void on_bind_sets(command_list *cl, shader_stage stages, pipeline_layout, uint32_t first, uint32_t count, const descriptor_table *t, uint32_t n_off, const uint32_t *off)
{
	cl_data *d = rec(cl);
	if (!d) return;
	const bool compute = stages == shader_stage::all_compute;
	for (uint32_t i = 0; i < count && first + i < 8; ++i)
	{
		bound_set &b = d->sets[compute][first + i];
		if (!compute && b.table != t[i].handle) d->d_set = true;
		b.table = t[i].handle;
		// Vulkan gives one list of offsets for all sets; which set each belongs to isn't known here, so the first gets them.
		std::vector<uint32_t> o;
		if (i == 0 && n_off) o.assign(off, off + n_off);
		if (!compute && o != b.offsets) d->d_offset = true;
		b.offsets = std::move(o);
	}
}
static void on_push_constants(command_list *cl, shader_stage, pipeline_layout, uint32_t, uint32_t first, uint32_t count, const void *)
{
	if (cl_data *d = rec(cl)) { d->d_push = true; d->push_bytes = std::max(d->push_bytes, (first + count) * 4); }
}

// ---- events: draws -----------------------------------------------------------------------------------------
static std::string draw_source(cl_data *d, pass_rec &p, uint32_t first_instance)
{
	// which of the ways to hand over a transform changed since the draw before
	std::string s;
	if (d->d_push) { ++p.by_push; s += strf(" push(%uB)", d->push_bytes); }
	if (d->d_offset) { ++p.by_offset; s += " offset"; }
	if (d->d_set) { ++p.by_set; s += " set"; }
	if (first_instance != d->last_first_instance) { ++p.by_first_instance; s += " first_instance"; }
	bool stream = false;
	for (const elem &e : d->gi.in) if (e.rate) stream = true;
	if (stream) { ++p.by_instance_stream; s += " instance_stream"; }
	if (s.empty()) { ++p.by_nothing; s = " (same)"; }
	d->last_first_instance = first_instance;
	d->d_push = d->d_offset = d->d_set = false; d->push_bytes = 0;
	return s;
}
static bool want_line(cl_data *d)
{
	if (!cfg.every_draw) return false;
	if (d->draw_lines >= static_cast<uint32_t>(cfg.max_draw_lines)) { ++d->draw_lines_cut; return false; }
	++d->draw_lines;
	return true;
}
static void note_mesh(cl_data *d, pass_rec &p)
{
	p.pipes.insert(pipe_key(d->gi));
	if (d->gi.in.empty()) { ++p.positions["no vertex attributes (read from a buffer by the shader)"]; return; }
	const elem *e = &d->gi.in[0];
	for (const elem &x : d->gi.in) if (x.location < e->location) e = &x;
	++p.positions[elem_str(*e, e->binding < 16 ? d->vb_stride[e->binding] : 0)];
	if (e->binding >= 16) return;
	const uint64_t vb = d->vb[e->binding];
	p.vbs.insert(vb);
	std::shared_lock<std::shared_mutex> lock(g_res_m);
	const auto it = g_bufs.find(vb);
	++p.vb_memory[it == g_bufs.end() ? "unknown buffer" : std::string(heap_str(it->second.heap)) + ", " + usage_str(it->second.usage)];
}
static bool on_draw(command_list *cl, uint32_t verts, uint32_t insts, uint32_t, uint32_t first_instance)
{
	g_n_draws.fetch_add(1, std::memory_order_relaxed);
	cl_data *d = rec(cl);
	if (!d) return false;
	pass_rec &p = d->in_pass ? d->cur : d->loose;
	++p.draws; p.tris += static_cast<uint64_t>(verts / 3) * insts; p.instances += insts;
	p.pipes.insert(pipe_key(d->gi));
	const std::string src = draw_source(d, p, first_instance);
	if (want_line(d)) d->lines.push_back(strf("    D  %u verts x%u | %s |%s%s", verts, insts, pipe_str(d->gi).c_str(), src.c_str(), verts == 3 || verts == 4 ? " | full-screen?" : ""));
	write_inputs(cl, d, false);
	return false;
}
static bool on_draw_indexed(command_list *cl, uint32_t idx, uint32_t insts, uint32_t first, int32_t voff, uint32_t first_instance)
{
	g_n_draws.fetch_add(1, std::memory_order_relaxed);
	cl_data *d = rec(cl);
	if (!d) return false;
	pass_rec &p = d->in_pass ? d->cur : d->loose;
	++p.indexed; p.tris += static_cast<uint64_t>(idx / 3) * insts; p.instances += insts; p.instanced += insts > 1;
	note_mesh(d, p);
	const std::string src = draw_source(d, p, first_instance);
	if (want_line(d))
	{
		std::string s = strf("    DI %u idx x%u first %u voff %d finst %u | %s | ib %llx+%llu %u-bit | vb", idx, insts, first, voff, first_instance,
			pipe_str(d->gi).c_str(), static_cast<ull>(d->ib), static_cast<ull>(d->ib_off), d->ib_size * 8);
		std::set<uint32_t> bs;
		for (const elem &e : d->gi.in) if (e.binding < 16) bs.insert(e.binding);
		for (uint32_t b : bs) s += strf(" %u:%llx+%llu", b, static_cast<ull>(d->vb[b]), static_cast<ull>(d->vb_off[b]));
		d->lines.push_back(s + " |" + src);
	}
	write_inputs(cl, d, false);
	return false;
}
static bool on_dispatch(command_list *cl, uint32_t x, uint32_t y, uint32_t z)
{
	g_n_dispatch.fetch_add(1, std::memory_order_relaxed);
	cl_data *d = rec(cl);
	if (!d) return false;
	++d->loose.dispatches;
	d->lines.push_back(strf("  DISPATCH %ux%ux%u | ", x, y, z) + pipe_str(d->ci));
	write_inputs(cl, d, true);
	return false;
}
static bool on_dispatch_mesh(command_list *cl, uint32_t x, uint32_t y, uint32_t z)
{
	g_n_indirect.fetch_add(1, std::memory_order_relaxed);
	cl_data *d = rec(cl);
	if (!d) return false;
	++(d->in_pass ? d->cur : d->loose).mesh;
	if (want_line(d)) d->lines.push_back(strf("    MESH %ux%ux%u | ", x, y, z) + pipe_str(d->gi));
	write_inputs(cl, d, false);
	return false;
}
static bool on_indirect(command_list *cl, indirect_command type, resource b, uint64_t off, uint32_t count, uint32_t stride)
{
	const bool compute = type == indirect_command::dispatch;
	(compute ? g_n_dispatch : g_n_indirect).fetch_add(1, std::memory_order_relaxed);
	cl_data *d = rec(cl);
	if (!d) return false;
	const char *n = compute ? "dispatch" : type == indirect_command::draw_indexed ? "draw indexed" : type == indirect_command::draw ? "draw" :
		type == indirect_command::dispatch_mesh ? "mesh" : type == indirect_command::dispatch_rays ? "rays" : "?";
	if (compute) ++d->loose.dispatches;
	else
	{
		pass_rec &p = d->in_pass ? d->cur : d->loose;
		++p.indirect_calls; p.indirect_draws += count;
		if (type == indirect_command::draw_indexed) note_mesh(d, p);
		draw_source(d, p, d->last_first_instance);
	}
	d->lines.push_back(strf("    INDIRECT %s, up to %u, stride %u, args %llx+%llu | ", n, count, stride, static_cast<ull>(b.handle), static_cast<ull>(off)) + pipe_str(compute ? d->ci : d->gi));
	write_inputs(cl, d, compute);
	return false;
}

// ---- events: barriers and copies ---------------------------------------------------------------------------
static bool big_texture(resource r)
{
	tex_info t;
	return tex_get(r.handle, t) && t.w >= static_cast<uint32_t>(cfg.min_texture) && t.h >= static_cast<uint32_t>(cfg.min_texture);
}
static void on_barrier(command_list *cl, uint32_t n, const resource *r, const resource_usage *a, const resource_usage *b)
{
	if (!cfg.barriers) return;
	cl_data *d = rec(cl);
	if (!d) return;
	for (uint32_t i = 0; i < n; ++i)
	{
		if (!r[i].handle || a[i] == b[i] || !big_texture(r[i])) continue;
		d->lines.push_back("  barrier " + tex_str(r[i]) + "  " + usage_str(a[i]) + " -> " + usage_str(b[i]));
	}
}
static bool on_copy_texture(command_list *cl, resource s, uint32_t, const subresource_box *, resource t, uint32_t, const subresource_box *, filter_mode)
{
	if (!cfg.copies) return false;
	cl_data *d = rec(cl);
	if (!d) return false;
	if (big_texture(t)) d->lines.push_back("  copy " + tex_str(s) + " -> " + tex_str(t));
	return false;
}
static bool on_copy_buffer(command_list *cl, resource s, uint64_t so, resource t, uint64_t to, uint64_t size)
{
	if (!cfg.copies) return false;
	if (cl_data *d = rec(cl))
		d->lines.push_back(strf("  copy buffer %llx+%llu -> %llx+%llu, %llu bytes", static_cast<ull>(s.handle), static_cast<ull>(so), static_cast<ull>(t.handle), static_cast<ull>(to), static_cast<ull>(size)));
	return false;
}
static bool on_build_as(command_list *cl, acceleration_structure_type type, acceleration_structure_build_flags, uint32_t count, const acceleration_structure_build_input *,
	resource, uint64_t, resource_view, resource_view, acceleration_structure_build_mode)
{
	static std::atomic<bool> told{ false };
	if (!g_own_build && ours(cl->get_device()) && !told.exchange(true)) logf("[rt] Ray tracing scenes ARE BUILT on the game's device. If that is the game's own work, its scene can be used.");
	if (cl_data *d = rec(cl)) d->lines.push_back(strf("  BUILD %s, %u inputs", type == acceleration_structure_type::top_level ? "TLAS" : "BLAS", count));
	return false;
}

// ---- events: submission ------------------------------------------------------------------------------------
static void on_execute_secondary(command_list *cl, command_list *sec)
{
	cl_data *d = rec(cl);
	if (!d) return;
	const cl_data *s = data_of(sec);
	if (!s || !s->recorded) { d->lines.push_back("  (a secondary list recorded before the trace)"); ++g_lists_missed; return; }
	d->lines.push_back("  secondary list:");
	d->lines.insert(d->lines.end(), s->lines.begin(), s->lines.end());
	d->passes.insert(d->passes.end(), s->passes.begin(), s->passes.end());
	(d->in_pass ? d->cur : d->loose).add(s->loose);
	d->draw_lines_cut += s->draw_lines_cut;
}
static void on_execute(command_queue *q, command_list *cl)
{
	if (g_trace.load(std::memory_order_relaxed) != T_WRITE) return;
	cl_data *d = data_of(cl);
	if (!d) return;
	std::lock_guard<std::mutex> lock(g_frame_m);
	if (!d->recorded) { ++g_lists_missed; g_frame_lines.push_back("LIST (recorded before the trace, contents not seen)"); return; }
	++g_lists_seen;
	const uint32_t t = static_cast<uint32_t>(q->get_type());
	g_frame_lines.push_back(strf("LIST %llx on %s queue", static_cast<ull>(cl->get_native()),
		t & static_cast<uint32_t>(command_queue_type::graphics) ? "the graphics" : t & static_cast<uint32_t>(command_queue_type::compute) ? "a COMPUTE" : "a copy"));
	g_frame_lines.insert(g_frame_lines.end(), d->lines.begin(), d->lines.end());
	if (d->draw_lines_cut) g_frame_lines.push_back(strf("  (%u more draws not written: \"Draw lines per command list\")", d->draw_lines_cut));
	g_frame_passes.insert(g_frame_passes.end(), d->passes.begin(), d->passes.end());
	if (d->loose.all()) g_frame_lines.push_back("  outside passes: " + pass_summary(d->loose));
}

// ---- results of a trace ------------------------------------------------------------------------------------
// The G-buffer: depth, 3 or more colour targets, the most geometry. Sizes and formats are not assumed.
static const pass_rec *find_gbuffer(const std::vector<pass_rec> &ps)
{
	const pass_rec *best = nullptr;
	const auto score = [](const pass_rec &p) { return static_cast<uint64_t>(p.indexed + p.draws + p.mesh) + std::max(p.indirect_calls, p.indirect_draws); };
	for (const pass_rec &p : ps)
		if (p.depth && p.colors >= 3 && score(p) > 0 && (!best || score(p) > score(*best))) best = &p;
	return best;
}
static std::string top_of(const std::map<std::string, uint32_t> &m, uint32_t n = 4)
{
	std::vector<std::pair<uint32_t, std::string>> v;
	for (const auto &x : m) v.push_back({ x.second, x.first });
	std::sort(v.rbegin(), v.rend());
	std::string s;
	for (uint32_t i = 0; i < v.size() && i < n; ++i) s += strf("%s%u draws: %s", i ? "; " : "", v[i].first, v[i].second.c_str());
	if (v.size() > n) s += strf("; %zu more", v.size() - n);
	return s;
}
static std::vector<std::string> verdict(const std::vector<pass_rec> &ps)
{
	std::vector<std::string> v;
	const pass_rec *found = find_gbuffer(ps);
	if (!found)
	{
		v.push_back("No G-buffer pass found (depth, 3 or more colour targets, with draws). The renderer may be forward, or the pass was not seen.");
		return v;
	}
	// engines split the G-buffer over several passes on the same targets
	pass_rec g = *found;
	uint32_t parts = 0;
	for (const pass_rec &p : ps)
	{
		if (!p.depth || p.targets.empty() || p.w != found->w || p.h != found->h || p.colors != found->colors || memcmp(p.color_fmt, found->color_fmt, sizeof(p.color_fmt)) != 0) continue;
		++parts;
		if (&p != found) g.add(p);
	}
	std::string f;
	for (uint32_t i = 0; i < g.colors; ++i) f += (i ? ", " : "") + fmt_str(g.color_fmt[i]);
	v.push_back(strf("G-buffer: %ux%u, %u targets (%s), %u pass(es).", g.w, g.h, g.colors, f.c_str(), parts));
	v.push_back("Its geometry: " + pass_summary(g) + ".");
	const uint32_t direct = g.indexed + g.draws, gpu = std::max(g.indirect_calls, g.indirect_draws) + g.mesh;
	if (gpu == 0) v.push_back("READABLE: every G-buffer draw comes from the CPU. Meshes can be collected from the draws.");
	else if (gpu * 10 <= direct) v.push_back(strf("MOSTLY READABLE: up to %u of %u G-buffer draws are decided by the GPU.", gpu, gpu + direct));
	else v.push_back(strf("%s: up to %u draws are decided by the GPU, against %u direct ones. The first kind must be read from the indirect arguments and the game's object buffers.", gpu > direct ? "GPU-DRIVEN" : "MIXED", gpu, direct));
	v.push_back(strf("Changes between draws: push constants %u, constant-buffer offset %u, descriptor set %u, first instance %u, instance stream %u, nothing %u.",
		g.by_push, g.by_offset, g.by_set, g.by_first_instance, g.by_instance_stream, g.by_nothing));
	if (!g.positions.empty()) v.push_back("First vertex attribute (probably the position): " + top_of(g.positions) + ".");
	if (!g.vb_memory.empty()) v.push_back("Vertex buffers: " + top_of(g.vb_memory) + ".");
	uint32_t shadow = 0; uint64_t stris = 0;
	for (const pass_rec &p : ps) if (p.depth && !p.colors && p.w == p.h && p.all()) { ++shadow; stris += p.tris; }
	v.push_back(strf("Square depth-only passes (shadow maps): %u, %.1f k triangles. They can show casters that are off screen.", shadow, stris / 1000.0));
	return v;
}
static void census()
{
	struct group { tex_info t; uint32_t n; };
	std::vector<group> gs;
	{
		std::shared_lock<std::shared_mutex> lock(g_res_m);
		for (const auto &[h, t] : g_texs)
		{
			if (t.w < 320 || t.h < 180 || !(static_cast<uint32_t>(t.usage) & (0x4 | 0x8 | 0x30))) continue;
			bool found = false;
			for (group &g : gs) if (g.t.w == t.w && g.t.h == t.h && g.t.fmt == t.fmt && g.t.usage == t.usage && g.t.layers == t.layers) { ++g.n; found = true; break; }
			if (!found) gs.push_back({ t, 1 });
		}
	}
	std::sort(gs.begin(), gs.end(), [](const group &a, const group &b) { return static_cast<uint64_t>(a.t.w) * a.t.h > static_cast<uint64_t>(b.t.w) * b.t.h; });
	logf("--- Render targets, images and depth buffers of 320x180 and more ---");
	for (const group &g : gs)
	{
		const char *hint = "";
		if (g.t.fmt == format::r16g16_float || g.t.fmt == format::r16g16_snorm) hint = "  <- motion vectors?";
		else if (g.n == 2 && (g.t.fmt == format::r16g16b16a16_float || g.t.fmt == format::r11g11b10_float)) hint = "  <- history pair?";
		logf("  %5ux%-5u x%-2u %-12s count %-2u %s%s", g.t.w, g.t.h, g.t.layers, fmt_str(g.t.fmt).c_str(), g.n, usage_str(g.t.usage).c_str(), hint);
	}
}
static void trace_end_frame()
{
	std::vector<std::string> lines; std::vector<pass_rec> passes; uint32_t seen, missed;
	{
		std::lock_guard<std::mutex> lock(g_frame_m);
		lines.swap(g_frame_lines); passes.swap(g_frame_passes);
		seen = g_lists_seen.exchange(0); missed = g_lists_missed.exchange(0);
	}
	const std::wstring path = dump_dir() + L"trace_" + std::to_wstring(g_trace_no) + L".txt";
	if (FILE *f = _wfsopen(path.c_str(), L"w", _SH_DENYWR))
	{
		fprintf(f, "Claude Tracing 0.2 for No Man's Sky, frame %llu, screen %ux%u. In the order of submission.\n", static_cast<ull>(g_frame.load()), g_bb_w.load(), g_bb_h.load());
		for (const std::string &l : lines) { fputs(l.c_str(), f); fputc('\n', f); }
		fclose(f);
	}
	else logf("[trace] The trace file could not be written. Is the game's folder write-protected?");
	logf("\n=== TRACE %d: %u lists, %zu passes, %zu lines in claudetracingnms_dump\\trace_%d.txt ===", g_trace_no, seen, passes.size(), lines.size(), g_trace_no);
	if (missed) logf("  %u list(s) were recorded before the trace and not seen. Raise \"Warm-up frames\"; if it stays, the game reuses its lists.", missed);
	std::vector<std::string> ui;
	for (const pass_rec &p : passes)
	{
		if (!p.all()) continue;
		logs("  pass" + p.targets);
		logs("       " + pass_summary(p));
		ui.push_back(strf("%ux%u, %u colour%s: ", p.w, p.h, p.colors, p.depth ? " + depth" : "") + pass_summary(p));
	}
	const std::vector<std::string> v = verdict(passes);
	logf("--- Verdict ---");
	for (const std::string &s : v) logs("  " + s);
	std::lock_guard<std::mutex> lock(g_ui_m);
	g_ui_verdict = v; g_ui_passes = std::move(ui);
}
// Once per frame, at present.
static void trace_step()
{
	const int s = g_trace.load();
	if (s == T_ARMED)
	{
		logf("[trace] Recording starts (frame %llu).", static_cast<ull>(g_frame.load()));
		g_trace_left = cfg.warmup_frames; g_rec = true; g_trace = T_WARMUP;
	}
	else if (s == T_WARMUP && --g_trace_left <= 0)
	{
		{ std::lock_guard<std::mutex> lock(g_frame_m); g_frame_lines.clear(); g_frame_passes.clear(); g_lists_seen = 0; g_lists_missed = 0; }
		logf("[trace] Warmed up, the next frame is written.");
		g_trace_left = cfg.trace_frames; g_trace = T_WRITE;
	}
	else if (s == T_WRITE)
	{
		trace_end_frame(); ++g_trace_no;
		if (--g_trace_left <= 0) { g_trace = T_IDLE; g_rec = false; census(); logf("=== END OF TRACE ===\n"); }
	}
}

// ---- camera scan -------------------------------------------------------------------------------------------
// Search: copy the readable constant buffers in batches, one batch per frame, and look for projections.
// Follow: copy the places that had one for N frames in a row; that gives the jitter and what changes with it.
enum { S_IDLE, S_ARMED, S_SEARCH, S_FOLLOW, S_READ };
static std::atomic<int> g_scan{ S_IDLE };
struct piece { uint64_t buf, off, size, at; };   // at = place in our copy
static struct
{
	std::mutex m;
	resource rb{}; uint64_t rb_size = 0;
	std::vector<piece> todo, flight, follow;
	uint32_t frame = 0, frames = 0, again = 0; bool lost = false; uint64_t stride = 0, searched = 0; float aspect = 0;
	std::vector<proj_hit> hits;
} sc;
static std::atomic<uint64_t> g_own_buffer{ 0 };   // ours: on_destroy_resource must not lock sc.m for it

static void scan_fail(const char *why)
{
	logf("[camera] Scan stopped: %s", why);
	{ std::lock_guard<std::mutex> lock(g_ui_m); g_ui_camera = { std::string("Stopped: ") + why }; }
	sc.again = 0;
	g_scan = S_IDLE;
}
// The game replaced a buffer in between: start over, a few times.
static void scan_again()
{
	if (++sc.again > 8) { scan_fail("the game keeps replacing the buffers with the camera. Fewer \"Frames to follow\" may help."); return; }
	logf("  The game replaced a buffer meanwhile: once more.");
	g_scan = S_ARMED;
}
static void scan_buffer_free(device *dev)
{
	if (sc.rb.handle) dev->destroy_resource(sc.rb);
	sc.rb = {}; sc.rb_size = 0; g_own_buffer = 0;
}
static bool scan_buffer_make(device *dev, uint64_t size)
{
	if (sc.rb.handle && sc.rb_size >= size) return true;
	scan_buffer_free(dev);
	if (!dev->create_resource(resource_desc(size, memory_heap::readback, resource_usage::copy_dest), nullptr, resource_usage::copy_dest, &sc.rb)) return false;
	sc.rb_size = size; g_own_buffer = sc.rb.handle;
	return true;
}
// Copies and waits for the copy. Called inside the game's present, where its queue is ours to use. No fence: ReShade can't make one
// on every Vulkan device. Caller holds sc.m, which on_destroy_resource takes too, so no buffer goes before its copy is done.
// A scan is a few dozen frames, each with this short wait; otherwise nothing ever waits.
static bool scan_copy(command_queue *q, const std::vector<piece> &ps)
{
	command_list *cl = q->get_immediate_command_list();
	if (!cl) return false;
	std::vector<piece> ok;
	{
		std::shared_lock<std::shared_mutex> lock(g_res_m);
		for (const piece &p : ps) { const auto it = g_bufs.find(p.buf); if (it != g_bufs.end() && p.off + p.size <= it->second.size) ok.push_back(p); }
	}
	sc.lost = ok.size() < ps.size();
	for (const piece &p : ok)
	{
		const resource src{ p.buf }; const resource_usage a = resource_usage::constant_buffer, b = resource_usage::copy_source;
		cl->barrier(1, &src, &a, &b);
		cl->copy_buffer_region(src, p.off, sc.rb, p.at, p.size);
		cl->barrier(1, &src, &b, &a);
	}
	q->flush_immediate_command_list();
	q->wait_idle();
	sc.flight.insert(sc.flight.end(), ok.begin(), ok.end());
	return true;
}
static void scan_start(device *dev)
{
	sc.todo.clear(); sc.flight.clear(); sc.follow.clear(); sc.hits.clear();
	sc.frame = 0; sc.searched = 0;
	const uint32_t w = g_bb_w, h = g_bb_h;
	sc.aspect = cfg.aspect > 0 ? cfg.aspect : h ? static_cast<float>(w) / h : 16.0f / 9.0f;
	if (!scan_buffer_make(dev, static_cast<uint64_t>(cfg.scan_batch_mb) << 20)) { scan_fail("no readback memory."); return; }
	uint32_t locked = 0, n = 0; uint64_t total = 0;
	{
		std::shared_lock<std::shared_mutex> lock(g_res_m);
		for (const auto &[handle, b] : g_bufs)
		{
			const uint32_t u = static_cast<uint32_t>(b.usage);
			const bool constants = (u & static_cast<uint32_t>(resource_usage::constant_buffer)) != 0;
			const bool storage = (u & static_cast<uint32_t>(resource_usage::unordered_access)) != 0;
			if (handle == sc.rb.handle || (!constants && !(storage && cfg.scan_storage)) || b.size < 64) continue;
			if (!(u & static_cast<uint32_t>(resource_usage::copy_source))) { ++locked; continue; }
			++n;
			const uint64_t size = std::min<uint64_t>(b.size, static_cast<uint64_t>(cfg.scan_buffer_mb) << 20) & ~15ull;
			const uint64_t step = (sc.rb_size / 2) & ~255ull;   // large buffers go in overlapping parts
			for (uint64_t o = 0; ; o += step - 64)
			{
				sc.todo.push_back({ handle, o, std::min(step, size - o), 0 });
				if (size - o <= step) break;
			}
			total += size;
		}
	}
	logf("\n=== CAMERA SCAN: %u buffers, %.1f MB, aspect %.4f ===", n, total / 1048576.0, sc.aspect);
	if (locked) logf("  %u buffer(s) can't be read (made without copy rights).", locked);
	if (sc.todo.empty()) { scan_fail("no readable constant buffers. Is \"Make constants readable\" on since the start of the game?"); return; }
	g_scan = S_SEARCH;
}
static void scan_report(const uint8_t *data)
{
	logf("  %zu place(s) followed for %u frames.", sc.follow.size(), sc.frame);
	const float w = static_cast<float>(g_bb_w), h = static_cast<float>(g_bb_h);
	struct key { int layout; float sx, sy, z_a, z_b, w; bool operator<(const key &o) const { return memcmp(this, &o, sizeof(key)) < 0; } };
	struct found { uint32_t n = 0; std::vector<std::pair<float, float>> jit; uint64_t buf = 0, off = 0; };
	std::map<key, found> all;
	std::vector<std::pair<uint32_t, proj_hit>> place;   // frame, hit
	std::vector<proj_hit> hs(4096);
	for (uint32_t f = 0; f < sc.frame; ++f)
		for (const piece &p : sc.follow)
		{
			const size_t n = scan_block(data + f * sc.stride + p.at, p.size, p.buf, p.off, sc.aspect, cfg.aspect_tol, hs.data(), hs.size());
			for (size_t i = 0; i < n; ++i)
			{
				const key k{ hs[i].layout, hs[i].sx, hs[i].sy, hs[i].z_a, hs[i].z_b, hs[i].w };
				found &x = all[k];
				if (!x.n++) { x.buf = p.buf; x.off = hs[i].offset; }
				const std::pair<float, float> j{ hs[i].jx * w * 0.5f, hs[i].jy * h * 0.5f };
				if (std::find(x.jit.begin(), x.jit.end(), j) == x.jit.end()) x.jit.push_back(j);
				place.push_back({ f, hs[i] });
			}
		}
	std::vector<std::pair<uint32_t, key>> order;
	for (const auto &a : all) order.push_back({ a.second.n, a.first });
	std::sort(order.begin(), order.end(), [](const auto &a, const auto &b) { return a.first > b.first; });
	std::vector<std::string> ui;
	for (size_t i = 0; i < order.size() && i < 24; ++i)
	{
		const key &k = order[i].second; const found &x = all[k];
		const std::string s = strf("Projection (%s vectors): vertical FOV %.1f deg%s, %s, %zu jitter position(s)", k.layout ? "column" : "row",
			2 * std::atan(1 / std::fabs(k.sy)) * 57.29578f, k.sy < 0 ? ", y flipped" : "", std::fabs(k.z_a) < 0.01f ? "reversed-Z" : "normal Z", x.jit.size());
		logf("  %s | seen %u times | sx %.5f sy %.5f a %+.6f b %+.6f w %+.0f | first at %llx +0x%llx", s.c_str(), x.n, k.sx, k.sy, k.z_a, k.z_b, k.w, static_cast<ull>(x.buf), static_cast<ull>(x.off));
		std::string j;
		for (size_t n = 0; n < x.jit.size() && n < 64; ++n) j += strf(" (%+.3f,%+.3f)", x.jit[n].first, x.jit[n].second);
		logs("      jitter in screen pixels, in order of appearance:" + j);
		if (ui.size() < 6) ui.push_back(s);
	}
	if (order.empty()) { logf("  The places found first held no projection any more."); ui.push_back("The places found first held no projection any more. Scan again."); }
	// the blocks around the projections, for the view matrix, the position and last frame's matrices
	if (FILE *f = cfg.dump_windows && !place.empty() ? _wfsopen((dump_dir() + L"camera.txt").c_str(), L"w", _SH_DENYWR) : nullptr)
	{
		std::map<uint32_t, int> blocks;
		std::map<std::pair<uint32_t, uint64_t>, uint64_t> covered;   // frame, buffer -> end of the last block
		for (const auto &[fr, hit] : place)
		{
			if (fr > 1 && fr != sc.frame / 2 && fr != sc.frame - 1) continue;
			const auto ck = std::make_pair(fr, hit.resource);
			const auto c = covered.find(ck);
			if ((c != covered.end() && hit.offset + 64 <= c->second) || blocks[fr] >= cfg.dump_windows) continue;
			for (const piece &p : sc.follow)
			{
				if (p.buf != hit.resource || hit.offset < p.off || hit.offset + 64 > p.off + p.size) continue;
				++blocks[fr];
				const uint8_t *b = data + fr * sc.stride + p.at;
				const uint64_t at = hit.offset - p.off, from = at > 0x400 ? at - 0x400 : 0, to = std::min(p.size, from + 4096);
				covered[ck] = p.off + to;
				fprintf(f, "\nframe %u, buffer %llx +0x%llx, projection at +0x%llx\n", fr, static_cast<ull>(p.buf), static_cast<ull>(p.off + from), static_cast<ull>(hit.offset));
				for (uint64_t o = from; o + 16 <= to; o += 16)
				{
					float v[16] = {}; memcpy(v, b + o, static_cast<size_t>(std::min<uint64_t>(64, p.size - o)));
					proj_hit ph; const char *tag = "";
					if (o + 64 <= p.size)
					{
						if (test_projection(v, sc.aspect, cfg.aspect_tol, ph)) tag = "PROJECTION";
						else if (const int t = test_rotation(v)) tag = t == 2 ? "identity" : "ROTATION (view?)";
						else if (test_viewproj(v, hit.sx, std::fabs(hit.sy))) tag = "VIEW-PROJECTION";
					}
					fprintf(f, "  +0x%05llx %14.6g %14.6g %14.6g %14.6g  %s\n", static_cast<ull>(p.off + o), v[0], v[1], v[2], v[3], tag);
				}
				break;
			}
		}
		fclose(f);
		logf("  The blocks around them are in claudetracingnms_dump\\camera.txt.");
	}
	logf("=== END OF CAMERA SCAN ===\n");
	std::lock_guard<std::mutex> lock(g_ui_m);
	g_ui_camera = std::move(ui);
}
static void scan_step(command_queue *q)
{
	if (g_scan.load() == S_IDLE) return;
	device *dev = q->get_device();
	std::lock_guard<std::mutex> lock(sc.m);
	if (g_scan == S_ARMED) scan_start(dev);
	if (g_scan == S_SEARCH)
	{
		if (!sc.flight.empty())
		{
			void *p = nullptr;
			if (!dev->map_buffer_region(sc.rb, 0, UINT64_MAX, map_access::read_only, &p) || !p) { scan_fail("the copy could not be read."); return; }
			std::vector<proj_hit> h(4096);
			for (const piece &x : sc.flight)
			{
				const size_t n = scan_block(static_cast<const uint8_t *>(p) + x.at, x.size, x.buf, x.off, sc.aspect, cfg.aspect_tol, h.data(), h.size());
				sc.hits.insert(sc.hits.end(), h.begin(), h.begin() + n);
				sc.searched += x.size;
			}
			dev->unmap_buffer_region(sc.rb);
			sc.flight.clear();
		}
		if (!sc.todo.empty())
		{
			std::vector<piece> batch; uint64_t at = 0;
			while (!sc.todo.empty() && at + sc.todo.back().size <= sc.rb_size)
			{
				piece p = sc.todo.back(); sc.todo.pop_back();
				p.at = at; at += (p.size + 255) & ~255ull;
				batch.push_back(p);
			}
			if (batch.empty() || !scan_copy(q, batch)) { scan_fail("the copy could not be recorded on the queue the game presents with."); return; }
			return;
		}
		logf("  %.1f MB searched, %zu projection matrices.", sc.searched / 1048576.0, sc.hits.size());
		if (sc.hits.empty())
		{
			scan_fail("no projection matrix found. Try \"Look in storage buffers too\", or the game stores only finished view-projections (the shader dump tells).");
			return;
		}
		std::map<uint64_t, std::pair<uint64_t, uint64_t>> span;
		for (const proj_hit &h : sc.hits)
		{
			auto it = span.emplace(h.resource, std::make_pair(h.offset, h.offset)).first;
			it->second.first = std::min(it->second.first, h.offset); it->second.second = std::max(it->second.second, h.offset);
		}
		uint64_t at = 0;
		{
			std::shared_lock<std::shared_mutex> l2(g_res_m);
			for (const auto &[buf, s] : span)
			{
				const auto it = g_bufs.find(buf);
				if (it == g_bufs.end()) continue;
				// a margin: ring buffers put the camera elsewhere every frame
				const uint64_t from = s.first > 65536 ? (s.first - 65536) & ~15ull : 0;
				const uint64_t size = std::min<uint64_t>(std::min<uint64_t>(it->second.size, s.second + 65536) - from, 4u << 20) & ~15ull;
				if (at + size > (16u << 20)) break;
				sc.follow.push_back({ buf, from, size, at });
				at += (size + 255) & ~255ull;
			}
		}
		sc.stride = at; sc.frame = 0; sc.frames = static_cast<uint32_t>(cfg.scan_frames);
		if (sc.follow.empty()) { scan_again(); return; }
		if (!scan_buffer_make(dev, at * sc.frames)) { scan_fail("no memory to follow the camera."); return; }
		g_scan = S_FOLLOW;
		return;
	}
	if (g_scan == S_FOLLOW)
	{
		std::vector<piece> ps = sc.follow;
		for (piece &p : ps) p.at += sc.frame * sc.stride;
		if (!scan_copy(q, ps)) { scan_fail("the copy could not be recorded."); return; }
		if (sc.lost) { scan_again(); return; }
		if (++sc.frame >= sc.frames) g_scan = S_READ;
		return;
	}
	if (g_scan == S_READ)
	{
		void *p = nullptr;
		if (!dev->map_buffer_region(sc.rb, 0, UINT64_MAX, map_access::read_only, &p) || !p) { scan_fail("the copy could not be read."); return; }
		scan_report(static_cast<const uint8_t *>(p));
		dev->unmap_buffer_region(sc.rb);
		scan_buffer_free(dev);
		sc.again = 0; g_scan = S_IDLE;
	}
}

#include "effects.hpp"

// ---- events: resources and pipelines -----------------------------------------------------------------------
static bool on_create_resource(device *dev, resource_desc &d, subresource_data *, resource_usage)
{
	if (!ours(dev)) return false;
	constexpr auto bits = [](resource_usage x) { return static_cast<uint32_t>(x); };
	if (d.type == resource_type::texture_2d && cfg.enable_rt)
	{
		// the lighting buffers we write into
		const uint32_t had = bits(d.usage); const format f = d.texture.format;
		if (!(had & bits(resource_usage::render_target)) || !(had & bits(resource_usage::shader_resource)) || (had & bits(resource_usage::unordered_access)) || d.texture.samples > 1 || d.texture.width < 320 || d.texture.height < 180
			|| (f != format::r11g11b10_float && f != format::r8g8b8a8_unorm && f != format::r16g16b16a16_float)) return false;
		d.usage = static_cast<resource_usage>(had | bits(resource_usage::unordered_access));
		return true;
	}
	if (!cfg.readable_constants || d.type != resource_type::buffer) return false;
	const uint32_t u = static_cast<uint32_t>(d.usage), copy = static_cast<uint32_t>(resource_usage::copy_source);
	const uint32_t want = static_cast<uint32_t>(resource_usage::constant_buffer) | (cfg.enable_rt ? bits(resource_usage::vertex_buffer) | bits(resource_usage::index_buffer) | bits(resource_usage::unordered_access) : 0) | (cfg.scan_storage ? static_cast<uint32_t>(resource_usage::unordered_access) : 0);
	if (!(u & want) || (u & copy)) return false;
	d.usage = static_cast<resource_usage>(u | copy);
	return true;
}
static void on_init_resource(device *dev, const resource_desc &d, const subresource_data *, resource_usage, resource r)
{
	if (!ours(dev)) return;
	std::unique_lock<std::shared_mutex> lock(g_res_m);
	if (d.type == resource_type::buffer) { g_bufs[r.handle] = { d.buffer.size, d.usage, d.heap, ++g_buf_ids }; return; }
	g_texs[r.handle] = { d.texture.width, d.texture.height, d.texture.depth_or_layers, d.texture.format, d.usage, d.texture.samples };
}
static void on_init_view(device *dev, resource r, resource_usage, const resource_view_desc &vd, resource_view v)
{
	if (!ours(dev) || !v.handle) return;
	std::unique_lock<std::shared_mutex> lock(g_res_m);
	g_views[v.handle] = r.handle;
	if (vd.type == resource_view_type::texture_2d) g_flat_views.insert(v.handle); else g_flat_views.erase(v.handle);
}
static void on_destroy_view(device *dev, resource_view v)
{
	if (!ours(dev)) return;
	s_view_gone(v.handle);
	std::unique_lock<std::shared_mutex> lock(g_res_m);
	g_views.erase(v.handle); g_flat_views.erase(v.handle);
}
static void on_destroy_resource(device *dev, resource r)
{
	if (!ours(dev)) return;
	std::unique_lock<std::mutex> lock(sc.m, std::defer_lock);
	if (g_scan.load() != S_IDLE && r.handle != g_own_buffer.load())
	{
		lock.lock();   // waits for a copy that reads it
	}
	std::unique_lock<std::shared_mutex> l2(g_res_m);
	if (const auto it = g_bufs.find(r.handle); it != g_bufs.end())
	{
		if (sn.ok) { std::lock_guard<std::mutex> l3(g_dead_m); g_dead.push_back(it->second.id); }
		g_bufs.erase(it);
	}
	g_texs.erase(r.handle);
}

static uint32_t shader_note(const void *data, const char *kind)
{
	const shader_desc &s = *static_cast<const shader_desc *>(data);
	if (!s.code || !s.code_size) return 0;
	const uint32_t h = crc32_of(s.code, s.code_size);
	if (cfg.dump_shaders)
	{
		static std::mutex m; static std::unordered_set<uint32_t> done;
		std::lock_guard<std::mutex> lock(m);
		if (done.insert(h).second)
		{
			const std::wstring dir = dump_dir() + L"shaders";
			CreateDirectoryW(dir.c_str(), nullptr);
			wchar_t name[64]; swprintf(name, 64, L"\\%hs_0x%08X.spv", kind, h);
			if (FILE *f = _wfsopen((dir + name).c_str(), L"wb", _SH_DENYWR)) { fwrite(s.code, 1, s.code_size, f); fclose(f); }
		}
	}
	return h;
}
static void on_init_pipeline(device *dev, pipeline_layout, uint32_t n, const pipeline_subobject *so, pipeline p)
{
	if (!ours(dev)) return;
	pipe_info i; bool any = false;
	for (uint32_t k = 0; k < n; ++k)
	{
		if (!so[k].data || !so[k].count) continue;
		switch (so[k].type)
		{
		case pipeline_subobject_type::vertex_shader: i.vs = shader_note(so[k].data, "vs"); any = true; break;
		case pipeline_subobject_type::mesh_shader: i.vs = shader_note(so[k].data, "ms"); i.mesh = any = true; break;
		case pipeline_subobject_type::pixel_shader: i.ps = shader_note(so[k].data, "ps"); any = true; break;
		case pipeline_subobject_type::compute_shader: i.cs = shader_note(so[k].data, "cs"); any = true; break;
		case pipeline_subobject_type::input_layout:
			for (uint32_t e = 0; e < so[k].count; ++e)
			{
				const input_element &x = static_cast<const input_element *>(so[k].data)[e];
				i.in.push_back({ x.location, x.buffer_binding, x.offset, x.stride, x.instance_step_rate, x.format });
			}
			break;
		default: break;
		}
	}
	if (!any) return;
	std::unique_lock<std::shared_mutex> lock(g_pipe_m);
	g_pipes[p.handle] = std::move(i);
}
static void on_destroy_pipeline(device *dev, pipeline p)
{
	if (!ours(dev)) return;
	std::unique_lock<std::shared_mutex> lock(g_pipe_m);
	g_pipes.erase(p.handle);
}

// ---- events: device and frame ------------------------------------------------------------------------------
static std::string narrow(const wchar_t *w)
{
	char b[512] = {};
	WideCharToMultiByte(CP_UTF8, 0, w, -1, b, sizeof(b) - 1, nullptr, nullptr);
	return b;
}
// Other add-ons next to the game and the game's own mods: they change shaders, formats and meshes, so a log must name them.
static void list_mods()
{
	wchar_t exe[MAX_PATH] = {}; GetModuleFileNameW(nullptr, exe, MAX_PATH);   // the add-on may live outside the game's folder
	std::wstring game = exe; game.resize(game.find_last_of(L"\\/") + 1);
	const auto find = [](const std::wstring &pattern, bool dirs)
	{
		std::vector<std::string> v; WIN32_FIND_DATAW d;
		const HANDLE h = FindFirstFileW(pattern.c_str(), &d);
		if (h == INVALID_HANDLE_VALUE) return v;
		do
		{
			if (d.cFileName[0] == L'.') continue;
			if (dirs || !(d.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY)) v.push_back(narrow(d.cFileName));
		} while (FindNextFileW(h, &d));
		FindClose(h);
		return v;
	};
	std::vector<std::string> addons = find(g_dir + L"*.addon64", false), more = find(g_dir + L"*.addon", false);
	addons.insert(addons.end(), more.begin(), more.end());
	std::sort(addons.begin(), addons.end()); addons.erase(std::unique(addons.begin(), addons.end()), addons.end());
	std::string others; bool renodx = false;
	for (const std::string &a : addons)
	{
		if (a.find("claudetracingnms") != std::string::npos) continue;
		std::string low = a; for (char &c : low) c = static_cast<char>(tolower(static_cast<unsigned char>(c)));
		renodx |= low.find("renodx") != std::string::npos;
		others += (others.empty() ? "" : ", ") + a;
	}
	logs("[mods] Other add-ons in this folder: " + (others.empty() ? "none" : others));
	if (renodx) logf("[mods] RenoDX is there. Formats in this log can be its upgraded ones, and shader names those of its replacements.");
	// Binaries\NMS.exe, GAMEDATA\MODS next to Binaries (older versions: GAMEDATA\PCBANKS\MODS)
	std::vector<std::string> mods = find(game + L"..\\GAMEDATA\\MODS\\*", true), old = find(game + L"..\\GAMEDATA\\PCBANKS\\MODS\\*", true);
	mods.insert(mods.end(), old.begin(), old.end());
	logf("[mods] Game mods: %zu", mods.size());
	for (size_t i = 0; i < mods.size() && i < 100; ++i) logs("    " + mods[i]);
	std::lock_guard<std::mutex> lock(g_ui_m);
	g_ui_mods = strf("Other add-ons: %s. Game mods: %zu.", others.empty() ? "none" : others.c_str(), mods.size());
}
static void on_init_device(device *dev)
{
	char name[256] = "unknown"; uint32_t ver = 0, vendor = 0;
	dev->get_property(device_properties::description, name);
	dev->get_property(device_properties::api_version, &ver);
	dev->get_property(device_properties::vendor_id, &vendor);
	if (!ours(dev)) { logf("[device] %s: a device that isn't Vulkan (0x%x), ignored.", name, static_cast<uint32_t>(dev->get_api())); return; }
	const bool rt = dev->check_capability(device_caps::ray_tracing);
	logf("[device] %s, Vulkan, version 0x%x, vendor 0x%x", name, ver, vendor);
	logf("[device] Ray tracing in this device: %s", !rt ? "no" : g_rt.device_ok ? "on, added by this add-on" : "on, by the game");
	std::lock_guard<std::mutex> lock(g_ui_m);
	g_ui_device = strf("%s, Vulkan", name);
	const rt_profile pr = profile_of(g_rt);
	g_ui_rt = strf("%s: ray tracing %s. Plan for this card: %s; %s; %s; %s.", gen_name(g_rt.gen), !rt ? "off" : g_rt.device_ok ? "switched on by this add-on" : "switched on by the game", pr.rays, pr.foliage, pr.upscaler, pr.denoiser);
}
static void on_destroy_device(device *dev)
{
	if (!ours(dev)) return;
	if (gpu.dev == reinterpret_cast<VkDevice>(dev->get_native())) { fx_forget(); scene_forget(); }
	std::lock_guard<std::mutex> lock(sc.m);
	scan_buffer_free(dev);
	g_scan = S_IDLE;
}
static void on_init_swapchain(swapchain *s, bool)
{
	if (!ours(s->get_device())) return;
	const resource_desc d = s->get_device()->get_resource_desc(s->get_back_buffer(0));
	g_bb_w = d.texture.width; g_bb_h = d.texture.height;
	logf("[screen] %ux%u %s, colour space %u", d.texture.width, d.texture.height, fmt_str(d.texture.format).c_str(), static_cast<uint32_t>(s->get_color_space()));
}

static void on_present(command_queue *q, swapchain *, const rect *, const rect *, uint32_t, const rect *)
{
	if (!ours(q->get_device())) return;
	const uint32_t draws = g_n_draws.exchange(0), indirect = g_n_indirect.exchange(0), disp = g_n_dispatch.exchange(0), passes = g_n_passes.exchange(0);
	// frame generation presents pictures without drawing: those are no frames
	static int empty = 0;
	if (draws + indirect + disp + passes == 0) { if (++empty <= 8) return; }
	else empty = 0;
	++g_frame;
	trace_step();
	scan_step(q);
	static bool rays_tested = false;
	if (!rays_tested && cfg.rt_test && g_frame > 120)
	{
		rays_tested = true;
		const std::string t = rt_selftest(q);
		logf("[rt] Ray test %s.", t.c_str());
		std::lock_guard<std::mutex> lock(g_ui_m); g_ui_rtest = t;
	}

	// gameplay: enough draws for long enough
	static ULONGLONG since = 0, play = 0, last = GetTickCount64();
	static bool traced = false, scanned = false;
	const ULONGLONG now = GetTickCount64();
	if (draws + indirect < static_cast<uint32_t>(cfg.gameplay_draws)) since = 0;
	else if (!since) since = now;
	if (!play && since && now - since > cfg.gameplay_seconds * 1000) { play = now; logf("[auto] Gameplay recognized (%u draws, %u indirect).", draws, indirect); }
	if (play && since && g_trace == T_IDLE && g_scan == S_IDLE)
	{
		if (!traced && cfg.auto_trace && now - play > cfg.trace_delay * 1000) { traced = true; logf("[auto] Trace."); g_trace = T_ARMED; }
		else if (!scanned && cfg.auto_scan && now - play > cfg.scan_delay * 1000) { scanned = true; logf("[auto] Camera scan."); g_scan = S_ARMED; }
	}

	// summary
	static uint32_t frames = 0; static uint64_t s_draws = 0, s_ind = 0, s_disp = 0, s_pass = 0;
	++frames; s_draws += draws; s_ind += indirect; s_disp += disp; s_pass += passes;
	const ULONGLONG dt = now - last;
	if (dt >= cfg.log_interval * 1000)
	{
		scene_log();
		size_t nb, nt, np;
		{ std::shared_lock<std::shared_mutex> l(g_res_m); nb = g_bufs.size(); nt = g_texs.size(); }
		{ std::shared_lock<std::shared_mutex> l(g_pipe_m); np = g_pipes.size(); }
		logf("[frame] %.1f fps | per frame: %llu draws, %llu indirect, %llu dispatches, %llu passes | %zu buffers, %zu textures, %zu pipelines",
			frames * 1000.0 / dt, static_cast<ull>(s_draws / frames), static_cast<ull>(s_ind / frames), static_cast<ull>(s_disp / frames), static_cast<ull>(s_pass / frames), nb, nt, np);
		std::lock_guard<std::mutex> lock(g_ui_m);
		g_ui_draws = static_cast<uint32_t>(s_draws / frames); g_ui_indirect = static_cast<uint32_t>(s_ind / frames); g_ui_dispatch = static_cast<uint32_t>(s_disp / frames);
		g_ui_passes_n = static_cast<uint32_t>(s_pass / frames); g_ui_fps = frames * 1000.0f / dt;
		frames = 0; s_draws = s_ind = s_disp = s_pass = 0; last = now;
	}
}

// ---- keys and window ---------------------------------------------------------------------------------------
static void ask_trace()
{
	if (!cfg.draw_hooks) { logf("[trace] \"Follow draws\" is off."); return; }
	int idle = T_IDLE; g_trace.compare_exchange_strong(idle, T_ARMED);
}
static void ask_scan() { int idle = S_IDLE; g_scan.compare_exchange_strong(idle, S_ARMED); }

static void on_keys(effect_runtime *rt)
{
	if (rt->is_key_pressed(cfg.key_fx)) { g_fx_on = !g_fx_on; logf("[key] Effects %s.", g_fx_on ? "on" : "off"); }
	if (rt->is_key_pressed(cfg.key_view)) cfg.debug_view = (cfg.debug_view + 1) % 10;
	if (rt->is_key_pressed(cfg.key_trace)) ask_trace();
	if (rt->is_key_pressed(cfg.key_scan)) ask_scan();
}
static void draw_window(effect_runtime *)
{
	const ImVec4 green(0.45f, 0.9f, 0.5f, 1), yellow(1, 0.8f, 0.3f, 1);
	std::lock_guard<std::mutex> lock(g_ui_m);
	ImGui::SeparatorText("Status");
	ImGui::TextDisabled("%s", g_ui_device.c_str());
	if (!g_ui_rt.empty()) ImGui::TextWrapped("%s", g_ui_rt.c_str());
	if (!g_ui_rtest.empty()) ImGui::TextWrapped("Ray test: %s.", g_ui_rtest.c_str());
	ImGui::TextDisabled("%ux%u, %.0f fps. Per frame: %u draws, %u indirect, %u dispatches, %u passes.", g_bb_w.load(), g_bb_h.load(), g_ui_fps, g_ui_draws, g_ui_indirect, g_ui_dispatch, g_ui_passes_n);
	ImGui::TextWrapped("Scene: %s", !cfg.scene ? "off" : g_ui_scene.empty() ? "nothing yet" : g_ui_scene.c_str());
	if (!g_fx_on) ImGui::TextColored(yellow, "The effects are switched off with the key.");
	ImGui::TextDisabled("%s", g_ui_mods.c_str());
	const int t = g_trace, s = g_scan;
	if (t != T_IDLE) ImGui::TextColored(yellow, "Frame trace: running");
	else if (g_ui_verdict.empty()) ImGui::TextDisabled("Frame trace: not done yet");
	else ImGui::TextColored(green, "Frame trace: done");
	if (s != S_IDLE) ImGui::TextColored(yellow, "Camera scan: running. Keep still.");
	else if (g_ui_camera.empty()) ImGui::TextDisabled("Camera scan: not done yet");
	else ImGui::TextColored(green, "Camera scan: finished");
	if (g_needs_restart) ImGui::TextColored(yellow, "A changed setting takes effect at the next start of the game.");

	if (ImGui::Button("Trace a frame")) ask_trace();
	ImGui::SetItemTooltip("Writes every pass and draw of a frame to claudetracingnms_dump. A short hitch.");
	ImGui::SameLine();
	if (ImGui::Button("Look for the camera")) ask_scan();
	ImGui::SetItemTooltip("Stand still with the mouse untouched.");
	ImGui::SameLine();
	if (ImGui::Button("Default settings")) settings_reset();

	if (!g_ui_verdict.empty())
	{
		ImGui::SeparatorText("What the trace found");
		for (const std::string &l : g_ui_verdict) ImGui::TextWrapped("%s", l.c_str());
		if (ImGui::TreeNode("Passes")) { for (const std::string &l : g_ui_passes) ImGui::TextWrapped("%s", l.c_str()); ImGui::TreePop(); }
	}
	if (!g_ui_camera.empty())
	{
		ImGui::SeparatorText("What the camera scan found");
		for (const std::string &l : g_ui_camera) ImGui::TextWrapped("%s", l.c_str());
	}
	ImGui::SeparatorText("Settings");
	settings_draw();
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	using reshade::addon_event;
	if (reason == DLL_PROCESS_ATTACH)
	{
		if (!reshade::register_addon(module)) return FALSE;
		wchar_t path[MAX_PATH] = {};
		GetModuleFileNameW(module, path, MAX_PATH);
		g_dir = path; g_dir.resize(g_dir.find_last_of(L"\\/") + 1);
		settings_load();
		g_log = _wfsopen((g_dir + L"claudetracingnms.log").c_str(), L"w", _SH_DENYWR);
		logf("Claude Tracing 0.8 for No Man's Sky. Hooks: draws %d, descriptor sets %d, readable constants %d, shader dump %d.", cfg.draw_hooks, cfg.descriptor_hooks, cfg.readable_constants, cfg.dump_shaders);
		list_mods();
		rt_hook_install();

		reshade::register_event<addon_event::init_device>(on_init_device);
		reshade::register_event<addon_event::destroy_device>(on_destroy_device);
		reshade::register_event<addon_event::init_swapchain>(on_init_swapchain);
		reshade::register_event<addon_event::present>(on_present);
		reshade::register_event<addon_event::reshade_present>(on_keys);
		reshade::register_event<addon_event::create_resource>(on_create_resource);
		reshade::register_event<addon_event::init_resource>(on_init_resource);
		reshade::register_event<addon_event::destroy_resource>(on_destroy_resource);
		reshade::register_event<addon_event::init_resource_view>(on_init_view);
		reshade::register_event<addon_event::destroy_resource_view>(on_destroy_view);
		reshade::register_event<addon_event::init_pipeline>(on_init_pipeline);
		reshade::register_event<addon_event::destroy_pipeline>(on_destroy_pipeline);
		reshade::register_event<addon_event::build_acceleration_structure>(on_build_as);
		if (cfg.draw_hooks)
		{
			reshade::register_event<addon_event::init_command_list>(on_init_cl);
			reshade::register_event<addon_event::destroy_command_list>(on_destroy_cl);
			reshade::register_event<addon_event::reset_command_list>(on_reset_cl);
			reshade::register_event<addon_event::execute_command_list>(on_execute);
			reshade::register_event<addon_event::execute_secondary_command_list>(on_execute_secondary);
			reshade::register_event<addon_event::begin_render_pass>(on_begin_pass);
			reshade::register_event<addon_event::end_render_pass>(on_end_pass);
			reshade::register_event<addon_event::bind_pipeline>(on_bind_pipeline);
			reshade::register_event<addon_event::bind_index_buffer>(on_bind_ib);
			reshade::register_event<addon_event::bind_vertex_buffers>(on_bind_vbs);
			reshade::register_event<addon_event::bind_descriptor_tables>(on_bind_sets);
			reshade::register_event<addon_event::push_constants>(on_push_constants);
			reshade::register_event<addon_event::draw>(on_draw);
			reshade::register_event<addon_event::draw_indexed>(on_draw_indexed);
			reshade::register_event<addon_event::dispatch>(on_dispatch);
			reshade::register_event<addon_event::dispatch_mesh>(on_dispatch_mesh);
			reshade::register_event<addon_event::draw_or_dispatch_indirect>(on_indirect);
			reshade::register_event<addon_event::barrier>(on_barrier);
			reshade::register_event<addon_event::copy_texture_region>(on_copy_texture);
			reshade::register_event<addon_event::copy_buffer_region>(on_copy_buffer);
		}
		if (cfg.draw_hooks && cfg.descriptor_hooks && cfg.readable_constants && cfg.enable_rt)
		{
			reshade::register_event<addon_event::init_command_list>(s_init_cl);
			reshade::register_event<addon_event::destroy_swapchain>(s_destroy_swapchain);
			reshade::register_event<addon_event::destroy_command_list>(s_destroy_cl);
			reshade::register_event<addon_event::reset_command_list>(s_reset_cl);
			reshade::register_event<addon_event::execute_command_list>(s_execute);
			reshade::register_event<addon_event::execute_secondary_command_list>(s_execute_secondary);
			reshade::register_event<addon_event::init_pipeline>(s_init_pipeline);
			reshade::register_event<addon_event::destroy_pipeline>(s_destroy_pipeline);
			reshade::register_event<addon_event::begin_render_pass>(s_begin_pass);
			reshade::register_event<addon_event::end_render_pass>(s_end_pass);
			reshade::register_event<addon_event::bind_pipeline>(s_bind_pipeline);
			reshade::register_event<addon_event::bind_index_buffer>(s_bind_ib);
			reshade::register_event<addon_event::bind_vertex_buffers>(s_bind_vbs);
			reshade::register_event<addon_event::bind_descriptor_tables>(s_bind_sets);
			reshade::register_event<addon_event::draw>(s_draw);
			reshade::register_event<addon_event::draw_indexed>(s_draw_indexed);
			reshade::register_event<addon_event::draw_or_dispatch_indirect>(s_indirect);
			reshade::register_event<addon_event::barrier>(s_barrier);
			reshade::register_event<addon_event::copy_buffer_region>(s_copy_buffer);
		}
		if (cfg.descriptor_hooks)
		{
			reshade::register_event<addon_event::update_descriptor_tables>(on_update_descriptors);
			reshade::register_event<addon_event::copy_descriptor_tables>(on_copy_descriptors);
		}
#ifdef TEST_WINDOW
		reshade::register_overlay("OSD", draw_window);   // always visible, for a screenshot in the test
#endif
		reshade::register_overlay("Claude Tracing", draw_window);
	}
	else if (reason == DLL_PROCESS_DETACH)
	{
		rt_hook_remove();
		reshade::unregister_addon(module);
		if (g_log) fclose(g_log);
		g_log = nullptr;
	}
	return TRUE;
}
