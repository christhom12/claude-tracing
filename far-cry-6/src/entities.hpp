// FC6 RTGI: a ray-tracing scene of everything FC6 leaves out of its own: people, animals, vehicles, held items and
// loose props that move. Included by rtgi_p1.cpp after post_taa.hpp (capture) and before rr.hpp (which traces it).
//
//   capture   FC6's G-buffer and shadow-map draws whose vertex shader is in entity_vs.h: buffers, offsets and the
//             descriptor table with the object's matrices. One small record per draw, no GPU work.
//   build     when FC6 submits the list our GI was recorded in, our own list goes first on the same queue: it
//             re-skins those draws (p1_skin.hlsl) into a triangle list, for this frame and the last, and builds two
//             BLASes (what the G-buffer shows; what only the shadow maps show: things off screen) and a TLAS.
//             Every draw of the frame has been recorded by then, and FC6's matrices are written.
//   player    FC6 draws no body for the player in first person. A posed one (walking with the camera) goes in as a
//             third BLAS, so the player's shadow and occlusion come from the RT cores like everyone else's.
//             Not while driving in third person: then a vehicle moves along with the camera, a few metres ahead.
//   which     skinned: always. Rigid: when FC6 drew it with last frame's matrix too (it does that for things that
//             move), from then on; vehicles, weapons and animals always. The rest is in FC6's own scene.
#pragma once
#include "entity_vs.h"
#include "p1_ent_head_cs.h"
#include "p1_ent_skin_cs.h"
#include "p1_ent_body_cs.h"
#include <array>
#include <unordered_map>
#include <unordered_set>

static constexpr UINT ENT_RING = 4, ENT_MAX_DRAWS = 2048, ENT_MAX_CORNERS = 4500000, ENT_HEAD = 32, ENT_EXTRA = 16 + 13 * 48;   // EXTRA: after the heads, the first-person scale and the player's bones (p1_skin.hlsl)
static constexpr UINT BODY_PARTS = 20, BODY_SIDES = 10, BODY_RINGS = 6, BODY_CORNERS = BODY_PARTS * BODY_SIDES * (BODY_RINGS - 1) * 6;

#include "avatar.hpp"

static constexpr UINT BODY_MAX = AV_MAX_CORNERS;   // corners of the player's body, stand-in or co-op meshes
struct ent_past   // what a ring slot's frame looked like, to read its draws' positions back
{
	std::vector<std::pair<uint64_t, uint8_t>> draws;   // mesh, entity_vs::mode (+64 = only in shadow maps)
	std::vector<uint32_t> counts;                      // their corners
	float cam[3], fwd[3], right[3], origin[3], dt; uint32_t shot = 0; bool ok = false;
};

struct ent_group   // sized together, replaced together when a frame needs more
{
	UINT cap = 0, cap_b = 0;                  // corners: all, and shadow-map-only ones
	ID3D12Resource *pos = nullptr, *hist = nullptr, *prev = nullptr, *blas_a = nullptr, *blas_b = nullptr, *tlas = nullptr, *scratch = nullptr, *blas_c = nullptr, *blas_d = nullptr;   // c = the player's body, d = what FC6 draws of them in first person
	// pos and hist take turns: the last frame's triangles are the next one's motion (FC6 gives most weapon shaders no old matrices)
	UINT64 scratch_b = 0, scratch_t = 0, scratch_c = 0, scratch_d = 0;      // offsets in scratch
	UINT cap_d = 0;
};

struct ent_state
{
	std::mutex m;                             // never held while taking rr.m or g_mutex
	ID3D12Device5 *dev = nullptr; bool dead = false;
	ID3D12RootSignature *rs = nullptr; ID3D12PipelineState *pso_head = nullptr, *pso_skin = nullptr, *pso_body = nullptr;
	ID3D12CommandAllocator *alloc[ENT_RING] = {}; ID3D12GraphicsCommandList4 *list = nullptr;
	ID3D12Fence *fence = nullptr; UINT64 fv = 0, slot_fv[ENT_RING] = {}; UINT slot = 0;
	ID3D12Resource *heads[2] = {}; UINT head_i = 0;                                  // this build's and the last one's
	struct hist_mesh { uint32_t first, n, out; }; std::unordered_map<uint64_t, hist_mesh> seen[2];   // the last build's draws by mesh: G-buffer, shadow maps
	ID3D12Resource *seen_pos = nullptr; uint64_t seen_at = 0, builds = 0, frame = 0; float seen_origin[3] = {};  // where they are, and when
	ID3D12Resource *inst = nullptr, *qread = nullptr; uint8_t *inst_ptr = nullptr; const uint64_t *qptr = nullptr;
	ID3D12QueryHeap *qh = nullptr; UINT64 qfreq = 0;
	ent_group g; std::vector<std::pair<uint64_t, IUnknown *>> graveyard;
	UINT want = 0;                            // corners the last frame needed
	std::vector<ent_draw> draws; uint64_t stamp = ~0ull;
	std::unordered_set<uint64_t> movable;     // meshes seen moving
	ID3D12Resource *headread = nullptr, *body = nullptr; const float *headptr = nullptr; float *bodyptr = nullptr;   // ring: draws' positions read back, the player's triangles
	ent_past past[ENT_RING]; std::unordered_map<uint64_t, std::array<float, 3>> rel;   // vehicles' places relative to the camera, last time
	float seen_cam[3] = {}; int along = 0, apart = 0; bool vehicle = false;            // driving in third person
	std::unordered_set<uint64_t> ghosts; int own = 0; bool real_body = false;          // the player's own draws: meshes only shadow maps have that are no body; frames with / without a whole body among them
	// What FC6 draws of the player in first person: arms (stretched, cut off at the shoulder), legs while they are in view, things in odd
	// places. It is on screen, but blocks no light: the body, which is all there all the time, does. grip: what is held, from the eyes (world axes).
	std::unordered_set<uint64_t> mine; float grip[3] = {}; uint64_t grip_at = 0; float hold = 0;
	// here: the camera is the player's eyes (else: cutscenes, menus, the map). A cut to another view ends it unless the player's draws are still there.
	bool here = false; int doubt = 0; uint32_t shot = 0, size = 0;
	av_live live; uint64_t live_at[5] = {}; float left_foot = 0; uint32_t bones_seen = 0;   // FC6's own animation, when its parts were last drawn
	float walk = 0, pace = 0, go[2] = {}, look = 0, clock = 0;                         // the legs: phase, smoothed speed (m/s) and direction; the view's pitch; seconds
	ID3D12Resource *av_buf = nullptr; std::shared_ptr<const av_body_mesh> av_is; UINT av_tri = 0, av_n = 0;   // the co-op body on the GPU: vertices, then triangles
	av_xf av_was[AV_PARTS]; float av_origin[3] = {}; uint64_t av_at = 0;               // its last pose in the scene
	struct near_draw { float r[3], dist, k, lo, hi; uint32_t cut; uint8_t mode; uint64_t key; }; std::vector<near_draw> nearest; float focal_k = 1;
	// 5 s report
	uint32_t n = 0, n_none = 0, n_busy = 0, n_fail = 0, n_fmt = 0, n_over = 0; uint64_t c_gbuf = 0, c_shadow = 0, c_rigid = 0, c_corners = 0; double ms = 0; uint32_t n_ms = 0;
	bool logged = false;
};
static ent_state ent;
static std::atomic<bool> g_ent_here{ false };   // ent.here, for the GI's constants

static ID3D12Resource *ent_buffer(UINT64 size, D3D12_HEAP_TYPE heap, D3D12_RESOURCE_STATES st, bool uav)
{
	D3D12_HEAP_PROPERTIES hp = {}; hp.Type = heap;
	D3D12_RESOURCE_DESC d = {};
	d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = std::max<UINT64>(size, 256); d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1;
	d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR; d.Flags = uav ? D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS : D3D12_RESOURCE_FLAG_NONE;
	ID3D12Resource *r = nullptr;
	return SUCCEEDED(ent.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, st, nullptr, IID_PPV_ARGS(&r))) ? r : nullptr;
}

