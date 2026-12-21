// FC6 RTGI: research for putting moving entities (characters, animals, vehicles, the player) into FC6's own
// ray tracing scene. Logging only: nothing here changes what FC6 renders.
//
//   [rtpipe]  every ray tracing state object FC6 creates: its sub-objects, payload size, shader groups; the
//             DXIL of its shaders goes to fc6_rtgi_dump\rt\<hash>.dxil (disassemble with dxc -dumpbin) to read
//             FC6's TraceRay masks and flags and what its hit shaders fetch per instance
//   [skin]    graphics pipelines whose vertex input has BLENDINDICES / BLENDWEIGHT (skinned: characters, animals),
//             and per 5 s how many draws use them in the G-buffer pass, in depth-only passes (shadow maps: is a
//             player body drawn there?) and elsewhere
//   [rtbind]  for the first dispatches of each ray tracing pipeline: how the TLAS reaches it (root SRV or a
//             descriptor table slot), the root parameters, and the shader tables (hit group count and stride)
//   [asdesc]  acceleration-structure descriptors FC6 writes (heap slot -> TLAS address)
//   [tlasbuf] the main TLAS build: flags, mode, where its instance buffer lives (heap type), and if FC6 writes
//             the instances from the CPU, their masks, flags, hit group offsets and IDs

#include <map>
#include <memory>
#include <set>

static std::wstring g_dir_research;   // set at registration (the game's bin folder)

// ---- ray tracing pipelines ------------------------------------------------------------------------------------
static std::mutex g_rs_mutex;
static std::set<uint64_t> g_rs_dumped;
static uint32_t g_rs_pipes = 0;

static uint64_t rs_hash(const void *p, size_t n)
{
	uint64_t h = 1469598103934665603ull;
	const uint8_t *b = static_cast<const uint8_t *>(p);
	for (size_t i = 0; i < n; ++i) { h ^= b[i]; h *= 1099511628211ull; }
	return h;
}

static const char *rs_subname(pipeline_subobject_type t)
{
	switch (t)
	{
	case pipeline_subobject_type::raygen_shader: return "raygen";
	case pipeline_subobject_type::any_hit_shader: return "anyhit";
	case pipeline_subobject_type::closest_hit_shader: return "closesthit";
	case pipeline_subobject_type::miss_shader: return "miss";
	case pipeline_subobject_type::intersection_shader: return "intersection";
	case pipeline_subobject_type::callable_shader: return "callable";
	default: return nullptr;
	}
}

// skinned graphics pipelines (by vertex input semantics), and how many graphics pipelines have an input layout
static std::shared_mutex g_skin_mutex;
static std::unordered_map<uint64_t, uint64_t> g_skin_pipes;   // pipeline -> vertex shader hash
static std::atomic<uint32_t> g_gfx_with_layout{ 0 }, g_gfx_without_layout{ 0 }, g_skin_logged{ 0 };

