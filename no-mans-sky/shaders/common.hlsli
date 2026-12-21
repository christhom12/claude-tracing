// Shared by all passes. One descriptor layout for everything (src/gpu.hpp makes it).
#define SKY 1e30
struct params_t
{
	uint4 o0;            // byte offsets in the game's camera block: inverse projection, inverse view, view position, clip planes
	uint4 o1;            // sun direction, sun colour, previous view-projection, view-projection
	uint4 o2;            // jitter, anti-aliasing index, frame number, number of instances
	uint2 size; uint2 half_size;
	float ao_radius, ao_strength, sun_angle, sun_range;
	uint ao_rays, sun_rays, ao_mode, sun_on;
	float blur_plane, blur_normal, history, bias;
	uint step, debug_view, alpha_on, has_orig;
	float ao_power, fade_start, sun_strength, lod_reach;
	float lamp_size, lamp_clear, lamp_strength; uint lamp_rays;
	float vol_density, vol_range, vol_aim, vol_strength;
	uint vol_steps, vol_on; float vol_lamps, lod_drop;
	uint4 o3;            // probe blend, place of the near probe, inverse world-up, render offset
	uint gi_mode, gi_flags, gi_near, refl_on;
	float gi_range, gi_strength, gi_sky, gi_cap;
	float gi_radius, gi_clamp, cell, refl_rough;
	float refl_tail, refl_strength, refl_range, glow_strength;
	uint fog_steps; float fog_shadow, fog_range, smoke_shadow;
	float glow_keep; uint known; float relief, relief_reach;
	uint4 o4;            // places in the game's constants: the planet you are at, the list of planets, the heights where its fog fades; 1 ground is drawn | 2 planets for rays
	float snap, snap_far, lamp_carry, lamp_carry_clear;
};
[[vk::binding(0, 0)]] RaytracingAccelerationStructure scene;
[[vk::binding(1, 0)]] ConstantBuffer<params_t> P;
[[vk::binding(2, 0)]] RWByteAddressBuffer cam;
[[vk::binding(3, 0)]] RWByteAddressBuffer recs;     // one 128-byte record per instance, see src/scene.hpp
[[vk::binding(4, 0)]] RWByteAddressBuffer stats;
[[vk::binding(5, 0)]] Texture2D<float4> t0;
[[vk::binding(6, 0)]] Texture2D<float4> t1;
[[vk::binding(7, 0)]] Texture2D<float4> t2;
[[vk::binding(8, 0)]] Texture2D<float4> t3;
[[vk::binding(9, 0)]] Texture2D<uint4> tu;
[[vk::binding(17, 0)]] SamplerState lin;
[[vk::binding(0, 1)]] Texture2D<float4> tex[4096];