static D3D12_RAYTRACING_GEOMETRY_DESC ent_geometry(D3D12_GPU_VIRTUAL_ADDRESS va, UINT corners)
{
	D3D12_RAYTRACING_GEOMETRY_DESC g = {};
	g.Type = D3D12_RAYTRACING_GEOMETRY_TYPE_TRIANGLES; g.Flags = D3D12_RAYTRACING_GEOMETRY_FLAG_OPAQUE;
	g.Triangles.VertexFormat = DXGI_FORMAT_R32G32B32_FLOAT; g.Triangles.VertexCount = corners;
	g.Triangles.VertexBuffer = { va, 12 };
	return g;
}
static constexpr D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAGS ENT_BUILD = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_BUILD_FLAG_PREFER_FAST_BUILD;

static void ent_retire(uint64_t frame)
{
	for (ID3D12Resource *r : { ent.g.pos, ent.g.hist, ent.g.prev, ent.g.blas_a, ent.g.blas_b, ent.g.blas_c, ent.g.blas_d, ent.g.tlas, ent.g.scratch })
		if (r) ent.graveyard.push_back({ frame, r });
	ent.g = {}; ent.seen_pos = nullptr;
}

static bool ent_make_group(UINT corners, uint64_t frame)
{
	ent_retire(frame);
	ent_group &g = ent.g;
	corners = std::min(corners, ENT_MAX_CORNERS) / 3 * 3;
	const UINT cb = corners / 2 / 3 * 3, cd = std::min(corners, 300000u);
	UINT64 size[5] = {}, scr[5] = {};
	for (int i = 0; i < 5; ++i)
	{
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_INPUTS in = {};
		const auto geo = ent_geometry(0, i == 4 ? cd : i == 3 ? BODY_MAX : i ? cb : corners);
		in.Type = i == 2 ? D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL : D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL;
		in.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY; in.Flags = ENT_BUILD; in.NumDescs = i == 2 ? 4 : 1; if (i != 2) in.pGeometryDescs = &geo;
		D3D12_RAYTRACING_ACCELERATION_STRUCTURE_PREBUILD_INFO pi = {};
		ent.dev->GetRaytracingAccelerationStructurePrebuildInfo(&in, &pi);
		size[i] = pi.ResultDataMaxSizeInBytes; scr[i] = (pi.ScratchDataSizeInBytes + 255) & ~255ull;
	}
	const auto C = D3D12_RESOURCE_STATE_COMMON; const auto AS = D3D12_RESOURCE_STATE_RAYTRACING_ACCELERATION_STRUCTURE;
	g.pos = ent_buffer(corners * 12ull, D3D12_HEAP_TYPE_DEFAULT, C, true); g.hist = ent_buffer(corners * 12ull, D3D12_HEAP_TYPE_DEFAULT, C, true); g.prev = ent_buffer(corners * 12ull, D3D12_HEAP_TYPE_DEFAULT, C, true);
	g.blas_a = ent_buffer(size[0], D3D12_HEAP_TYPE_DEFAULT, AS, true); g.blas_b = ent_buffer(size[1], D3D12_HEAP_TYPE_DEFAULT, AS, true);
	g.tlas = ent_buffer(size[2], D3D12_HEAP_TYPE_DEFAULT, AS, true);
	g.blas_c = ent_buffer(size[3], D3D12_HEAP_TYPE_DEFAULT, AS, true);
	g.scratch_b = scr[0]; g.scratch_t = scr[0] + scr[1]; g.scratch_c = g.scratch_t + scr[2]; g.scratch_d = g.scratch_c + scr[3]; g.blas_d = ent_buffer(size[4], D3D12_HEAP_TYPE_DEFAULT, AS, true); g.scratch = ent_buffer(g.scratch_d + scr[4], D3D12_HEAP_TYPE_DEFAULT, C, true);
	if (!g.pos || !g.hist || !g.prev || !g.blas_a || !g.blas_b || !g.blas_c || !g.blas_d || !g.tlas || !g.scratch) { ent_retire(frame); return false; }
	g.cap = corners; g.cap_b = cb; g.cap_d = cd;
	logf("[entities] Room for %u triangles (%.0f MB).", corners / 3, (corners * 36.0 + size[0] + size[1] + size[2] + scr[0] + scr[1] + scr[2]) / 1048576.0);
	return true;
}

static bool ent_init(ID3D12Device *d)
{
	ent.dead = true;
	D3D12_FEATURE_DATA_D3D12_OPTIONS5 o5 = {};
	D3D12_FEATURE_DATA_D3D12_OPTIONS o = {};
	if (FAILED(d->QueryInterface(IID_PPV_ARGS(&ent.dev))) || FAILED(d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS5, &o5, sizeof(o5))) ||
		o5.RaytracingTier < D3D12_RAYTRACING_TIER_1_1 || FAILED(d->CheckFeatureSupport(D3D12_FEATURE_D3D12_OPTIONS, &o, sizeof(o))) ||
		o.ResourceBindingTier < D3D12_RESOURCE_BINDING_TIER_3)   // FC6's table can have unused, unfilled slots
	{ logf("[entities] Not supported by this GPU or driver."); return false; }
	D3D12_DESCRIPTOR_RANGE r = {};
	r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_CBV; r.NumDescriptors = 15; r.BaseShaderRegister = 0; r.RegisterSpace = 1;
	D3D12_ROOT_PARAMETER p[10] = {};
	p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = sizeof(ent_constants) / 4;
	p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable.NumDescriptorRanges = 1; p[1].DescriptorTable.pDescriptorRanges = &r;
	for (UINT i = 0; i < 3; ++i) { p[2 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; p[2 + i].Descriptor.ShaderRegister = i; }
	for (UINT i = 0; i < 3; ++i) { p[5 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV; p[5 + i].Descriptor.ShaderRegister = i; }
	for (UINT i = 0; i < 2; ++i) { p[8 + i].ParameterType = D3D12_ROOT_PARAMETER_TYPE_SRV; p[8 + i].Descriptor.ShaderRegister = 3 + i; }   // the last build
	D3D12_ROOT_SIGNATURE_DESC rd = {}; rd.NumParameters = 10; rd.pParameters = p;
	ID3DBlob *blob = nullptr, *err = nullptr;
	if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &blob, &err))) { if (err) err->Release(); logf("[entities] Root signature failed."); return false; }
	const HRESULT hr = d->CreateRootSignature(0, blob->GetBufferPointer(), blob->GetBufferSize(), IID_PPV_ARGS(&ent.rs));
	blob->Release();
	if (FAILED(hr)) { logf("[entities] CreateRootSignature failed."); return false; }
	D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = ent.rs;
	pd.CS = { g_cs_ent_head, sizeof(g_cs_ent_head) };
	if (FAILED(d->CreateComputePipelineState(&pd, IID_PPV_ARGS(&ent.pso_head)))) { logf("[entities] Pipeline failed."); return false; }
	pd.CS = { g_cs_ent_body, sizeof(g_cs_ent_body) };
	if (FAILED(d->CreateComputePipelineState(&pd, IID_PPV_ARGS(&ent.pso_body)))) { logf("[entities] Pipeline failed."); return false; }
	pd.CS = { g_cs_ent_skin, sizeof(g_cs_ent_skin) };
	if (FAILED(d->CreateComputePipelineState(&pd, IID_PPV_ARGS(&ent.pso_skin)))) { logf("[entities] Pipeline failed."); return false; }
	for (auto &a : ent.alloc) if (FAILED(d->CreateCommandAllocator(D3D12_COMMAND_LIST_TYPE_DIRECT, IID_PPV_ARGS(&a)))) return false;
	if (FAILED(d->CreateCommandList(0, D3D12_COMMAND_LIST_TYPE_DIRECT, ent.alloc[0], nullptr, IID_PPV_ARGS(&ent.list)))) return false;
	ent.list->Close();
	if (FAILED(d->CreateFence(0, D3D12_FENCE_FLAG_NONE, IID_PPV_ARGS(&ent.fence)))) return false;
	for (auto &h : ent.heads) if (!(h = ent_buffer(ENT_MAX_DRAWS * ENT_HEAD + ENT_EXTRA, D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, true))) return false;
	ent.inst = ent_buffer(ENT_RING * 512, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, false);
	ent.qread = ent_buffer(ENT_RING * 16, D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, false);
	ent.headread = ent_buffer(ENT_RING * (ENT_MAX_DRAWS * ENT_HEAD + ENT_EXTRA), D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, false);
	ent.body = ent_buffer(ENT_RING * BODY_MAX * 12, D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, false);
	if (!ent.headread || !ent.body) return false;
	D3D12_QUERY_HEAP_DESC qd = {}; qd.Type = D3D12_QUERY_HEAP_TYPE_TIMESTAMP; qd.Count = ENT_RING * 2;
	if (!ent.inst || !ent.qread || FAILED(d->CreateQueryHeap(&qd, IID_PPV_ARGS(&ent.qh)))) return false;
	D3D12_RANGE none = { 0, 0 };
	if (FAILED(ent.inst->Map(0, &none, reinterpret_cast<void **>(&ent.inst_ptr)))) return false;
	void *q = nullptr; if (FAILED(ent.qread->Map(0, nullptr, &q))) return false;
	ent.qptr = static_cast<const uint64_t *>(q);
	if (FAILED(ent.headread->Map(0, nullptr, &q))) return false;
	ent.headptr = static_cast<const float *>(q);
	if (FAILED(ent.body->Map(0, &none, reinterpret_cast<void **>(&ent.bodyptr)))) return false;
	ent.dead = false;
	return true;
}