static void research_on_init_pipeline(device *, pipeline_layout, uint32_t count, const pipeline_subobject *subs, pipeline p)
{
	bool rt = false, gfx = false, skinned = false, has_layout = false;
	uint64_t vs_hash = 0;
	std::string sems;
	for (uint32_t i = 0; i < count; ++i)
	{
		const pipeline_subobject &s = subs[i];
		if (rs_subname(s.type) || s.type == pipeline_subobject_type::shader_groups || s.type == pipeline_subobject_type::libraries) rt = true;
		if (s.type == pipeline_subobject_type::vertex_shader && s.data && s.count)
		{
			gfx = true;
			const auto *d = static_cast<const shader_desc *>(s.data);
			if (d->code && d->code_size) vs_hash = rs_hash(d->code, d->code_size);
		}
		if (s.type == pipeline_subobject_type::input_layout && s.data && s.count)
		{
			has_layout = true;
			const auto *e = static_cast<const input_element *>(s.data);
			for (uint32_t k = 0; k < s.count; ++k)
			{
				if (!e[k].semantic) continue;
				if (_strnicmp(e[k].semantic, "BLENDINDICES", 12) == 0 || _strnicmp(e[k].semantic, "BLENDWEIGHT", 11) == 0) skinned = true;
				if (sems.size() < 200) { sems += e[k].semantic; sems += std::to_string(e[k].semantic_index); sems += ' '; }
			}
		}
	}
	if (gfx)
	{
		(has_layout ? g_gfx_with_layout : g_gfx_without_layout).fetch_add(1);
		if (skinned)
		{
			{ std::unique_lock<std::shared_mutex> lock(g_skin_mutex); g_skin_pipes[p.handle] = vs_hash; }
			if (g_skin_logged.fetch_add(1) < 6)
				logf("[skin] Skinned pipeline %llx (vs %016llx): %s", static_cast<unsigned long long>(p.handle), static_cast<unsigned long long>(vs_hash), sems.c_str());
		}
	}
	if (!rt) return;

	std::lock_guard<std::mutex> lock(g_rs_mutex);
	const uint32_t idx = g_rs_pipes++;
	std::string line;
	char b[160];
	for (uint32_t i = 0; i < count; ++i)
	{
		const pipeline_subobject &s = subs[i];
		if (const char *nm = rs_subname(s.type))
		{
			snprintf(b, sizeof(b), "%s x%u ", nm, s.count); line += b;
			const auto *d = static_cast<const shader_desc *>(s.data);
			for (uint32_t k = 0; d && k < s.count; ++k)
			{
				if (!d[k].code || !d[k].code_size) continue;
				const uint64_t h = rs_hash(d[k].code, d[k].code_size);
				if (!g_rs_dumped.insert(h).second) continue;
				CreateDirectoryW((g_dir_research + L"fc6_rtgi_dump").c_str(), nullptr);
				CreateDirectoryW((g_dir_research + L"fc6_rtgi_dump\\rt").c_str(), nullptr);
				wchar_t name[96]; swprintf(name, 96, L"fc6_rtgi_dump\\rt\\%016llx.dxil", static_cast<unsigned long long>(h));
				if (FILE *f = _wfopen((g_dir_research + name).c_str(), L"wb")) { fwrite(d[k].code, 1, d[k].code_size, f); fclose(f); }
				snprintf(b, sizeof(b), "[%s %016llx %zu B] ", d[k].entry_point ? d[k].entry_point : "-", static_cast<unsigned long long>(h), d[k].code_size);
				line += b;
			}
		}
		else if (s.type == pipeline_subobject_type::shader_groups && s.data)
		{
			const auto *g = static_cast<const shader_group *>(s.data);
			uint32_t n[5] = {};
			for (uint32_t k = 0; k < s.count; ++k) { const uint32_t t = static_cast<uint32_t>(g[k].type); if (t < 5) ++n[t]; }
			snprintf(b, sizeof(b), "groups %u (raygen %u, miss %u, hit %u, aabb hit %u, callable %u) ", s.count, n[0], n[1], n[2], n[3], n[4]);
			line += b;
		}
		else if (s.type == pipeline_subobject_type::libraries) { snprintf(b, sizeof(b), "libraries x%u ", s.count); line += b; }
		else if (s.type == pipeline_subobject_type::max_payload_size && s.data) { snprintf(b, sizeof(b), "payload %u B ", *static_cast<const uint32_t *>(s.data)); line += b; }
		else if (s.type == pipeline_subobject_type::max_attribute_size && s.data) { snprintf(b, sizeof(b), "attributes %u B ", *static_cast<const uint32_t *>(s.data)); line += b; }
		else if (s.type == pipeline_subobject_type::max_recursion_depth && s.data) { snprintf(b, sizeof(b), "recursion %u ", *static_cast<const uint32_t *>(s.data)); line += b; }
	}
	logf("[rtpipe] #%u pipeline %llx: %s", idx, static_cast<unsigned long long>(p.handle), line.c_str());
}

// ---- skinned draws per pass type --------------------------------------------------------------------------------
struct research_cl { uint32_t rt_count = 0; bool dsv = false, skinned = false; uint64_t gfx = 0; };
static std::mutex g_rcl_mutex;
static std::unordered_map<uint64_t, std::unique_ptr<research_cl>> g_rcl;
static thread_local uint64_t tl_rcl_key = 0;
static thread_local research_cl *tl_rcl = nullptr;

