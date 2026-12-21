// FC6 RTGI: re-skins what FC6 drew this frame (people, animals, vehicles, held items, moving props) into one
// triangle list, for a small ray-tracing scene of everything FC6 leaves out of its own (src/entities.hpp).
//
// Works like FC6's own vertex shaders (1,530 of them share one root signature and this recipe):
//   position = CS_Position.xyz * geometry[1].y + geometry[1].x
//   bones    = 3 float4 rows per bone, indices from CS_BlendIndices (or CS_Position.w & 255 with one bone per vertex)
//   world    = transform rows 0..2 (3x4) + transform[4].xyz (the low part of a split-precision position)
// FC6's constant buffers are read through its own descriptor table (root parameter 1: b0..b14).
//
// The viewport (always b0): view-projection in rows 20..23, camera position = rows 35 + 37.
//
//   ent_head   writes each draw's world position to g_head (used to find the same object drawn twice, and read back)
//   ent_skin   writes three corners per triangle: now (g_pos) and last frame (g_prev), relative to c_origin.
//              The first 3 corners are no triangle: g_prev starts with [0] how much larger the first-person view (arms,
//              weapon) is drawn than the main view (0 = none), [4] last frame's, [8] last frame's camera relative to
//              c_origin, [20] its direction. Arms and weapon stay where they really are; the lowest bit of g_prev's x
//              marks them (y's: fur), and p1_gi.hlsl's as_shown moves them to where the picture shows them.
//              Many of FC6's shaders (most weapons) get no matrices of the last frame. Then the last build's own result
//              is used: the copy of the same mesh that was nearest.
//              A dropped draw gets NaN positions: such triangles are left out of the BVH.

struct cb_block { float4 v[768]; };
ConstantBuffer<cb_block> g_cb[15] : register(b0, space1);

cbuffer SkinDraw : register(b0)
{
	uint c_count;        // corners
	uint c_first;        // first index
	int  c_voffset;      // base vertex
	uint c_out;          // first output corner
	uint c_mode;         // 0 rigid, 1 one bone, 2 four weights, 3 eight | 0x10 32-bit indices | 0x20 last frame's transform
	                     // known | 0x40 last frame's bones known | 0x80 drop if an earlier draw has the same mesh at the same place
	                     // | 0x100 its pixel shader cuts holes (cards: hair, straps, lenses) | 0x200 fur (the picture shows its shells, a few cm above this skin) | draws this frame << 16
	uint c_regs;         // transform | geometry << 8 | bones << 16 | last frame's transform << 24
	uint c_regs2;        // last frame's bones | weight format << 8 | index format << 12 (0 = 8 bit, 1 = 16 bit, 2 = 32 bit / float, 3 = 8 bit BGRA)
	uint c_pstride;
	uint c_poff;         // CS_Position's offset (the low bits of the buffer addresses are folded in here)
	uint c_sstride;
	uint c_woff0, c_ioff0, c_woff1, c_ioff1;
	uint c_iboff;        // byte offset of index 0 in g_ib
	uint c_draw;         // this draw's slot in g_head
	float3 c_origin;
	uint c_key;          // names the mesh
	float3 c_pcam;       // last frame's camera, relative to c_origin
	float c_focal;       // the main view's focal length (length of its projection's first row); 0 = don't correct
	float3 c_pfwd;       // last frame's view direction
	uint c_h0;           // the draws of this mesh in the last build: first,
	float3 c_hshift;     // (the last build's origin minus this one's)
	uint c_hn, c_hout;   // how many (0 = none), first corner
	uint c_b0, c_b1, c_b2, c_b3;   // the player's: where its main bones are among the mesh's, 8 bit each (avatar.hpp's parts; 255 = not there), 0x100 in c_b3 = some are
};

ByteAddressBuffer g_vb : register(t0);     // stream with CS_Position
ByteAddressBuffer g_sb : register(t1);     // stream with the weights and bone indices
ByteAddressBuffer g_ib : register(t2);
ByteAddressBuffer g_hpos : register(t3);   // g_pos and g_head of the last frame
ByteAddressBuffer g_hhead : register(t4);
RWByteAddressBuffer g_pos : register(u0);
RWByteAddressBuffer g_prev : register(u1);
RWByteAddressBuffer g_head : register(u2);

static const uint HEADK = 2048 * 32;   // g_head: the first-person scale this frame, [4] which of the player's bones follow, [16] they: 3 float4 rows each

float4 cb(uint reg, uint row) { return g_cb[reg].v[row]; }