// While our GI passes are recorded: the buffers they'll read. False = no entity scene this frame.
static bool ent_begin(ID3D12Device *d, uint64_t frame, ent_group &out)
{
	std::lock_guard<std::mutex> lock(ent.m);
	for (size_t i = 0; i < ent.graveyard.size();)
		if (frame > ent.graveyard[i].first + 8) { ent.graveyard[i].second->Release(); ent.graveyard.erase(ent.graveyard.begin() + i); } else ++i;
	ent.frame = frame;
	if (!ent.dev && !ent.dead) ent_init(d);
	if (ent.dead) return false;
	const UINT want = std::min(ent.want, ENT_MAX_CORNERS / 3 * 3);
	if (!ent.g.pos || want > ent.g.cap)
		if (!ent_make_group(std::max(want + want / 2, 600000u), frame)) { ent.dead = true; logf("[entities] Out of video memory: off."); return false; }
	std::swap(ent.g.pos, ent.g.hist);
	out = ent.g;
	return true;
}

// Which of the frame's draws go in: G-buffer ones first, then those only the shadow maps show.
static void ent_select(std::vector<ent_draw> &a, std::vector<ent_draw> &b)
{
	std::unordered_set<uint64_t> gkeys;
	for (const ent_draw &d : ent.draws)
	{
		if (d.pass != 1) continue;
		const entity_vs &v = *d.vs;
		const bool skinned = (v.mode & 3) != 0;
		if (!skinned && !(v.mode & 16) && v.prev_transform == 255 && ent.movable.find(d.key) == ent.movable.end()) continue;
		if (!skinned) { if (ent.movable.size() > 20000) ent.movable.clear(); ent.movable.insert(d.key); ++ent.c_rigid; }
		a.push_back(d);
	}
	// shadow maps draw the same mesh once per cascade or tile: the three passes with the most copies of it are enough
	// (one mesh can be several people), the GPU drops the copies at the same place
	std::unordered_map<uint64_t, std::vector<std::pair<uint32_t, uint32_t>>> passes;   // mesh -> (pass, draws)
	for (const ent_draw &d : ent.draws)
	{
		if (d.pass < 2 || ((d.vs->mode & 3) == 0 && ent.movable.find(d.key) == ent.movable.end())) continue;
		if (ent.ghosts.find(d.key) != ent.ghosts.end() || ent.mine.find(d.key) != ent.mine.end()) continue;   // a stand-in at the player's place that is never on screen
		auto &v = passes[d.key];
		auto it = std::find_if(v.begin(), v.end(), [&](const auto &p) { return p.first == d.pass; });
		if (it == v.end()) v.push_back({ d.pass, 1 }); else ++it->second;
	}
	for (auto &e : passes) std::stable_sort(e.second.begin(), e.second.end(), [](const auto &x, const auto &y) { return x.second > y.second; });
	for (const ent_draw &d : ent.draws)
	{
		if (d.pass < 2) continue;
		auto it = passes.find(d.key);
		if (it == passes.end()) continue;
		const size_t n = std::min<size_t>(it->second.size(), 3);
		for (size_t i = 0; i < n; ++i) if (it->second[i].first == d.pass) { b.push_back(d); break; }
	}
}

// ---- the player's body ------------------------------------------------------------------------------------
// BODY_PARTS rounded, tapered limbs under the camera, posed by how it moves. Writes BODY_CORNERS corners relative to
// m.origin. Frame: r right, f ahead (level, whatever the view's pitch), u up from the eyes, in metres.
static void ent_body(const ent_mark &m, float *out)
{
	float rx = m.right[0], ry = m.right[1];
	const float rl = std::sqrt(rx * rx + ry * ry);
	if (rl > 1e-3f) { rx /= rl; ry /= rl; } else { rx = 1; ry = 0; }
	const float ahead = m.fwd[1] * rx - m.fwd[0] * ry;
	const float fs = ahead < 0 ? -1.0f : 1.0f, fx_ = -ry * fs, fy = rx * fs;   // level view direction, whichever hand FC6's axes have
	if (m.dt > 0 && m.dt < 0.5f)
	{
		const float vx = (m.cam[0] - m.pcam[0]) / m.dt, vy = (m.cam[1] - m.pcam[1]) / m.dt, v = std::sqrt(vx * vx + vy * vy);
		if (v < 15) { ent.pace += (v - ent.pace) * std::min(1.0f, m.dt * 8); ent.walk = std::fmod(ent.walk + 6.2831853f * v * m.dt / av_stride(ent.pace), 6.2831853f); }
		if (v > 0.2f && v < 15) { const float k = std::min(1.0f, m.dt * 10); ent.go[0] += ((vx * rx + vy * ry) / v - ent.go[0]) * k; ent.go[1] += ((vx * fx_ + vy * fy) / v - ent.go[1]) * k; }
		ent.clock = std::fmod(ent.clock + m.dt, 1000.0f);
		ent.look += (std::asin(std::min(1.0f, std::max(-1.0f, m.fwd[2]))) - ent.look) * std::min(1.0f, m.dt * 20);
	}
	const float swing = std::min(ent.pace / 1.5f, 1.4f) * 0.42f;
	struct p3 { float r, f, u; };
	struct limb { p3 a, b; float ra, rb; } parts[BODY_PARTS]; UINT n = 0;
	const auto add = [&](p3 a, p3 b, float ra, float rb) { if (n < BODY_PARTS) parts[n++] = { a, b, ra, rb }; };
	const float B = -0.11f;   // the spine is behind the eyes
	add({ 0, B + 0.03f, -0.06f }, { 0, B + 0.02f, 0.02f }, 0.075f, 0.095f);      // head
	add({ 0, B, -0.24f }, { 0, B + 0.02f, -0.08f }, 0.065f, 0.058f);             // neck
	add({ -0.17f, B, -0.29f }, { 0.17f, B, -0.29f }, 0.07f, 0.07f);              // shoulders
	for (int s = -1; s <= 1; s += 2) add({ s * 0.09f, B, -0.36f }, { s * 0.065f, B, -0.66f }, 0.11f, 0.095f);   // chest
	add({ 0, B, -0.60f }, { 0, B, -0.80f }, 0.12f, 0.12f);                       // belly
	for (int s = -1; s <= 1; s += 2) add({ s * 0.075f, B, -0.78f }, { s * 0.085f, B, -0.86f }, 0.11f, 0.10f);   // hips
	for (int s = -1; s <= 1; s += 2)
	{
		const float ph = ent.walk + (s > 0 ? 3.14159265f : 0), th = swing * std::sin(ph), bend = swing * 1.2f * std::max(0.0f, std::cos(ph));
		const p3 hip = { s * 0.09f, B, -0.84f }, knee = { s * 0.095f, B + 0.43f * std::sin(th), -0.84f - 0.43f * std::cos(th) };
		const float sh = th - bend; const p3 ankle = { s * 0.10f, knee.f + 0.40f * std::sin(sh), knee.u - 0.40f * std::cos(sh) };
		add(hip, knee, 0.088f, 0.06f); add(knee, ankle, 0.058f, 0.042f);
		add({ ankle.r, ankle.f - 0.04f, ankle.u + 0.01f }, { ankle.r + s * 0.02f, ankle.f + 0.17f, ankle.u }, 0.045f, 0.038f);   // foot
		// arms: held in front, as with a weapon or a tool
		const p3 elbow = { s * 0.27f, B + 0.04f, -0.56f }, hand = { s * 0.07f, 0.26f, -0.36f };
		add({ s * 0.20f, B, -0.31f }, elbow, 0.055f, 0.043f); add(elbow, hand, 0.043f, 0.035f);
	}
	const float ox = m.cam[0] - m.origin[0], oy = m.cam[1] - m.origin[1], oz = m.cam[2] - m.origin[2];
	const float fat = 1.02f / std::cos(3.14159265f / BODY_SIDES);   // a polygon around the circle's mean
	for (UINT i = 0; i < BODY_PARTS; ++i)
	{
		const limb l = i < n ? parts[i] : limb{ parts[0].a, parts[0].a, 0.001f, 0.001f };
		const auto w = [&](const p3 &p) { return std::array<float, 3>{ ox + p.r * rx + p.f * fx_, oy + p.r * ry + p.f * fy, oz + p.u }; };
		const auto a = w(l.a), b = w(l.b);
		float d[3] = { b[0] - a[0], b[1] - a[1], b[2] - a[2] }; const float len = std::sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
		if (len > 1e-5f) { for (float &v : d) v /= len; } else { d[0] = d[1] = 0; d[2] = 1; }
		float s[3] = { 0, 0, 0 }; s[std::fabs(d[2]) < 0.8f ? 2 : 0] = 1;
		float t[3] = { d[1] * s[2] - d[2] * s[1], d[2] * s[0] - d[0] * s[2], d[0] * s[1] - d[1] * s[0] }; const float tl = std::sqrt(t[0] * t[0] + t[1] * t[1] + t[2] * t[2]);
		for (float &v : t) v /= tl;
		const float c[3] = { d[1] * t[2] - d[2] * t[1], d[2] * t[0] - d[0] * t[2], d[0] * t[1] - d[1] * t[0] };
		float v[BODY_RINGS][BODY_SIDES][3];
		for (UINT k = 0; k < BODY_RINGS; ++k)   // 3 rings of a half ball at each end, the last one almost a point
		{
			const bool end = k >= 3; const float el = (end ? k - 3.0f : 2.0f - k) * 0.75f, rad = (end ? l.rb : l.ra) * fat;
			for (UINT j = 0; j < BODY_SIDES; ++j)
			{
				const float an = 6.2831853f * j / BODY_SIDES, across = rad * std::cos(el), along = rad * std::sin(el) * (end ? 1 : -1);
				for (int x = 0; x < 3; ++x) v[k][j][x] = (end ? b : a)[x] + (t[x] * std::cos(an) + c[x] * std::sin(an)) * across + d[x] * along;
			}
		}
		for (UINT k = 0; k + 1 < BODY_RINGS; ++k) for (UINT j = 0; j < BODY_SIDES; ++j)
		{
			const UINT j2 = (j + 1) % BODY_SIDES;
			for (const float *p : { v[k][j], v[k + 1][j], v[k][j2], v[k][j2], v[k + 1][j], v[k + 1][j2] }) { memcpy(out, p, 12); out += 3; }
		}
	}
}