static research_cl *rcl(command_list *cl)
{
	const uint64_t k = reinterpret_cast<uint64_t>(cl);
	if (tl_rcl_key == k && tl_rcl) return tl_rcl;
	std::lock_guard<std::mutex> lock(g_rcl_mutex);
	auto &p = g_rcl[k];
	if (!p) p = std::make_unique<research_cl>();
	tl_rcl_key = k; tl_rcl = p.get();
	return tl_rcl;
}

// [0] G-buffer pass (4 targets + depth), [1] depth only (shadow maps, depth prepass), [2] anything else
static std::atomic<uint32_t> g_skin_draws[3], g_skin_tris[3], g_all_draws[3];
static std::mutex g_skin_set_mutex;
static std::set<uint64_t> g_skin_vs_seen[3];

static void research_on_bind_rts(command_list *cl, uint32_t count, const resource_view *, resource_view dsv)
{
	research_cl *s = rcl(cl);
	s->rt_count = count; s->dsv = dsv.handle != 0;
}

static void research_on_bind_pipeline(command_list *cl, pipeline_stage stages, pipeline p)
{
	const uint32_t st = static_cast<uint32_t>(stages);
	if (!(st & static_cast<uint32_t>(pipeline_stage::vertex_shader)) && stages != pipeline_stage::all) return;
	research_cl *s = rcl(cl);
	s->gfx = p.handle;
	std::shared_lock<std::shared_mutex> lock(g_skin_mutex);
	s->skinned = g_skin_pipes.count(p.handle) != 0;
}

static int research_pass(const research_cl *s) { return s->rt_count == 4 && s->dsv ? 0 : (s->rt_count == 0 && s->dsv) ? 1 : 2; }

static bool research_on_draw_indexed(command_list *cl, uint32_t n, uint32_t instances, uint32_t, int32_t, uint32_t)
{
	research_cl *s = rcl(cl);
	const int k = research_pass(s);
	g_all_draws[k].fetch_add(1, std::memory_order_relaxed);
	if (!s->skinned) return false;
	g_skin_draws[k].fetch_add(1, std::memory_order_relaxed);
	g_skin_tris[k].fetch_add(n / 3 * (instances ? instances : 1), std::memory_order_relaxed);
	uint64_t vs = 0;
	{ std::shared_lock<std::shared_mutex> lock(g_skin_mutex); auto it = g_skin_pipes.find(s->gfx); if (it != g_skin_pipes.end()) vs = it->second; }
	std::lock_guard<std::mutex> lock(g_skin_set_mutex);
	if (g_skin_vs_seen[k].size() < 256) g_skin_vs_seen[k].insert(vs);
	return false;
}

// ---- acceleration-structure descriptors ------------------------------------------------------------------------
static std::mutex g_asd_mutex;
static std::unordered_map<uint64_t, uint64_t> g_asd;   // (heap << 0) ^ slot key -> TLAS address
static std::set<uint64_t> g_asd_heaps;
static uint32_t g_asd_logged = 0;
static uint64_t asd_key(uint64_t heap, uint32_t slot) { return heap * 0x9E3779B97F4A7C15ull ^ slot; }

static bool research_on_update_tables(device *dev, uint32_t count, const descriptor_table_update *updates)
{
	for (uint32_t i = 0; i < count; ++i)
	{
		const descriptor_table_update &u = updates[i];
		if (u.type != descriptor_type::acceleration_structure || u.table.handle == 0 || !u.descriptors) continue;
		descriptor_heap heap = { 0 }; uint32_t off = 0;
		dev->get_descriptor_heap_offset(u.table, u.binding, 0, &heap, &off);
		const auto *v = static_cast<const resource_view *>(u.descriptors);
		std::lock_guard<std::mutex> lock(g_asd_mutex);
		g_asd_heaps.insert(heap.handle);
		for (uint32_t k = 0; k < u.count; ++k)
		{
			g_asd[asd_key(heap.handle, off + k)] = v[k].handle;
			if (g_asd_logged < 12)
			{
				++g_asd_logged;
				const bool shader_visible = reinterpret_cast<ID3D12DescriptorHeap *>(heap.handle)->GetDesc().Flags & D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
				logf("[asdesc] AS descriptor: heap %llx (%s) slot %u -> %llx", static_cast<unsigned long long>(heap.handle),
					shader_visible ? "shader-visible" : "CPU only", off + k, static_cast<unsigned long long>(v[k].handle));
			}
		}
	}
	return false;
}