static const uint BOUNDS = 32768 * 128, MARKS = BOUNDS + 65536 * 32;      // MARKS: per record, how often the eye met it where the picture shows something farther (low half), and where it fits
//      // behind the records: how large each mesh is, 32 bytes each (shaders/measure.hlsl)
// Detail by distance. Reach: what is far away gets longer rays, so hills shade each other where a few metres would be less than a pixel.
float reach_at(float base, float far_) { return max(base, far_ * P.lod_reach); }
float num(uint u) { return asfloat(u >> 31 ? u & 0x7FFFFFFF : ~u); }
// Is a thing so small from here that it can't be noticed? scale: how much smaller than the limit still counts
bool tiny(uint slot, float4 r0, float4 r1, float4 r2, float3 from, float limit)
{
	if (limit <= 0 || !slot) return false;
	uint3 a = recs.Load3(BOUNDS + slot * 32), b = recs.Load3(BOUNDS + slot * 32 + 12); if (!a.x || !b.x) return false;
	float3 lo = float3(num(~a.x), num(~a.y), num(~a.z)), hi = float3(num(b.x), num(b.y), num(b.z)), c = (lo + hi) * 0.5, h = (hi - lo) * 0.5;
	float3 m = float3(dot(r0, float4(c, 1)), dot(r1, float4(c, 1)), dot(r2, float4(c, 1))), x = float3(dot(abs(r0.xyz), h), dot(abs(r1.xyz), h), dot(abs(r2.xyz), h));
	return length(x) * 2 < limit * max(distance(m, from) - length(x), 0);
}
float4 c4(uint o) { return asfloat(cam.Load4(o)); }
// the game's matrices lie in memory column after column
float4 mulc(uint o, float4 v) { return c4(o) * v.x + c4(o + 16) * v.y + c4(o + 32) * v.z + c4(o + 48) * v.w; }
// behind the game's numbers (shaders/origin.hlsl): how far the world moved this frame and in all, frames the light store keeps, frames since it moved; then the last 64 frames
static const uint MOVED = 4096, CROWD_OFF = 4096 + 1152;      // CROWD_OFF: the offset the game adds to plants and rocks, and whether it is known
float3 moved_now() { return c4(MOVED).xyz; }
float light_holds() { return asfloat(cam.Load(MOVED + 40)); }      // 1 the sun is as it was a frame ago, 0 nothing is
float3 moved_all() { return c4(MOVED + 16).xyz; }
float3 eye_was() { return c4(MOVED + 48).xyz; }      // where the eye was a frame ago, told in this frame's places
float fast_now() { return asfloat(cam.Load(MOVED + 32)); }      // metres per frame, smoothed
float3 eye() { return c4(P.o0.z).xyz; }
float3 sun() { return -c4(P.o1.x).xyz; }
// world position of a pixel, the way the game's own lighting pass finds it; depth01 is its linear depth
float3 ray_dir(float2 uv)
{
	float2 ndc = float2(uv.x, 1 - uv.y) * 2 - 1;
	float4 v = mulc(P.o0.x, float4(ndc, 0, 1)); v /= abs(v.z);
	float3 d = v.xyz * c4(P.o0.w).y;
	return c4(P.o0.y).xyz * d.x + c4(P.o0.y + 16).xyz * d.y + c4(P.o0.y + 32).xyz * d.z;    // times depth01: metres from the eye
}
float3 oct(float2 e)
{
	float2 p = e * 2 - 1; float3 n = float3(p, 1 - abs(p.x) - abs(p.y));
	if (n.z < 0) n.xy = (1 - abs(n.yx)) * float2(e.x >= 0.5 ? 1 : -1, e.y >= 0.5 ? 1 : -1);
	return normalize(n);
}
// a normal in 32 bits that is never NaN as a float
uint packed(float3 n) { n /= abs(n.x) + abs(n.y) + abs(n.z); float2 p = n.z >= 0 ? n.xy : (1 - abs(n.yx)) * float2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1); uint2 q = uint2(saturate(p * 0.5 + 0.5) * 32766); return q.x | q.y << 15; }
float3 unpacked(float f) { uint v = asuint(f); return oct(float2(v & 32767, v >> 15 & 32767) / 32766); }
uint pcg(inout uint s) { s = s * 747796405u + 2891336453u; uint w = ((s >> ((s >> 28) + 4)) ^ s) * 277803737u; return (w >> 22) ^ w; }
float rnd(inout uint s) { return (pcg(s) >> 8) * 5.9604645e-8; }
float3x3 frame_of(float3 n)
{
	float s = n.z >= 0 ? 1 : -1, a = -1 / (s + n.z), b = n.x * n.y * a;
	return float3x3(float3(1 + s * n.x * n.x * a, s * b, -s * n.x), float3(b, s + n.y * n.y * a, -n.y), n);
}

// Was this the same spot of the same surface a frame ago? 1: it stands still in the world, 2: it moves along with you (cockpit, ship, what you carry), 0: no
uint same_spot(float3 p, float3 n, float far_, float3 was, float3 n_was, bool slides, float tight)
{
	if (dot(n, n_was) < 0.8) return 0; float off = abs(dot(n, was - p)); if (off < tight * far_ + 0.01 || (slides && off < 0.25)) return 1;
	float3 e = p - eye(), f = was - eye_was(); return far_ < 60 && distance(eye(), eye_was()) > 0.02 && distance(e, f) < 0.04 * far_ + 0.03 ? 2 : 0;
}
// a ray that would leave through the surface itself is turned back over it: the picture's normals have bumps that the geometry hasn't
float3 lift(float3 d, float3 face) { float c = dot(d, face); return c >= 0.03 ? d : normalize(d + face * (0.03 - c + max(-c, 0))); }