// The same with FC6's co-op meshes once they are loaded (avatar.hpp): where its parts are in the scene. Moves like FC6's own arms and legs
// where those are drawn, else by the steps. False = not loaded yet, take ent_body's.
static bool ent_player(const ent_mark &m, av_xf *x)
{
	float right[2] = { m.right[0], m.right[1] }; const float rl = std::sqrt(right[0] * right[0] + right[1] * right[1]);
	if (rl > 1e-3f) { right[0] /= rl; right[1] /= rl; } else { right[0] = 1; right[1] = 0; }
	const float s = m.fwd[1] * right[0] - m.fwd[0] * right[1] < 0 ? -1.0f : 1.0f, ahead[2] = { -right[1] * s, right[0] * s };
	// where the player stands, from FC6's own draws of them; without any: straight under the eyes
	float root[3] = { 0, -0.10f, -1.62f };
	if (av.rooted) { root[0] = av.root[0] * right[0] + av.root[1] * right[1]; root[1] = av.root[0] * ahead[0] + av.root[1] * ahead[1]; root[2] = av.root[2]; }
	// the hands go where the held thing is; without one the arms hang. All of it changes over a moment, not at once.
	const float soon = std::min(1.0f, m.dt * 9);
	ent.hold += ((ent.grip_at && ent.builds - ent.grip_at < 10 ? 1.0f : 0.0f) - ent.hold) * soon;
	for (int i = 0; i < 5; ++i) { float &w = ent.live.w[i]; w += ((ent.live_at[i] && ent.builds - ent.live_at[i] < 10 ? 1.0f : 0.0f) - w) * soon; if (w < 0.001f) w = 0; }
	const float grip[3] = { ent.grip[0] * right[0] + ent.grip[1] * right[1], ent.grip[0] * ahead[0] + ent.grip[1] * ahead[1], ent.grip[2] };
	av_gait g; g.walk = ent.walk; g.v = ent.pace; g.pitch = ent.look; g.t = ent.clock;
	if (const float l = std::sqrt(ent.go[0] * ent.go[0] + ent.go[1] * ent.go[1]); l > 0.1f) { g.dir[0] = ent.go[0] / l; g.dir[1] = ent.go[1] / l; }
	av_pose(root, g, x, grip, ent.hold, &ent.live);
	const float o[3] = { m.cam[0] - m.origin[0] + root[0] * right[0] + root[1] * ahead[0], m.cam[1] - m.origin[1] + root[0] * right[1] + root[1] * ahead[1], m.cam[2] - m.origin[2] + root[2] };
	av_place(x, o, right, ahead);
	return true;
}

// The co-op body's mesh to where the GPU reads it, when it is new.
static bool ent_player_mesh()
{
	std::shared_ptr<const av_body_mesh> b;
	{ std::lock_guard<std::mutex> l(av.m); b = av.mesh; }
	if (!b) return false;
	if (b == ent.av_is && ent.av_buf) return true;
	struct vert { av_v3 p; uint32_t part, w; }; static_assert(sizeof(vert) == 20, "p1_skin.hlsl's ent_body");
	const size_t n = b->v.size() * sizeof(vert), tri = (n + 255) & ~size_t(255); const UINT c = std::min<UINT>(AV_MAX_CORNERS, static_cast<UINT>(b->i.size())) / 3 * 3;
	ID3D12Resource *r = ent_buffer(tri + c * size_t(4), D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, false); void *q = nullptr; D3D12_RANGE none = { 0, 0 };
	if (!r || FAILED(r->Map(0, &none, &q))) { if (r) r->Release(); return ent.av_buf != nullptr; }
	std::vector<vert> v(b->v.size());
	for (size_t i = 0; i < v.size(); ++i)
	{
		const av_vert &a = b->v[i]; int w[4], sum = 0; for (int k = 0; k < 4; ++k) sum += w[k] = static_cast<int>(a.w[k] * 255 + 0.5f);
		w[0] += 255 - sum; v[i].p = a.p; memcpy(&v[i].part, a.part, 4); v[i].w = w[0] | w[1] << 8 | w[2] << 16 | w[3] << 24;
	}
	memcpy(q, v.data(), n); memcpy(static_cast<uint8_t *>(q) + tri, b->i.data(), c * size_t(4)); r->Unmap(0, nullptr);
	if (ent.av_buf) ent.graveyard.push_back({ ent.frame, ent.av_buf });
	ent.av_buf = r; ent.av_is = b; ent.av_tri = static_cast<UINT>(tri); ent.av_n = c;
	return true;
}

// The camera isn't the player's eyes any more: nothing known about them holds.
static void ent_leave()
{
	ent.here = false; ent.doubt = 0; ent.mine.clear(); ent.ghosts.clear(); ent.grip_at = 0; ent.hold = 0; ent.own = -20; ent.real_body = false; av.rooted = false;
	memset(ent.live.w, 0, sizeof(ent.live.w)); memset(ent.live_at, 0, sizeof(ent.live_at));
}