static bool research_on_copy_tables(device *dev, uint32_t count, const descriptor_table_copy *copies)
{
	{
		std::lock_guard<std::mutex> lock(g_asd_mutex);
		if (g_asd_heaps.empty()) return false;
	}
	for (uint32_t i = 0; i < count; ++i)
	{
		const descriptor_table_copy &c = copies[i];
		descriptor_heap sh = { 0 }, dh = { 0 }; uint32_t so = 0, dof = 0;
		dev->get_descriptor_heap_offset(c.source_table, c.source_binding, 0, &sh, &so);
		std::lock_guard<std::mutex> lock(g_asd_mutex);
		if (!g_asd_heaps.count(sh.handle)) continue;
		dev->get_descriptor_heap_offset(c.dest_table, c.dest_binding, 0, &dh, &dof);
		for (uint32_t k = 0; k < c.count && k < 4096; ++k)
		{
			auto it = g_asd.find(asd_key(sh.handle, so + k));
			if (it == g_asd.end()) continue;
			g_asd[asd_key(dh.handle, dof + k)] = it->second;
			g_asd_heaps.insert(dh.handle);
			if (g_asd_logged < 24)
			{
				++g_asd_logged;
				logf("[asdesc] AS descriptor copied: heap %llx slot %u -> heap %llx slot %u (%llx)", static_cast<unsigned long long>(sh.handle), so + k,
					static_cast<unsigned long long>(dh.handle), dof + k, static_cast<unsigned long long>(it->second));
			}
		}
	}
	return false;
}

// ---- how FC6's ray dispatches get their TLAS ------------------------------------------------------------------
static std::mutex g_rb_mutex;
static std::unordered_map<uint64_t, uint32_t> g_rb_logged;   // ray tracing pipeline -> dispatches logged

static const char *tlas_kind(uint64_t va)
{
	if (!va) return "none";
	std::lock_guard<std::mutex> lock(g_mutex);
	for (const auto &b : g_builds) if (b.tlas_va == va) return "main TLAS";
	if (g_small.count(va)) return "small TLAS";
	if (g_tlas_seen.count(va)) return "a main TLAS (older)";
	return "unknown";
}