// ---- rays ----
uint idx(uint64_t ib, uint kind, uint i)      // 0: 32 bits, 1: 16 bits, 8: the corners lie in order, without a list
{
	if (kind & 8) return i;
	if (!kind) return vk::RawBufferLoad<uint>(ib + i * 4);
	uint w = vk::RawBufferLoad<uint>(ib + (i >> 1) * 4); return i & 1 ? w >> 16 : w & 0xFFFF;
}
uint64_t u64(uint2 v) { return (uint64_t)v.y << 32 | v.x; }
// leaves and grates: is there something at this spot of the triangle? The same texture and limit as in the game.
bool solid(uint inst, uint prim, float2 bc, float mip = 1)
{
	uint b = inst * 128;
	uint4 a = recs.Load4(b + 64), c = recs.Load4(b + 80);     // index address, uv address | texture, flags, uv stride, alpha limit
	if (c.x >= 4096) return true;
	uint64_t ib = u64(a.xy), ub = u64(a.zw); uint kind = c.y & 9;
	float2 uv = 0; float w[3] = { 1 - bc.x - bc.y, bc.x, bc.y };
	for (uint k = 0; k < 3; ++k)
	{
		uint64_t at = ub + idx(ib, kind, prim * 3 + k) * c.z;
		float2 t;
		if (c.y & 2) t = vk::RawBufferLoad<float2>(at); else { uint h = vk::RawBufferLoad<uint>(at); t = float2(f16tof32(h & 0xFFFF), f16tof32(h >> 16)); }
		uv += t * w[k];
	}
	return tex[NonUniformResourceIndex(c.x)].SampleLevel(lin, uv, mip).a >= asfloat(c.w);
}
float3 corner(uint64_t at, uint form) { if (form) return vk::RawBufferLoad<float3>(at); uint2 h = vk::RawBufferLoad<uint2>(at, 4); return float3(f16tof32(h.x & 0xFFFF), f16tof32(h.x >> 16), f16tof32(h.y & 0xFFFF)); }
// the face of a triangle in the world, turned towards d; 0 if the mesh's corners aren't known
float3 face_of(uint inst, uint prim, float3x4 w, float3 d)
{
	uint b = inst * 128; uint4 m0 = recs.Load4(b + 64), m1 = recs.Load4(b + 80), m2 = recs.Load4(b + 104); if (!(m2.x | m2.y)) return 0;
	uint64_t ib = u64(m0.xy), vb = u64(m2.xy); uint kind = m1.y & 9; uint3 k = uint3(idx(ib, kind, prim * 3), idx(ib, kind, prim * 3 + 1), idx(ib, kind, prim * 3 + 2));
	float3 a = corner(vb + k.x * m2.z, m2.w), e1 = corner(vb + k.y * m2.z, m2.w) - a, e2 = corner(vb + k.z * m2.z, m2.w) - a;
	float3 n = cross(mul((float3x3)w, e1), mul((float3x3)w, e2)); float l = length(n); if (!(l > 0)) return 0; n /= l; return dot(n, d) > 0 ? -n : n;
}
// distance to the first thing in the way, -1 if nothing
float trace_ray(float3 o, float3 d, float tmin, float tmax, uint mask, uint flags, out uint inst)
{
	RayDesc r; r.Origin = o; r.Direction = d; r.TMin = tmin; r.TMax = tmax;
	RayQuery<RAY_FLAG_NONE> q;
	q.TraceRayInline(scene, flags, mask, r);
	while (q.Proceed())
		if (!P.alpha_on || solid(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics(), 1 + clamp(log2(1 + q.CandidateTriangleRayT() * 0.02), 0, 3))) q.CommitNonOpaqueTriangleHit();
	inst = 0xFFFFFFFF;
	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return -1;
	inst = q.CommittedInstanceID();
	return q.CommittedRayT();
}