float3 to_world(uint reg, float3 p)
{
	const float4 r0 = cb(reg, 0), r1 = cb(reg, 1), r2 = cb(reg, 2);
	const float3 lo = cb(reg, 4).xyz;
	// origin first: the big numbers cancel before the small ones are added
	const float3 t = (float3(r0.w, r1.w, r2.w) - c_origin) + lo;
	return float3(dot(r0.xyz, p), dot(r1.xyz, p), dot(r2.xyz, p)) + t;
}

uint load8(ByteAddressBuffer b, uint a) { return (b.Load(a & ~3u) >> ((a & 3) * 8)) & 255; }
uint load16(ByteAddressBuffer b, uint a) { return (b.Load(a & ~3u) >> ((a & 2) * 8)) & 65535; }
int s16(uint v) { return (int)(v << 16) >> 16; }

float4 weights(uint a, uint fmt)
{
	if (fmt == 2) return asfloat(g_sb.Load4(a));
	if (fmt == 1) return float4(load16(g_sb, a), load16(g_sb, a + 2), load16(g_sb, a + 4), load16(g_sb, a + 6)) / 65535.0;
	const float4 w = float4(load8(g_sb, a), load8(g_sb, a + 1), load8(g_sb, a + 2), load8(g_sb, a + 3)) / 255.0;
	return fmt == 3 ? w.zyxw : w;   // 3 = stored as BGRA
}
uint4 bone_ids(uint a, uint fmt)
{
	if (fmt == 2) return g_sb.Load4(a);
	if (fmt == 1) return uint4(load16(g_sb, a), load16(g_sb, a + 2), load16(g_sb, a + 4), load16(g_sb, a + 6));
	return uint4(load8(g_sb, a), load8(g_sb, a + 1), load8(g_sb, a + 2), load8(g_sb, a + 3));
}

// FC6 pairs weight x with index z and z with x (its shaders read the indices as BGRA)
void add_bones(uint reg, uint4 bzyx, float4 w, inout float4 m0, inout float4 m1, inout float4 m2)
{
	const uint4 b = bzyx.zyxw;
	[unroll] for (uint i = 0; i < 4; ++i)
	{
		const uint r = min(b[i], 255u) * 3;
		m0 += cb(reg, r) * w[i]; m1 += cb(reg, r + 1) * w[i]; m2 += cb(reg, r + 2) * w[i];
	}
}

// What FC6's own animation does with the player right now: the bones of the arms and legs it draws, for the body that casts
// the shadow (avatar.hpp). World axes, from the player's place.
void hand_on_bones(float3 at)
{
	const float3 e = at - ((cb(0, 35).xyz - c_origin) + cb(0, 37).xyz);
	if (dot(e.xy, e.xy) > 0.5 * 0.5 || e.z > -0.5 || e.z < -2.2) return;   // someone else with such clothes
	const uint t = c_regs & 255, rb = (c_regs >> 16) & 255, b[4] = { c_b0, c_b1, c_b2, c_b3 };
	uint side = 0;
	if ((c_b0 & 255) == 254)   // a bare arm, both sides have the same size: the elbow fits only one
	{
		const uint u = ((c_b0 >> 8) & 255) * 3, f = ((c_b0 >> 24) & 255) * 3; const float4 l = float4(-0.419, 0.009, 1.238, 1);
		side = length(float3(dot(cb(rb, u) - cb(rb, f), l), dot(cb(rb, u + 1) - cb(rb, f + 1), l), dot(cb(rb, u + 2) - cb(rb, f + 2), l))) > 0.01 ? 1 : 0;
	}
	const float3x3 r = float3x3(cb(t, 0).xyz, cb(t, 1).xyz, cb(t, 2).xyz);
	[loop] for (uint i = 0; i < 13; ++i)
	{
		const uint s = (b[i >> 2] >> ((i & 3) * 8)) & 255;
		if (s >= 254) continue;
		const float3x4 m = mul(r, float3x4(cb(rb, s * 3), cb(rb, s * 3 + 1), cb(rb, s * 3 + 2)));
		const uint o = HEADK + 16 + (i + side) * 48;
		g_head.Store4(o, asuint(m[0])); g_head.Store4(o + 16, asuint(m[1])); g_head.Store4(o + 32, asuint(m[2]));
		g_head.InterlockedOr(HEADK + 4, 1u << (i + side));
	}
}

[numthreads(1, 1, 1)]
void ent_head(uint3 id : SV_DispatchThreadID)
{
	const uint t = c_regs & 255;
	const float4 r0 = cb(t, 0), r1 = cb(t, 1), r2 = cb(t, 2);
	const float k = length(cb(0, 20).xyz) / max(c_focal, 1e-6);
	g_head.Store4(c_draw * 32 + 16, uint4(asuint(k), 0xffffffff, 0, 0));   // + lowest and highest corner (see ent_skin), corners left out
	if (!(c_mode & 0x80) && c_focal > 0 && length(cb(0, 23).xyz) > 0.5 && abs(k - 1) > 0.005 && k > 0.2 && k < 5) g_head.InterlockedMax(HEADK, asuint(k));
	const float3 at = (float3(r0.w, r1.w, r2.w) - c_origin) + cb(t, 4).xyz;
	g_head.Store4(c_draw * 32, uint4(asuint(at), c_key));
	if (c_b3 & 0x100) hand_on_bones(at);
}