static bool research_on_dispatch_rays(command_list *cl, resource rg, uint64_t rg_off, uint64_t rg_size, resource ms, uint64_t ms_off, uint64_t ms_size, uint64_t ms_stride,
	resource hg, uint64_t hg_off, uint64_t hg_size, uint64_t hg_stride, resource, uint64_t, uint64_t, uint64_t cs_stride, uint32_t w, uint32_t h, uint32_t)
{
	taa_cl *s = taa_state(cl);
	if (!s) return false;
	{
		std::lock_guard<std::mutex> lock(g_rb_mutex);
		uint32_t &n = g_rb_logged[s->last_rt];
		if (n >= 2 || g_rb_logged.size() > 8) return false;
		++n;
	}
	device *dev = cl->get_device();
	logf("[rtbind] DispatchRays %ux%u, pipeline %llx: raygen table %llx+%llu (%llu B), miss %llu B / stride %llu, hit groups %llu B / stride %llu (= %llu records), callable stride %llu",
		w, h, static_cast<unsigned long long>(s->last_rt), static_cast<unsigned long long>(rg.handle), static_cast<unsigned long long>(rg_off),
		static_cast<unsigned long long>(rg_size), static_cast<unsigned long long>(ms_size), static_cast<unsigned long long>(ms_stride),
		static_cast<unsigned long long>(hg_size), static_cast<unsigned long long>(hg_stride),
		static_cast<unsigned long long>(hg_stride ? hg_size / hg_stride : 0), static_cast<unsigned long long>(cs_stride));
	(void)ms; (void)ms_off; (void)hg; (void)hg_off;
	logf("[rtbind]   last root-SRV acceleration structure in this list: %llx (%s)", static_cast<unsigned long long>(s->tlas_va), tlas_kind(s->tlas_va));
	layout_info li;
	{
		std::shared_lock<std::shared_mutex> lock(g_pipe_mutex);
		auto it = g_layouts.find(s->layout[1]);
		if (it != g_layouts.end()) li = it->second;
	}
	for (uint32_t i = 0; i < 16; ++i)
	{
		char b[400]; int o = snprintf(b, sizeof(b), "[rtbind]   root %u: ", i);
		bool any = false;
		if (s->rd_type[1][i])
		{
			any = true;
			const uint64_t va = s->rd_va[1][i];
			o += snprintf(b + o, sizeof(b) - o, "root %s va=%llx%s%s ", s->rd_type[1][i] == 1 ? "CBV" : s->rd_type[1][i] == 2 ? "SRV" : "UAV",
				static_cast<unsigned long long>(va), s->rd_type[1][i] == 2 ? " -> " : "", s->rd_type[1][i] == 2 ? tlas_kind(va) : "");
		}
		if (s->pc_mask[1][i]) { any = true; o += snprintf(b + o, sizeof(b) - o, "constants mask %llx ", static_cast<unsigned long long>(s->pc_mask[1][i])); }
		if (s->tables[1][i])
		{
			any = true;
			descriptor_heap heap = { 0 }; uint32_t off = 0;
			dev->get_descriptor_heap_offset(descriptor_table{ s->tables[1][i] }, 0, 0, &heap, &off);
			o += snprintf(b + o, sizeof(b) - o, "table heap %llx slot %u", static_cast<unsigned long long>(heap.handle), off);
			if (i < li.params.size())
				for (const layout_range &r : li.params[i])
				{
					o += snprintf(b + o, sizeof(b) - o, " [%c%u..%u space %u @%u", r.kind == 0 ? 't' : r.kind == 1 ? 'u' : 'x', r.reg, r.reg + (r.count ? r.count - 1 : 0), r.space, r.offset);
					// any AS descriptor in that range?
					std::lock_guard<std::mutex> lock(g_asd_mutex);
					for (uint32_t k = 0; k < r.count && k < 64; ++k)
					{
						auto it = g_asd.find(asd_key(heap.handle, off + r.offset + k));
						if (it != g_asd.end() && o < 360) o += snprintf(b + o, sizeof(b) - o, " AS@%u=%llx(%s)", r.reg + k, static_cast<unsigned long long>(it->second), tlas_kind(it->second));
					}
					o += snprintf(b + o, sizeof(b) - o, "]");
					if (o > 360) break;
				}
		}
		if (any) logf("%s", b);
	}
	return false;
}

// ---- the main TLAS build ------------------------------------------------------------------------------------
static uint32_t g_tb_logged = 0;
static uint64_t g_tb_last_frame = 0;