// A finished frame's draws: is a vehicle travelling with the camera (driving in third person)? Also the nearest
// draws, for the log.
static void ent_look_back(UINT slot)
{
	ent_past &p = ent.past[slot];
	if (!p.ok) return;
	p.ok = false;
	const float *h = ent.headptr + size_t(slot) * (ENT_MAX_DRAWS * ENT_HEAD + ENT_EXTRA) / 4, *extra = h + ENT_MAX_DRAWS * ENT_HEAD / 4;
	if (p.shot != ent.shot) return;   // from before a cut
	const float mv[3] = { p.cam[0] - ent.seen_cam[0], p.cam[1] - ent.seen_cam[1], p.cam[2] - ent.seen_cam[2] }, go = std::sqrt(mv[0] * mv[0] + mv[1] * mv[1] + mv[2] * mv[2]);
	memcpy(ent.seen_cam, p.cam, 12);
	const bool fast = p.dt > 0 && go / p.dt > 6 && go / p.dt < 150;   // faster than on foot
	// The player's own draws all have the same place, between the feet. FC6 draws some with the arms' field of view (nobody else's):
	// those tell the place, and only what shares it to the centimetre is the player's. Someone standing close isn't.
	bool root_ok = false; float root[3] = {};
	for (size_t i = 0; i < p.draws.size() && !root_ok; ++i)
	{
		const float *q = h + i * (ENT_HEAD / 4); float r[3]; for (int x = 0; x < 3; ++x) r[x] = q[x] + p.origin[x] - p.cam[x];
		if ((p.draws[i].second & 64) || !(p.draws[i].second & 3) || !(std::fabs(q[4] - 1) > 0.005f)) continue;
		if (r[0] * r[0] + r[1] * r[1] < 0.5f * 0.5f && r[2] < -0.5f && r[2] > -2.2f) { root_ok = true; memcpy(root, r, 12); }
	}
	// Empty hands: all of it has the main view. Four different meshes or more at one place that close under the eyes are the player.
	for (size_t i = 0; i < p.draws.size() && !root_ok; ++i)
	{
		const auto at = [&](size_t j, float *r) { const float *q = h + j * (ENT_HEAD / 4); for (int x = 0; x < 3; ++x) r[x] = q[x] + p.origin[x] - p.cam[x]; return !(p.draws[j].second & 64) && (p.draws[j].second & 3); };
		float r[3], t[3]; if (!at(i, r) || !(r[0] * r[0] + r[1] * r[1] < 0.3f * 0.3f && r[2] < -0.5f && r[2] > -2.0f)) continue;
		std::unordered_set<uint64_t> n; for (size_t j = i; j < p.draws.size(); ++j) if (at(j, t) && std::fabs(r[0] - t[0]) + std::fabs(r[1] - t[1]) + std::fabs(r[2] - t[2]) < 0.015f) n.insert(p.draws[j].first);
		if (n.size() >= 4) { root_ok = true; memcpy(root, r, 12); }
	}
	bool with = false; std::unordered_map<uint64_t, std::array<float, 3>> rel;
	ent.nearest.clear();
	bool legs = false, torso = false, legs_s = false, torso_s = false, head = false; std::unordered_set<uint64_t> ghosts, shown, mine, others; uint32_t grip_n = 0; float grip[3] = {};
	for (size_t i = 0; i < p.draws.size(); ++i) if (!(p.draws[i].second & 64)) shown.insert(p.draws[i].first);
	for (size_t i = 0; i < p.draws.size(); ++i, h += ENT_HEAD / 4)
	{
		const uint8_t mode = p.draws[i].second; const uint64_t key = p.draws[i].first;
		std::array<float, 3> r; for (int x = 0; x < 3; ++x) r[x] = h[x] + p.origin[x] - p.cam[x];
		const float dist = std::sqrt(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
		if (!(dist < 1e6f)) continue;
		{	// the player's: all that shares their place, what is stretched but no thing in the hands, and what is closer than anybody else gets
			const bool only = (mode & 64) != 0, held = !only && std::fabs(h[4] - 1) > 0.005f && h[4] > 0.2f && h[4] < 5;
			const bool same = root_ok && std::fabs(r[0] - root[0]) + std::fabs(r[1] - root[1]) + std::fabs(r[2] - root[2]) < 0.015f;
			const bool near_hand = r[0] * r[0] + r[1] * r[1] < 0.75f * 0.75f && r[2] > -0.75f && r[2] < 0.15f && r[0] * p.fwd[0] + r[1] * p.fwd[1] > -0.05f;
			if (root_ok && (same || (held && !near_hand) || (!held && !only && dist < 0.35f))) mine.insert(key); else if (!only) others.insert(key);
			if (held && !same && near_hand && p.counts[i] > grip_n) { grip_n = p.counts[i]; memcpy(grip, r.data(), 12); }
		}
		if ((mode & 3) && dist < 3)   // people: the player's arms, and a body if FC6 draws one
		{
			uint32_t z[3]; memcpy(z, h + 5, 12);   // ent_skin: lowest, highest corner, corners left out
			const bool any = z[0] != 0xffffffffu && z[1] >= z[0], only = (mode & 64) != 0, held = !only && std::fabs(h[4] - 1) > 0.005f;
			const float lo = any ? z[0] / 1024.0f - 200 + p.origin[2] - p.cam[2] : 0, hi = any ? z[1] / 1024.0f - 200 + p.origin[2] - p.cam[2] : 0;
			ent.nearest.push_back({ { r[0], r[1], r[2] }, dist, h[4], lo, hi, z[2], mode, key });
			if (root_ok && std::fabs(r[0] - root[0]) + std::fabs(r[1] - root[1]) + std::fabs(r[2] - root[2]) < 0.015f) av.seen.insert(p.counts[i]);
			if (!held && any && r[0] * r[0] + r[1] * r[1] < 0.35f * 0.35f && r[2] < -0.9f && r[2] > -2.2f)   // stands where the player does
			{
				(only ? legs_s : legs) |= lo < -1.2f && hi - lo > 0.3f; (only ? torso_s : torso) |= hi > -0.75f && hi - lo > 0.3f;
				head |= hi > 0.02f && lo > -0.6f && hi < 0.5f;
				if (only && shown.find(key) == shown.end()) ghosts.insert(key);
			}
		}
		if (!(mode & 64) && std::fabs(h[4] - 1) > 0.005f && h[4] > 0.2f && h[4] < 5) ent.focal_k = h[4];
		if ((mode & 16) && !(mode & 64) && dist > 1.5f && dist < 14 && (r[0] * p.fwd[0] + r[1] * p.fwd[1] + r[2] * p.fwd[2]) > dist * 0.4f)
		{
			rel[key] = r;
			if (auto it = ent.rel.find(key); fast && it != ent.rel.end())
			{
				const float dx = r[0] - it->second[0], dy = r[1] - it->second[1], dz = r[2] - it->second[2];
				if (std::sqrt(dx * dx + dy * dy + dz * dz) < go * 0.3f) with = true;
			}
		}
	}
	std::sort(ent.nearest.begin(), ent.nearest.end(), [](const auto &a, const auto &b) { return a.dist < b.dist; });
	if (ent.nearest.size() > 24) ent.nearest.resize(24);
	// FC6 draws the player's whole body after all (with clothes)? Then that one casts the shadow, else ours.
	// In first person it draws legs and trunk only while they are in view, without a head: that is no whole body, ours stays.
	const bool whole = head && ((legs && torso && !root_ok) || (legs_s && torso_s));
	ent.own = whole ? std::min(ent.own + 1, 20) : std::max(ent.own - 1, -20);
	if (ent.own >= 10) ent.real_body = true; else if (ent.own <= -10) ent.real_body = false;
	if (root_ok) { ent.here = true; ent.doubt = 0; } else if (ent.doubt && !--ent.doubt) ent_leave();
	// Once known as the player's, a mesh stays so while it isn't drawn (the legs come and go with the view), until it is drawn elsewhere.
	for (uint64_t k : others) if (mine.find(k) == mine.end()) ent.mine.erase(k);
	if (root_ok) ent.mine.insert(mine.begin(), mine.end());
	uint32_t bones; memcpy(&bones, extra + 1, 4);
	if (root_ok && bones)   // FC6's own animation of what it draws of the player
	{
		float right[2] = { p.right[0], p.right[1] }; const float rl = std::sqrt(right[0] * right[0] + right[1] * right[1]);
		if (rl > 1e-3f) { right[0] /= rl; right[1] /= rl; } else { right[0] = 1; right[1] = 0; }
		const float s = p.fwd[1] * right[0] - p.fwd[0] * right[1] < 0 ? -1.0f : 1.0f, ahead[2] = { -right[1] * s, right[0] * s };
		const float at[3] = { root[0] * right[0] + root[1] * right[1], root[0] * ahead[0] + root[1] * ahead[1], root[2] };
		const uint32_t got = av_read_live(bones, extra + 4, right, ahead, at, ent.live);
		for (int i = 0; i < 5; ++i) if (got >> i & 1) ent.live_at[i] = ent.builds;
		ent.bones_seen |= got;
		if ((got & 6) == 6)   // both feet: the steps go on from there when they leave the view
		{
			const float apart = (ent.live.p[11].x - ent.live.p[12].x) * ent.go[0] + (ent.live.p[11].y - ent.live.p[12].y) * ent.go[1];
			if (ent.pace > 0.7f && ent.live.w[1] > 0.5f) { float d = av_phase(apart, apart - ent.left_foot, ent.pace) - ent.walk; d -= 6.2831853f * std::floor(d / 6.2831853f + 0.5f); ent.walk = std::fmod(ent.walk + d * 0.15f + 6.2831853f, 6.2831853f); }
			ent.left_foot = apart;
		}
	}
	if (grip_n)
	{
		const bool fresh = !ent.grip_at || ent.builds - ent.grip_at > 30;
		for (int x = 0; x < 3; ++x) ent.grip[x] = fresh ? grip[x] : ent.grip[x] + (grip[x] - ent.grip[x]) * 0.5f;
		ent.grip_at = ent.builds;
	}
	if (root_ok) { for (int x = 0; x < 3; ++x) av.root[x] = av.rooted ? av.root[x] + (root[x] - av.root[x]) * 0.5f : root[x]; av.rooted = true; }
	if (legs_s && torso_s) ghosts.clear();   // they are the body
	ent.ghosts.swap(ghosts);
	ent.rel.swap(rel);
	if (!fast) return;
	if (with) { ent.apart = 0; if (++ent.along >= 10) ent.vehicle = true; }
	else { ent.along = 0; if (++ent.apart >= 30) ent.vehicle = false; }
}

// Copies of one mesh next to each other, the order kept otherwise: the next frame finds them as one block.
static void ent_gather(std::vector<ent_draw> &v)
{
	std::unordered_map<uint64_t, uint32_t> at; std::vector<std::pair<uint32_t, uint32_t>> o(v.size()); bool twice = false;
	for (uint32_t i = 0; i < v.size(); ++i) { const auto r = at.try_emplace(v[i].key, i); o[i] = { r.first->second, i }; twice |= !r.second; }
	if (!twice) return;
	std::sort(o.begin(), o.end());
	std::vector<ent_draw> w; w.reserve(v.size()); for (const auto &p : o) w.push_back(v[p.second]);
	v.swap(w);
}

static void ent_build(ID3D12CommandQueue *q, ID3D12DescriptorHeap *(*heap_of)(void *, uint64_t), void *ctx, const ent_mark &mark)
{
	++ent.builds;   // one per frame, whether it works out or not
	const UINT slot = ent.slot;
	if (ent.slot_fv[slot] && ent.fence->GetCompletedValue() < ent.slot_fv[slot]) { ++ent.n_busy; return; }
	if (ent.slot_fv[slot] && ent.qfreq)
	{
		const uint64_t t0 = ent.qptr[slot * 2], t1 = ent.qptr[slot * 2 + 1];
		if (t1 > t0) { ent.ms += 1000.0 * (t1 - t0) / ent.qfreq; ++ent.n_ms; }
	}
	// Cutscenes have another render size and begin with a cut. After a turn that could be one, the player's draws decide.
	if (mark.size != ent.size || (mark.cut && std::fabs(mark.cam[0] - mark.pcam[0]) + std::fabs(mark.cam[1] - mark.pcam[1]) + std::fabs(mark.cam[2] - mark.pcam[2]) > 3)) { ++ent.shot; ent_leave(); ent.size = mark.size; }
	else if (mark.cut && ent.here) { ++ent.shot; ent.doubt = 10; }
	if (ent.slot_fv[slot]) ent_look_back(slot);
	ent_group g = ent.g;
	if (mark.pos && mark.pos == g.hist) std::swap(g.pos, g.hist);
	if (!g.pos || (mark.pos && mark.pos != g.pos) || g.tlas->GetGPUVirtualAddress() != mark.tlas) return;

	std::vector<ent_draw> sel, sh;
	ent_select(sel, sh); ent_gather(sel); ent_gather(sh);
	std::stable_partition(sel.begin(), sel.end(), [](const ent_draw &d) { return ent.mine.find(d.key) == ent.mine.end(); });   // the player's last: a block of their own
	UINT64 need = 0;
	for (const auto *v : { &sel, &sh }) for (const ent_draw &d : *v) need += d.count;
	UINT64 shadow = 0; for (const ent_draw &d : sh) shadow += d.count;   // those may take half the room at most: more of them need more room too
	ent.want = static_cast<UINT>(std::min<UINT64>(std::max(need, shadow * 2 + 6) + 3, ENT_MAX_CORNERS));
	g_ent_here = ent.here;
	const bool body = mark.body && ent.here && !ent.vehicle && !ent.real_body, skinned = body && ent_player_mesh();
	if (skinned) ent.want = std::min(ent.want + ent.av_n, ENT_MAX_CORNERS);
	if (sel.empty() && sh.empty() && !body) { ++ent.n_none; return; }

	std::vector<ent_constants> k; std::vector<const ent_draw *> src; std::vector<ID3D12DescriptorHeap *> heaps;
	ent_past &past = ent.past[slot]; past.draws.clear(); past.counts.clear();
	UINT at = 3, n_a = 0, base_b = 0, base_d = 0;   // the first triangle's place holds the first-person view (p1_skin.hlsl)
	const bool hist = ent.seen_pos == g.hist && ent.seen_at + 1 == ent.builds;
	std::unordered_map<uint64_t, ent_state::hist_mesh> now[2];
	for (int pass = 0; pass < 2; ++pass)
	{
		if (pass) { n_a = static_cast<UINT>(k.size()); base_b = at; }
		for (const ent_draw &d : pass ? sh : sel)
		{
			const bool own = !pass && (base_d || ent.mine.find(d.key) != ent.mine.end());
			if (own && !base_d) base_d = at;
			if (own && at + d.count - base_d > g.cap_d) { ++ent.n_over; continue; }
			if (k.size() >= ENT_MAX_DRAWS || at + d.count > g.cap || (pass && at + d.count - base_b > g.cap_b)) { ++ent.n_over; continue; }
			ID3D12DescriptorHeap *heap = heap_of(ctx, d.table);   // FC6 has more than one
			if (!heap) { ++ent.n_fail; continue; }
			const entity_vs &v = *d.vs;
			ent_constants c = d.c;
			c.out = at; c.draw = static_cast<uint32_t>(k.size()); c.key = static_cast<uint32_t>(d.key) | 1u;
			c.mode |= (v.mode & 3) | (v.prev_transform != 255 ? 0x20u : 0u) | (v.prev_bones != 255 ? 0x40u : 0u) | (pass ? 0x80u : 0u);
			c.mode |= static_cast<uint32_t>(std::min<size_t>(sel.size(), ENT_MAX_DRAWS)) << 16;
			c.regs = v.transform | v.geometry << 8 | v.bones << 16 | static_cast<uint32_t>(v.prev_transform) << 24; c.regs2 |= v.prev_bones;
			memcpy(c.origin, mark.origin, 12);
			for (int x = 0; x < 3; ++x) { c.pcam[x] = mark.pcam[x] - mark.origin[x]; c.pfwd[x] = mark.pfwd[x]; }
			c.focal = mark.focal;
			if (hist) if (const auto it = ent.seen[pass].find(d.key); it != ent.seen[pass].end())
			{ c.h0 = it->second.first; c.hn = std::min(it->second.n, 64u); c.hout = it->second.out; for (int x = 0; x < 3; ++x) c.hshift[x] = ent.seen_origin[x] - mark.origin[x]; }
			++now[pass].try_emplace(d.key, ent_state::hist_mesh{ c.draw, 0, at }).first->second.n;
			if (const outfit_bones *o = pass || !ent.here || !(v.mode & 3) ? nullptr : av_bones(d.count)) { uint8_t q[16] = {}; memcpy(q, o->at, 13); q[13] = 1; memcpy(c.bones, q, 16); } else memset(c.bones, 0, 16);
			k.push_back(c); src.push_back(&d); heaps.push_back(heap); at += d.count;
			past.draws.push_back({ d.key, static_cast<uint8_t>((v.mode & 63) | (pass ? 64 : 0)) }); past.counts.push_back(d.count);
		}
	}
	if (k.empty() && !body) { ++ent.n_fail; return; }
	if (!base_d) base_d = base_b;
	const UINT corners_a = base_d - 3, corners_b = at - base_b, corners_d = base_b - base_d;

	if (FAILED(ent.alloc[slot]->Reset()) || FAILED(ent.list->Reset(ent.alloc[slot], nullptr))) { ++ent.n_fail; return; }
	ID3D12GraphicsCommandList4 *l = ent.list;
	l->EndQuery(ent.qh, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2);
	ID3D12Resource *head = ent.heads[ent.head_i], *old_head = ent.heads[ent.head_i ^ 1];
	l->CopyBufferRegion(head, ENT_MAX_DRAWS * ENT_HEAD, ent.inst, slot * 512 + 496, 16);   // zeros
	D3D12_RESOURCE_BARRIER b[3] = {};
	ID3D12Resource *bufs[3] = { g.pos, g.prev, head };
	for (int i = 0; i < 3; ++i)
	{
		b[i].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; b[i].Transition.pResource = bufs[i]; b[i].Transition.Subresource = D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES;
		b[i].Transition.StateBefore = i == 2 ? D3D12_RESOURCE_STATE_COPY_DEST : D3D12_RESOURCE_STATE_COMMON; b[i].Transition.StateAfter = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	}
	l->ResourceBarrier(3, b);
	D3D12_RESOURCE_BARRIER ub = {}; ub.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
	l->ResourceBarrier(1, &ub);
	ID3D12DescriptorHeap *heap = heaps.empty() ? nullptr : heaps[0];
	ent_body(mark, ent.bodyptr + size_t(slot) * BODY_MAX * 3);   // also keeps the steps going
	UINT body_n = body ? BODY_CORNERS : 0, body_at = 0;
	if (skinned && at + ent.av_n <= g.cap) { body_at = at; body_n = ent.av_n; }
	if (heap) l->SetDescriptorHeaps(1, &heap);
	l->SetComputeRootSignature(ent.rs);
	l->SetComputeRootUnorderedAccessView(5, g.pos->GetGPUVirtualAddress());
	l->SetComputeRootUnorderedAccessView(6, g.prev->GetGPUVirtualAddress());
	l->SetComputeRootUnorderedAccessView(7, head->GetGPUVirtualAddress());
	l->SetComputeRootShaderResourceView(8, g.hist->GetGPUVirtualAddress()); l->SetComputeRootShaderResourceView(9, old_head->GetGPUVirtualAddress());
	for (int pass = 0; pass < 2; ++pass)
	{
		l->SetPipelineState(pass ? ent.pso_skin : ent.pso_head);
		for (size_t i = 0; i < k.size(); ++i)
		{
			if (heaps[i] != heap) { heap = heaps[i]; l->SetDescriptorHeaps(1, &heap); }
			l->SetComputeRoot32BitConstants(0, sizeof(ent_constants) / 4, &k[i], 0);
			l->SetComputeRootDescriptorTable(1, { src[i]->table });
			l->SetComputeRootShaderResourceView(2, src[i]->vb); l->SetComputeRootShaderResourceView(3, src[i]->sb); l->SetComputeRootShaderResourceView(4, src[i]->ib);
			l->Dispatch(pass ? (k[i].count + 63) / 64 : 1, 1, 1);
		}
		if (pass && body_at)   // the player's body, with where it was last frame
		{
			av_xf x[AV_PARTS]; ent_player(mark, x);
			if (ent.av_at + 1 != ent.builds) memcpy(ent.av_was, x, sizeof(x));
			else for (av_xf &w : ent.av_was) w.t = w.t + av_v3{ ent.av_origin[0] - mark.origin[0], ent.av_origin[1] - mark.origin[1], ent.av_origin[2] - mark.origin[2] };
			float *to = ent.bodyptr + size_t(slot) * BODY_MAX * 3;
			for (const av_xf *set : { static_cast<const av_xf *>(x), static_cast<const av_xf *>(ent.av_was) }) for (UINT i = 0; i < AV_PARTS; ++i) for (int r = 0; r < 3; ++r) { const float row[4] = { set[i].m[r][0], set[i].m[r][1], set[i].m[r][2], r == 0 ? set[i].t.x : r == 1 ? set[i].t.y : set[i].t.z }; memcpy(to, row, 16); to += 4; }
			memcpy(ent.av_was, x, sizeof(x)); memcpy(ent.av_origin, mark.origin, 12); ent.av_at = ent.builds;
			ent_constants c = {}; c.count = body_n; c.out = body_at;
			l->SetPipelineState(ent.pso_body); l->SetComputeRoot32BitConstants(0, sizeof(ent_constants) / 4, &c, 0);
			l->SetComputeRootShaderResourceView(2, ent.av_buf->GetGPUVirtualAddress()); l->SetComputeRootShaderResourceView(3, ent.body->GetGPUVirtualAddress() + UINT64(slot) * BODY_MAX * 12);
			l->SetComputeRootShaderResourceView(4, ent.av_buf->GetGPUVirtualAddress() + ent.av_tri);
			l->Dispatch((body_n + 63) / 64, 1, 1);
		}
		l->ResourceBarrier(1, &ub);
	}
	for (int i = 0; i < 3; ++i) { b[i].Transition.StateBefore = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; b[i].Transition.StateAfter = i < 2 ? D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE : D3D12_RESOURCE_STATE_COPY_SOURCE; }
	l->ResourceBarrier(3, b);
	const UINT64 back = UINT64(slot) * (ENT_MAX_DRAWS * ENT_HEAD + ENT_EXTRA);
	if (!k.empty()) l->CopyBufferRegion(ent.headread, back, head, 0, k.size() * ENT_HEAD);
	l->CopyBufferRegion(ent.headread, back + ENT_MAX_DRAWS * ENT_HEAD, head, ENT_MAX_DRAWS * ENT_HEAD, ENT_EXTRA);
	past.shot = ent.shot; memcpy(past.right, mark.right, 12); memcpy(past.cam, mark.cam, 12); memcpy(past.fwd, mark.fwd, 12); memcpy(past.origin, mark.origin, 12); past.dt = mark.dt; past.ok = true;
	if (mark.body) av_update(ent.builds);

	auto *inst = reinterpret_cast<D3D12_RAYTRACING_INSTANCE_DESC *>(ent.inst_ptr + slot * 512);
	for (int i = 0; i < 4; ++i)
	{
		D3D12_RAYTRACING_INSTANCE_DESC id = {};
		id.Transform[0][0] = id.Transform[1][1] = id.Transform[2][2] = 1;
		id.InstanceMask = 1u << i; id.InstanceID = i == 3 ? base_d / 3 : i == 2 ? (body_at ? body_at / 3 : 0xffffff) : i == 1 ? base_b / 3 : 1;   // first triangle; the player
		const UINT c = i == 3 ? corners_d : i == 2 ? body_n : i ? corners_b : corners_a;
		if (c)
		{
			ID3D12Resource *dst = i == 3 ? g.blas_d : i == 2 ? g.blas_c : i ? g.blas_b : g.blas_a;
			id.AccelerationStructure = dst->GetGPUVirtualAddress();
			D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC bd = {};
			const auto geo = ent_geometry(i == 2 && body_at ? g.pos->GetGPUVirtualAddress() + body_at * 12ull : i == 2 ? ent.body->GetGPUVirtualAddress() + UINT64(slot) * BODY_MAX * 12 : g.pos->GetGPUVirtualAddress() + (i == 3 ? base_d * 12ull : i ? base_b * 12ull : 36), c);
			bd.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL; bd.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
			bd.Inputs.Flags = ENT_BUILD; bd.Inputs.NumDescs = 1; bd.Inputs.pGeometryDescs = &geo;
			bd.DestAccelerationStructureData = id.AccelerationStructure;
			bd.ScratchAccelerationStructureData = g.scratch->GetGPUVirtualAddress() + (i == 3 ? g.scratch_d : i == 2 ? g.scratch_c : i ? g.scratch_b : 0);
			l->BuildRaytracingAccelerationStructure(&bd, 0, nullptr);
		}
		memcpy(&inst[i], &id, sizeof(id));
	}
	l->ResourceBarrier(1, &ub);
	{
		D3D12_BUILD_RAYTRACING_ACCELERATION_STRUCTURE_DESC td = {};
		td.Inputs.Type = D3D12_RAYTRACING_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL; td.Inputs.DescsLayout = D3D12_ELEMENTS_LAYOUT_ARRAY;
		td.Inputs.Flags = ENT_BUILD; td.Inputs.NumDescs = 4; td.Inputs.InstanceDescs = ent.inst->GetGPUVirtualAddress() + slot * 512;
		td.DestAccelerationStructureData = mark.tlas; td.ScratchAccelerationStructureData = g.scratch->GetGPUVirtualAddress() + g.scratch_t;
		l->BuildRaytracingAccelerationStructure(&td, 0, nullptr);
	}
	l->ResourceBarrier(1, &ub);
	l->EndQuery(ent.qh, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2 + 1);
	l->ResolveQueryData(ent.qh, D3D12_QUERY_TYPE_TIMESTAMP, slot * 2, 2, ent.qread, slot * 16);
	if (FAILED(l->Close())) { ++ent.n_fail; return; }
	if (!ent.qfreq) q->GetTimestampFrequency(&ent.qfreq);
	ID3D12CommandList *ls[] = { l };
	q->ExecuteCommandLists(1, ls);
	q->Signal(ent.fence, ++ent.fv);
	ent.seen[0].swap(now[0]); ent.seen[1].swap(now[1]); ent.seen_pos = g.pos; ent.seen_at = ent.builds; ent.head_i ^= 1; memcpy(ent.seen_origin, mark.origin, 12);
	ent.slot_fv[slot] = ent.fv; ent.slot = (slot + 1) % ENT_RING;
	const float on = body ? 2.0f : 1.0f; memcpy(mark.flag, &on, 4);   // our GI passes run next: the scene is there

	++ent.n; ent.c_gbuf += n_a; ent.c_shadow += k.size() - n_a; ent.c_corners += at - 3;
	if (!ent.logged)
	{
		ent.logged = true;
		logf("[entities] First scene: %u G-buffer draws, %zu from the shadow maps, %u triangles.", n_a, k.size() - n_a, at / 3 - 1);
	}
}

static ID3D12DescriptorHeap *ent_heap_of(void *ctx, uint64_t table)
{
	descriptor_heap h = {};
	static_cast<device *>(ctx)->get_descriptor_heap_offset(descriptor_table{ table }, 0, 0, &h, nullptr);
	return reinterpret_cast<ID3D12DescriptorHeap *>(h.handle);
}

// FC6 submits a list: take its draws; before the list with our GI passes, build the scene.
static void ent_on_execute(command_queue *queue, command_list *cl, uint64_t present)
{
	taa_cl *s = cl->get_private_data<taa_cl>();
	if (!s || (s->ent.empty() && !s->mark.flag)) return;
	std::lock_guard<std::mutex> lock(ent.m);
	if (ent.stamp != present) { ent.draws.clear(); ent.stamp = present; }
	if ((static_cast<uint32_t>(queue->get_type()) & static_cast<uint32_t>(command_queue_type::graphics)) != 0)
	{
		if (ent.draws.size() < 16384) ent.draws.insert(ent.draws.end(), s->ent.begin(), s->ent.end());
		if (s->mark.flag && !ent.dead)
		{
			ent_build(reinterpret_cast<ID3D12CommandQueue *>(queue->get_native()), ent_heap_of, queue->get_device(), s->mark);
			ent.draws.clear();
		}
	}
	s->ent.clear(); s->mark = {};
}

static void ent_report()
{
	std::lock_guard<std::mutex> lock(ent.m);
	{ std::vector<std::string> t; { std::lock_guard<std::mutex> l(av.m); t.swap(av.log); } for (const auto &s : t) logf("%s", s.c_str()); }
	if (ent.n + ent.n_none + ent.n_busy + ent.n_fail + g_ent_skipped.load() == 0) return;
	const double n = std::max(ent.n, 1u);
	logf("[entities] lately: built %u, nothing to build %u, GPU behind %u, failed %u | per frame: %.1f draws (%.1f rigid) + %.1f off screen, %.0f triangles, %.2f ms GPU | over the limit %u, unknown format %u",
		ent.n, ent.n_none, ent.n_busy, ent.n_fail, ent.c_gbuf / n, ent.c_rigid / n, ent.c_shadow / n, ent.c_corners / 3 / n, ent.n_ms ? ent.ms / ent.n_ms : 0.0, ent.n_over, g_ent_skipped.exchange(0));
	std::string near_; int nn = 0;
	for (const auto &q : ent.nearest)
	{
		if (++nn > 14) break;
		char t[192];
		snprintf(t, sizeof(t), " %04x (%.2f %.2f %.2f)%s fov x%.3f, from %.2f to %.2f m%s%s |", static_cast<uint32_t>(q.key & 0xffff), q.r[0], q.r[1], q.r[2], q.mode & 64 ? " shadow map only" : "", q.k, q.lo, q.hi, q.cut ? ", cards left out" : "", ent.ghosts.count(q.key) ? ", stand-in: left out" : ""); near_ += t;
	}
	logf("[entities] First-person view scale %.3f | driving in third person: %s | the player's shadow: %s | pipelines %u, with holes %u, see-through (left out) %u | skinned draws within 3 m of the eyes:%s", ent.focal_k, ent.vehicle ? "yes (no player body)" : "no",
		!ent.here ? "none, the camera isn't the player's eyes (cutscene, menu)" : ent.real_body ? "FC6's own body" : av.mesh ? (ent.hold > 0.5f ? "FC6's co-op body, hands at what it holds" : "FC6's co-op body, empty hands") : "our body", g_ent_pipes.load(), g_ent_holes.load(), g_ent_glass.load(), near_.empty() ? " none" : near_.c_str());
	if (ent.here) logf("[entities] The body moves by FC6's own bones where it draws them: hips %s, legs %s, arms %s.", ent.bones_seen & 1 ? "yes" : "no", (ent.bones_seen & 6) == 6 ? "yes" : "no", (ent.bones_seen & 24) == 24 ? "yes" : ent.bones_seen & 24 ? "one" : "no");
	ent.bones_seen = 0;
	ent.n = ent.n_none = ent.n_busy = ent.n_fail = ent.n_over = ent.n_ms = 0; ent.c_gbuf = ent.c_shadow = ent.c_rigid = ent.c_corners = 0; ent.ms = 0;
}

static void ent_shutdown()
{
	std::lock_guard<std::mutex> lock(ent.m);
	for (int i = 0; i < 500 && av.busy; ++i) Sleep(10);
	ent_retire(0);
	for (auto &e : ent.graveyard) e.second->Release();
	ent.graveyard.clear();
	const auto rel = [](auto *&p) { if (p) { p->Release(); p = nullptr; } };
	rel(ent.rs); rel(ent.pso_head); rel(ent.pso_skin); rel(ent.pso_body); rel(ent.av_buf); ent.av_is.reset(); ent.av_at = 0; for (auto &a : ent.alloc) rel(a); rel(ent.list); rel(ent.fence);
	for (auto &h : ent.heads) rel(h); rel(ent.headread); rel(ent.body); rel(ent.inst); rel(ent.qread); rel(ent.qh); rel(ent.dev);
	for (auto &p : ent.past) p.ok = false;
	ent_leave(); ent.size = 0;
	ent.rel.clear(); ent.along = ent.apart = 0; ent.vehicle = false;
	ent.draws.clear(); ent.movable.clear(); ent.slot = 0; ent.fv = 0; memset(ent.slot_fv, 0, sizeof(ent.slot_fv)); ent.dead = false; ent.want = 0; ent.logged = false;
}