uint vertex_of(uint corner)
{
	const uint n = c_first + corner;
	const uint ix = (c_mode & 0x10) ? g_ib.Load(c_iboff + n * 4) : load16(g_ib, c_iboff + n * 2);
	return (uint)((int)ix + c_voffset);
}
float3 local_at(uint corner)
{
	const uint2 raw = g_vb.Load2(c_poff + vertex_of(corner) * c_pstride);
	const float4 gs = cb((c_regs >> 8) & 255, 1);
	return float3(s16(raw.x & 65535), (int)raw.x >> 16, s16(raw.y & 65535)) * gs.y + gs.x;
}

[numthreads(64, 1, 1)]
void ent_skin(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= c_count) return;
	const uint o = (c_out + id.x) * 12;
	bool drop = false;
	if ((c_mode & 0x80) && WaveIsFirstLane())   // the same for every corner of the draw
	{
		const float3 me = asfloat(g_head.Load3(c_draw * 32));
		for (uint k = 0; k < c_draw && !drop; ++k)
		{
			const uint4 h = g_head.Load4(k * 32);
			const float3 e = abs(asfloat(h.xyz) - me);
			drop = h.w == c_key && max(e.x, max(e.y, e.z)) < 0.01;
		}
	}
	const float kw = asfloat(g_head.Load(HEADK)), k = asfloat(g_head.Load(c_draw * 32 + 16));
	const float3 at = asfloat(g_head.Load3(c_draw * 32));
	// FC6 draws some parts of arms and weapon twice, with their own view and with the main one: the first is what the
	// picture shows. Two triangles in one place would be found by turns, one marked, one not.
	if (!(c_mode & 0x80) && kw > 0 && abs(k / kw - 1) >= 0.005 && WaveIsFirstLane())
		for (uint j = 0; j < c_mode >> 16 && !drop; ++j)
		{
			const uint4 h = g_head.Load4(j * 32);
			const float3 e = abs(asfloat(h.xyz) - at);
			drop = h.w == c_key && max(e.x, max(e.y, e.z)) < 0.01 && abs(asfloat(g_head.Load(j * 32 + 16)) / kw - 1) < 0.005;
		}
	if (WaveReadLaneFirst(drop))
	{
		g_pos.Store3(o, uint3(0x7fc00000, 0x7fc00000, 0x7fc00000)); g_prev.Store3(o, uint3(0, 0, 0));
		return;
	}
	const bool close = length(at - c_pcam) < 3;
	if ((c_mode & 0x100) && close)
	{
		// Cards with holes would cast the shadow of the whole card: a box in the air. Cloth with such a material is a fine mesh.
		const uint f = id.x / 3 * 3;
		const float3 a = local_at(f), b = local_at(f + 1), c = local_at(f + 2);
		if (max(length(a - b), max(length(b - c), length(c - a))) > 0.08)
		{
			g_pos.Store3(o, uint3(0x7fc00000, 0x7fc00000, 0x7fc00000)); g_prev.Store3(o, uint3(0, 0, 0));
			g_head.InterlockedAdd(c_draw * 32 + 28, 1);
			return;
		}
	}
	const uint v = vertex_of(id.x);

	const uint pa = c_poff + v * c_pstride;
	const uint2 raw = g_vb.Load2(pa);
	const float3 p = local_at(id.x);

	const uint mode = c_mode & 3;
	float4 m0 = float4(1, 0, 0, 0), m1 = float4(0, 1, 0, 0), m2 = float4(0, 0, 1, 0);
	float4 q0 = m0, q1 = m1, q2 = m2;
	const uint rb = (c_regs >> 16) & 255, rp = (c_mode & 0x40) ? (c_regs2 & 255) : rb;
	if (mode == 1)
	{
		const uint r = ((raw.y >> 16) & 255) * 3;
		m0 = cb(rb, r); m1 = cb(rb, r + 1); m2 = cb(rb, r + 2);
		q0 = cb(rp, r); q1 = cb(rp, r + 1); q2 = cb(rp, r + 2);
	}
	else if (mode >= 2)
	{
		const uint wf = (c_regs2 >> 8) & 15, bf = (c_regs2 >> 12) & 15, s = v * c_sstride;
		m0 = m1 = m2 = q0 = q1 = q2 = 0;
		const float4 w0 = weights(s + c_woff0, wf);
		const uint4 b0 = bone_ids(s + c_ioff0, bf);
		add_bones(rb, b0, w0, m0, m1, m2); add_bones(rp, b0, w0, q0, q1, q2);
		if (mode == 3)
		{
			const float4 w1 = weights(s + c_woff1, wf);
			const uint4 b1 = bone_ids(s + c_ioff1, bf);
			add_bones(rb, b1, w1, m0, m1, m2); add_bones(rp, b1, w1, q0, q1, q2);
		}
	}
	const float4 h = float4(p, 1);
	const uint tr = c_regs & 255, tp = (c_mode & 0x20) ? (c_regs >> 24) : tr;
	float3 now = to_world(tr, float3(dot(m0, h), dot(m1, h), dot(m2, h)));
	float3 was = to_world(tp, float3(dot(q0, h), dot(q1, h), dot(q2, h)));
	if (!all(abs(now) < 100000)) { now = asfloat(uint3(0x7fc00000, 0x7fc00000, 0x7fc00000)); was = 0; }
	else if (!all(abs(was - now) < 5)) was = now;   // just appeared, or jumped
	const uint prevs = (c_mode & 0x20 ? 1 : 0) | (c_mode & 0x40 || mode == 0 ? 2 : 0);   // what FC6 tells about the last frame
	uint near = 0;
	if (c_hn && prevs != 3)
	{
		if (c_hn > 1 && WaveIsFirstLane())
		{
			const float3 me = asfloat(g_head.Load3(c_draw * 32));
			float best = 1e30;
			for (uint j = 0; j < c_hn; ++j)
			{
				const float3 e = asfloat(g_hhead.Load3((c_h0 + j) * 32)) + c_hshift - me;
				if (dot(e, e) < best) { best = dot(e, e); near = j; }
			}
		}
		near = WaveReadLaneFirst(near);
		const float3 h3 = asfloat(g_hpos.Load3((c_hout + near * c_count + id.x) * 12)) + c_hshift;
		if (all(abs(h3 - now) < 5)) was = h3;
	}
	const bool held = !(c_mode & 0x80) && kw > 0 && abs(k / kw - 1) < 0.005;
	if (id.x == 0)
	{
		const float kp = asfloat(g_hhead.Load(HEADK));
		g_prev.Store(0, asuint(kw)); g_prev.Store(4, asuint(kp > 0 ? kp : kw));
		g_prev.Store3(8, asuint(c_pcam)); g_prev.Store3(20, asuint(c_pfwd));
	}
	if (close && all(abs(now) < 100))   // how tall it is, for the log and the player's body (src/entities.hpp)
	{
		const uint z = (uint)((now.z + 200) * 1024), lo = WaveActiveMin(z), hi = WaveActiveMax(z);
		if (WaveIsFirstLane()) { uint was_; g_head.InterlockedMin(c_draw * 32 + 20, lo, was_); g_head.InterlockedMax(c_draw * 32 + 24, hi, was_); }
	}
	g_pos.Store3(o, asuint(now));
	g_prev.Store3(o, uint3((asuint(was.x) & ~1u) | (held ? 1 : 0), (asuint(was.y) & ~1u) | ((c_mode & 0x200) ? 1 : 0), asuint(was.z)));
}