static bool research_on_build_as(command_list *cl, acceleration_structure_type type, acceleration_structure_build_flags flags,
	uint32_t input_count, const acceleration_structure_build_input *inputs, resource scratch, uint64_t scratch_off,
	resource_view src, resource_view dest, acceleration_structure_build_mode mode)
{
	if (type != acceleration_structure_type::top_level || input_count != 1 || inputs[0].type != acceleration_structure_build_input_type::instances) return false;
	const auto &ins = inputs[0].instances;
	if (ins.count < 1000) return false;
	if (g_tb_logged >= 3 && g_frame < g_tb_last_frame + 1800) return false;   // the first three, then every ~30 s
	++g_tb_logged; g_tb_last_frame = g_frame;
	auto *ib = reinterpret_cast<ID3D12Resource *>(ins.buffer.handle);
	D3D12_HEAP_PROPERTIES hp = {}; D3D12_HEAP_FLAGS hf = {};
	uint64_t ib_size = 0;
	if (ib) { ib->GetHeapProperties(&hp, &hf); ib_size = ib->GetDesc().Width; }
	const char *heap = !ib ? "(raw address)" : hp.Type == D3D12_HEAP_TYPE_UPLOAD ? "upload" : hp.Type == D3D12_HEAP_TYPE_DEFAULT ? "default" :
		hp.Type == D3D12_HEAP_TYPE_READBACK ? "readback" : hp.Type == D3D12_HEAP_TYPE_CUSTOM ? "custom" : "?";
	logf("[tlasbuf] Main TLAS build: %u instances, flags %x, mode %u, dest %llx, src %llx, instance buffer %s heap (%llu B, offset %llu), scratch %llx+%llu, list %llx",
		ins.count, static_cast<unsigned>(flags), static_cast<unsigned>(mode), static_cast<unsigned long long>(dest.handle), static_cast<unsigned long long>(src.handle),
		heap, static_cast<unsigned long long>(ib_size), static_cast<unsigned long long>(ins.offset),
		static_cast<unsigned long long>(scratch.handle), static_cast<unsigned long long>(scratch_off), static_cast<unsigned long long>(reinterpret_cast<uint64_t>(cl)));
	// the instances, if FC6 writes them through a mapped upload buffer
	if (!ib) return false;
	const uint8_t *ptr = nullptr; uint64_t size = 0;
	{
		std::lock_guard<std::mutex> lock(g_map_mutex);
		auto it = g_regions.find(ins.buffer.handle);
		if (it != g_regions.end()) { ptr = it->second.ptr; size = it->second.size; }
	}
	if (!ptr) { logf("[tlasbuf]   instance buffer not mapped by FC6 (GPU-written or mapped elsewhere): instances not read."); return false; }
	if (ins.offset + uint64_t(ins.count) * 64 > size) { logf("[tlasbuf]   instance range past the mapped size."); return false; }
	std::map<uint32_t, uint32_t> masks, iflags;
	uint32_t max_id = 0, max_hg = 0, zero_blas = 0;
	std::set<uint32_t> hgs;
	for (uint32_t i = 0; i < ins.count; ++i)
	{
		const auto *d = reinterpret_cast<const D3D12_RAYTRACING_INSTANCE_DESC *>(ptr + ins.offset + uint64_t(i) * 64);
		++masks[d->InstanceMask]; ++iflags[d->Flags];
		max_id = std::max<uint32_t>(max_id, d->InstanceID);
		max_hg = std::max<uint32_t>(max_hg, d->InstanceContributionToHitGroupIndex);
		if (hgs.size() < 100000) hgs.insert(d->InstanceContributionToHitGroupIndex);
		if (!d->AccelerationStructure) ++zero_blas;
	}
	std::string m, f; char b[48];
	for (auto &kv : masks) { snprintf(b, sizeof(b), "%02x:%u ", kv.first, kv.second); m += b; }
	for (auto &kv : iflags) { snprintf(b, sizeof(b), "%x:%u ", kv.first, kv.second); f += b; }
	logf("[tlasbuf]   masks %s| flags %s| InstanceID max %u | hit group offsets: %zu distinct, max %u | null BLAS %u",
		m.c_str(), f.c_str(), max_id, hgs.size(), max_hg, zero_blas);
	return false;
}

// ---- report -----------------------------------------------------------------------------------------------------
static uint64_t g_research_last = 0;