// The player's co-op body: g_vb = its vertices (position, four parts, their weights), g_sb = each part's place in the scene now, then
// the last frame's, 3 float4 rows each, g_ib = its triangles.
float3 placed(float3 p, uint parts, uint w, uint from)
{
	float3 r = 0;
	[unroll] for (uint i = 0; i < 4; ++i)
	{
		const uint a = from + ((parts >> (i * 8)) & 255) * 48; const float4 h = float4(p, 1);
		r += float3(dot(asfloat(g_sb.Load4(a)), h), dot(asfloat(g_sb.Load4(a + 16)), h), dot(asfloat(g_sb.Load4(a + 32)), h)) * (((w >> (i * 8)) & 255) / 255.0);
	}
	return r;
}
[numthreads(64, 1, 1)]
void ent_body(uint3 id : SV_DispatchThreadID)
{
	if (id.x >= c_count) return;
	const uint a = g_ib.Load(id.x * 4) * 20, o = (c_out + id.x) * 12;
	const float3 p = asfloat(g_vb.Load3(a)); const uint2 w = g_vb.Load2(a + 12);
	g_pos.Store3(o, asuint(placed(p, w.x, w.y, 0)));
	g_prev.Store3(o, asuint(placed(p, w.x, w.y, 16 * 48)) & uint3(~1u, ~0u, ~0u));   // the lowest bit: held things
}