static void research_report(uint64_t frame)
{
	if (frame < g_research_last + 300) return;
	const uint64_t frames = g_research_last ? frame - g_research_last : 300;
	g_research_last = frame;
	uint32_t d[3], t[3], a[3];
	for (int k = 0; k < 3; ++k) { d[k] = g_skin_draws[k].exchange(0); t[k] = g_skin_tris[k].exchange(0); a[k] = g_all_draws[k].exchange(0); }
	size_t vs[3];
	{
		std::lock_guard<std::mutex> lock(g_skin_set_mutex);
		for (int k = 0; k < 3; ++k) { vs[k] = g_skin_vs_seen[k].size(); g_skin_vs_seen[k].clear(); }
	}
	const double f = static_cast<double>(frames);
	logf("[skin] per frame: skinned draws G-buffer %.1f (%.0f tris, %zu vertex shaders), depth-only %.1f (%.0f tris, %zu vs), other %.1f | all indexed draws: G-buffer %.0f, depth-only %.0f, other %.0f | skinned pipelines %zu; graphics pipelines with input layout %u, without %u",
		d[0] / f, t[0] / f, vs[0], d[1] / f, t[1] / f, vs[1], d[2] / f, a[0] / f, a[1] / f, a[2] / f,
		[] { std::shared_lock<std::shared_mutex> l(g_skin_mutex); return g_skin_pipes.size(); }(), g_gfx_with_layout.load(), g_gfx_without_layout.load());
}

static void research_on_present(command_queue *, swapchain *, const rect *, const rect *, uint32_t, const rect *)
{
	uint64_t frame;
	{ std::lock_guard<std::mutex> lock(g_mutex); frame = g_frame; }
	research_report(frame);
}

// DumpShaders=1: every vertex and compute shader FC6 creates, once each, to fc6_rtgi_dump\\shaders\\<vs|cs>_<hash>.dxil.
// The hashes are the ones the F2 trace prints. No per-draw work: only pipeline creation gets slower.
static void dump_on_init_pipeline(device *, pipeline_layout, uint32_t count, const pipeline_subobject *subs, pipeline p)
{
	static std::set<uint64_t> seen;
	for (uint32_t i = 0; i < count; ++i)
	{
		const bool vs = subs[i].type == pipeline_subobject_type::vertex_shader, cs = subs[i].type == pipeline_subobject_type::compute_shader;
		if ((!vs && !cs) || !subs[i].data || !subs[i].count) continue;
		const auto *d = static_cast<const shader_desc *>(subs[i].data);
		if (!d->code || !d->code_size) continue;
		const uint64_t h = shader_hash(d->code, d->code_size);
		if (vs) { std::unique_lock<std::shared_mutex> lock(g_vs_mutex); g_vs_of[p.handle] = h; }
		{ std::lock_guard<std::mutex> lock(g_rs_mutex); if (!seen.insert(h).second) continue; }
		wchar_t name[96]; swprintf(name, 96, L"fc6_rtgi_dump\\shaders\\%ls_%016llx.dxil", vs ? L"vs" : L"cs", static_cast<unsigned long long>(h));
		if (FILE *f = _wfopen((g_dir_research + name).c_str(), L"wb")) { fwrite(d->code, 1, d->code_size, f); fclose(f); }
	}
}
static void dump_register(const std::wstring &dir)
{
	g_dir_research = dir;
	g_trace_draws = true;
	CreateDirectoryW((dir + L"fc6_rtgi_dump").c_str(), nullptr);
	CreateDirectoryW((dir + L"fc6_rtgi_dump\\shaders").c_str(), nullptr);
	reshade::register_event<reshade::addon_event::init_pipeline>(dump_on_init_pipeline);
}

static void research_register(const std::wstring &dir)
{
	g_dir_research = dir;
	reshade::register_event<reshade::addon_event::init_pipeline>(research_on_init_pipeline);
	reshade::register_event<reshade::addon_event::bind_render_targets_and_depth_stencil>(research_on_bind_rts);
	reshade::register_event<reshade::addon_event::bind_pipeline>(research_on_bind_pipeline);
	reshade::register_event<reshade::addon_event::draw_indexed>(research_on_draw_indexed);
	reshade::register_event<reshade::addon_event::update_descriptor_tables>(research_on_update_tables);
	reshade::register_event<reshade::addon_event::copy_descriptor_tables>(research_on_copy_tables);
	reshade::register_event<reshade::addon_event::dispatch_rays>(research_on_dispatch_rays);
	reshade::register_event<reshade::addon_event::build_acceleration_structure>(research_on_build_as);
	reshade::register_event<reshade::addon_event::present>(research_on_present);
}
