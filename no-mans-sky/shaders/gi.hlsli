// Bounce light and reflections: what all their passes share.
// What a ray meets is looked up in this order: the finished picture, if the spot is in sight; the light store in the world, if it was in sight before;
// else it is lit here: the game's own texture map, a ray to the sun, one lamp, the sky.
#include "lights.hlsli"
[[vk::binding(27, 0)]] Texture2D<float4> albedo;
[[vk::binding(28, 0)]] Texture2D<float4> material;        // x occlusion, y roughness, z metal
[[vk::binding(29, 0)]] Texture2D<float4> env_spec;
[[vk::binding(30, 0)]] Texture2D<float4> env_spec_near;
[[vk::binding(31, 0)]] Texture2D<float4> env_diff;
[[vk::binding(32, 0)]] Texture2D<float4> env_diff_near;
[[vk::binding(33, 0)]] Texture2D<float4> picture;         // last frame's light: the surroundings, sun, lamps, bounces
[[vk::binding(34, 0)]] RWByteAddressBuffer store;         // the light store: 32 bytes per cell
[[vk::binding(35, 0)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> resA[2];    // where the light comes from, weight     (0 this frame, 1 last frame)
[[vk::binding(36, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> resB[2];    // the light, how many samples it stands for
[[vk::binding(37, 0)]] [[vk::image_format("rgba32ui")]] RWTexture2D<uint4> resC[2];    // normal there, number, the two random numbers, kind (1 a ray found it, 2 sky)
[[vk::binding(38, 0)]] [[vk::image_format("rg32ui")]] RWTexture2D<uint2> moved[3];     // ReSTIR PT: this pixel's path at its partners
[[vk::binding(39, 0)]] [[vk::image_format("r16f")]] RWTexture2D<float> spread_of;      // ReSTIR PT: share of the neighbourhood that holds the same sample
[[vk::binding(40, 0)]] Texture2D<float4> gnormal;         // the game's normals; in z how much the bare material mirrors
static const float PI = 3.14159265;
#define GI_ENV 1u
#define GI_LAMPS 2u
#define GI_MAPS 4u
float lum(float3 c) { return dot(c, float3(0.2627, 0.678, 0.0593)); }
bool bad(float3 c) { return !all(isfinite(c)); }

// ---- the game's surroundings ----
float2 env_uv(float3 d)
{
	d = mulc(P.o3.z, float4(d, 0)).xyz; float k = 1 + abs(d.z); float2 u = d.xy / k * 0.5 + 0.5; u.y = 1 - u.y;
	u.x = d.z < 0 ? u.x * 0.5 : 1 - u.x * 0.5; return u;
}
float2 env_mix(float3 p)
{
	float4 b = c4(P.o3.x); if (b.x <= 0) return float2(0, 1); if (b.y <= 0) return float2(1, 0);
	float w = smoothstep(b.z - b.w, b.z + b.w, distance(c4(P.o3.y).xyz, p)); return float2(b.x * (1 - w), b.y * w);
}
float3 env_of(Texture2D<float4> far_, Texture2D<float4> near_, float3 d, float3 p, float level)
{
	if (!(P.gi_flags & GI_ENV)) return 0;
	float2 u = env_uv(d), m = env_mix(p); return near_.SampleLevel(lin, u, level).rgb * m.x + far_.SampleLevel(lin, u, level).rgb * m.y;
}

// the game dims its surroundings by which way a surface faces: all of it from above, 0.57 from the side
float facing(float3 n) { if (!(P.gi_flags & GI_ENV)) return 1; float u = saturate(mulc(P.o3.z, float4(n, 0)).y * 0.5 + 0.5), d = 1 - u; d *= d; return lerp(1, d * d + u * u, 0.625); }
// how much a surface that isn't metal mirrors when looked at straight
float bare(uint2 px) { float x = ((uint)(gnormal[px].z * 1023 + 0.5) & 63) / 63.0; return 0.16 * x * x; }

// ---- the light store ----
static const uint CELLS = 1u << 20;
uint cell_of(float3 p, float3 n, out uint key)
{
	float size = max(P.cell, distance(p, eye()) * 0.015); uint level = (uint)ceil(log2(size * 16)); size = exp2((float)level) / 16;
	bool along = fast_now() > 0.35 && distance(p, eye()) < 30;      // flying: what is this near flies along
	int3 c = (int3)floor((p + n * size * 0.1 - (along ? eye() : c4(P.o3.w).xyz + moved_all())) / size); if (along) level += 40; float3 a = abs(n); uint side = a.x > a.y && a.x > a.z ? (n.x > 0 ? 0 : 1) : a.y > a.z ? (n.y > 0 ? 2 : 3) : n.z > 0 ? 4 : 5;
	uint h = (uint)c.x * 73856093u ^ (uint)c.y * 19349663u ^ (uint)c.z * 83492791u ^ (level * 6 + side) * 2654435761u;
	uint s = h; pcg(s); key = pcg(s) | 1; return (h ^ h >> 16) & (CELLS - 1);
}
bool store_read(float3 p, float3 n, out float3 c, inout uint s)
{
	uint key, at = cell_of(p, n, key); c = 0;
	for (uint k = 0; k < 4; ++k)
	{
		uint o = (at + k & CELLS - 1) * 32; if (store.Load(o) != key) continue;
		uint3 v = store.Load3(o + 20); float have = f16tof32(v.y >> 16); if (have < 1) return false;
		if (P.o2.z - v.z > 8 && rnd(s) < 0.06) return false;      // out of view: looked at again now and then, as the sun moves on and doors open
		c = float3(f16tof32(v.x & 0xFFFF), f16tof32(v.x >> 16), f16tof32(v.y & 0xFFFF)); return true;
	}
	return false;
}
void store_add(float3 p, float3 n, float3 c)
{
	if (bad(c)) return;
	uint key, at = cell_of(p, n, key), old, d; uint3 v = (uint3)(clamp(c, 0, 400) * 1024);
	for (uint k = 0; k < 4; ++k)
	{
		uint o = (at + k & CELLS - 1) * 32; store.InterlockedCompareExchange(o, 0, key, old);
		if (old && old != key) continue;
		store.InterlockedAdd(o + 4, v.x, d); store.InterlockedAdd(o + 8, v.y, d); store.InterlockedAdd(o + 12, v.z, d); store.InterlockedAdd(o + 16, 1, d); return;
	}
}

// the same a little beside the spot, another place every time: the cells' borders blur instead of standing in the picture
bool store_look(float3 p, float3 n, out float3 c, inout uint s)
{
	float size = max(P.cell, distance(p, eye()) * 0.015); float3 j = float3(rnd(s), rnd(s), rnd(s)) - 0.5; j -= n * dot(j, n); uint was = s;
	if (store_read(p + j * size, n, c, s)) return true; return s == was && store_read(p, n, c, s);
}

// ---- what a ray meets ----
struct hit_t { float3 p, n, L; float t; bool sky; };
// was it in sight a frame ago? t1 = the places of that frame
bool on_screen(float3 p, float3 n, out float3 c)
{
	c = 0; float4 q = mulc(P.o1.z, float4(p, 1)); if (q.w <= 0.05) return false;
	float2 uv = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5); if (any(uv < 0) || any(uv >= 1)) return false;
	uint2 px = uv * P.size; float4 g = t1[px]; if (g.w > 1e20) return false; g.xyz += moved_now();
	float far_ = distance(p, eye()); if (distance(g.xyz, p) > 0.015 * far_ + 0.03 || dot(unpacked(g.w), n) < 0.2) return false;
	c = picture[px].rgb; return !bad(c);
}
bool in_sight(float3 p, float3 n, out float3 c)      // also what moves along with you: it was elsewhere in the world then
{
	if (on_screen(p, n, c)) return true; float3 ride = eye() - eye_was(); return dot(ride, ride) > 0.0004 && distance(p, eye()) < 60 && on_screen(p - ride, n, c);
}
float3 sky_light(float3 p, float3 n) { return env_of(env_diff, env_diff_near, n, p, 0) * facing(n); }
float3 light_here(float3 p, float3 n, float3 alb, float far_, inout uint s)      // one look at everything that shines on it
{
	float3 e = sky_light(p, n), to = sun(); float4 sc = c4(P.o1.y); float3 o = p + n * (0.01 + 0.002 * far_); uint i;
	if (sc.w > 0 && any(sc.xyz > 0) && dot(to, to) > 0.5) { to = normalize(to); float c = dot(n, to); if (c > 0 && trace_ray(o, to, 0, P.sun_range, 3, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, i) < 0) e += rec2020(sc.rgb * sc.w) * c / PI; }
	if (P.gi_flags & GI_LAMPS)
	{
		uint pick = 0xFFFFFFFF; float total = 0, mine = 0;
		for (uint w = 0; w < 16; ++w) for (uint b = stats.Load(64 + w * 4); b; b &= b - 1)
		{
			uint k = w * 32 + firstbitlow(b); lamp_t l = lamp_of(k); float3 d = l.pos - p; float v = lamp_at(l, d) * lum(lamp_colour(k)) * saturate(dot(n, normalize(d)));
			total += v; if (v > 0 && rnd(s) * total < v) { pick = k; mine = v; }
		}
		if (pick != 0xFFFFFFFF) { lamp_t l = lamp_of(pick); float3 d = l.pos - p; if (lamp_seen(l, o, s)) e += lamp_colour(pick) * lamp_at(l, d) * saturate(dot(n, normalize(d))) * total / mine / PI; }
	}
	return e * alb;
}
// The first thing a ray meets and the light that comes back from it. rough: how wide the ray is, for the detail of the texture map
hit_t meet(float3 o, float3 d, float reach, uint mask, float rough, inout uint s)
{
	hit_t h; h.p = o + d * 1e4; h.n = -d; h.L = 0; h.t = reach; h.sky = true;
	RayDesc r; r.Origin = o; r.Direction = d; r.TMin = 0; r.TMax = reach;
	RayQuery<RAY_FLAG_NONE> q; q.TraceRayInline(scene, RAY_FLAG_NONE, mask, r);
	while (q.Proceed()) if (!P.alpha_on || solid(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics())) q.CommitNonOpaqueTriangleHit();
	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return h;
	h.sky = false; h.t = q.CommittedRayT(); h.p = o + d * h.t;
	uint b = q.CommittedInstanceID() * 128, prim = q.CommittedPrimitiveIndex(); uint4 m0 = recs.Load4(b + 64), m1 = recs.Load4(b + 80), m2 = recs.Load4(b + 104);
	uint64_t ib = u64(m0.xy), vb = u64(m2.xy); uint kind = m1.y & 9; uint3 k = uint3(idx(ib, kind, prim * 3), idx(ib, kind, prim * 3 + 1), idx(ib, kind, prim * 3 + 2));
	if (m2.x | m2.y)
	{
		float3 a = corner(vb + k.x * m2.z, m2.w), e1 = corner(vb + k.y * m2.z, m2.w) - a, e2 = corner(vb + k.z * m2.z, m2.w) - a; float3x4 w = q.CommittedObjectToWorld3x4();
		float3 n = cross(mul((float3x3)w, e1), mul((float3x3)w, e2)); float l = length(n); if (l > 0) h.n = n / l; if (dot(h.n, d) > 0) h.n = -h.n;
	}
	if (in_sight(h.p, h.n, h.L)) return h;
	bool known = store_look(h.p, h.n, h.L, s); float fine = saturate((0.4 - rough) * 5); if (known && fine <= 0) return h;
	float3 alb = 0.3;
	if ((P.gi_flags & GI_MAPS) && m1.x < 4096)
	{
		float2 bc = q.CommittedTriangleBarycentrics(); float w[3] = { 1 - bc.x - bc.y, bc.x, bc.y }; float2 uv = 0; uint64_t ub = u64(m0.zw);
		for (uint i = 0; i < 3; ++i) { uint64_t at = ub + k[i] * m1.z; float2 t; if (m1.y & 2) t = vk::RawBufferLoad<float2>(at); else { uint v = vk::RawBufferLoad<uint>(at); t = float2(f16tof32(v & 0xFFFF), f16tof32(v >> 16)); } uv += t * w[i]; }
		alb = rec2020(tex[NonUniformResourceIndex(m1.x)].SampleLevel(lin, uv, clamp(log2(1 + h.t * (0.2 + 8 * rough)), 0, 7)).rgb);
		// the store knows the light of a whole patch; in a mirror the texture's own pattern is put back on it
		if (known) { float3 mean = rec2020(tex[NonUniformResourceIndex(m1.x)].SampleLevel(lin, uv, 7).rgb); h.L *= lerp(1, clamp((alb + 0.02) / (mean + 0.02), 0.3, 3), fine); }
	}
	if (known) return h;
	h.L = light_here(h.p, h.n, alb, distance(h.p, eye()), s); h.L *= min(1, most_light() / max(lum(h.L), 1e-6));
	store_add(h.p, h.n, h.L); return h;
}
bool blocked(float3 o, float3 to, float far_)
{
	float3 d = to - o; float l = length(d); uint i; if (l < 0.03) return false;
	return trace_ray(o, d / l, 0, l * 0.995 - 0.01 - 0.001 * far_, 1, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, i) >= 0;
}

// How much of the two lights a surface gives back: without and with mirroring, the way the game does it
struct share { float3 d, s; };
share share_of(float3 base, float4 m, float3 n, float3 p, float f)
{
	share r; r.d = P.gi_mode ? base * (1 - m.z) : 0; r.s = 0; if (!P.refl_on) return r;
	float nv = saturate(dot(n, normalize(eye() - p))); float3 f0 = lerp(f, base, m.z); float4 k = m.y * float4(-1, -0.0275, -0.572, 0.022) + float4(1, 0.0425, 1.04, -0.04); float a = min(k.x * k.x, exp2(-9.28 * nv)) * k.x + k.y; float2 ab = float2(-1.04, 1.04) * a + k.zw;
	float ao = saturate(pow(nv + m.x, exp2(-16 * m.y - 1)) - 1 + m.x); r.s = max(f0 * ab.x + ab.y, 0) * ao * P.refl_strength * saturate((P.refl_rough - m.y) * 8); return r;
}

// ---- places and paths ----
struct place { float3 p, n, o, f; float far_; bool ok; };      // f: the surface itself, without the bumps of its maps
float3 face_at(uint2 px, float4 g, float3 n, float far_)
{
	int k = clamp((int)(16 / max(far_, 1)), 1, 4); float3 x[4]; float w[4]; static const int2 by[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
	for (uint i = 0; i < 4; ++i) { int2 q = clamp((int2)px + by[i] * k, 0, (int2)P.size - 1); float4 h = t0[q]; x[i] = (h.xyz - g.xyz) * (i & 1 ? 1 : -1); w[i] = h.w < 1e20 && any(q != (int2)px) ? dot(x[i], x[i]) : 1e30; }
	if (min(w[0], w[1]) >= 1e30 || min(w[2], w[3]) >= 1e30) return n;
	float3 f = cross(w[0] < w[1] ? x[0] : x[1], w[2] < w[3] ? x[2] : x[3]); float l = length(f); if (!(l > 0)) return n; f /= l; if (dot(f, eye() - g.xyz) < 0) f = -f; return dot(f, n) > 0.35 ? f : n;
}
place place_at(float4 g, uint2 px) { place a; a.ok = g.w < 1e20; a.p = g.xyz; a.n = unpacked(g.w); a.far_ = distance(a.p, eye()); a.f = a.ok ? face_at(px, g, a.n, a.far_) : a.n; a.o = a.p + a.f * P.bias * (0.004 + a.far_ * 0.0012) - (a.p - eye()) / max(a.far_, 1e-3) * P.bias * (0.004 + a.far_ * 0.0012); return a; }
struct path { float3 xs, L; float W, M; uint nx, id, u, kind; };
path load_path(uint set, uint2 g) { float4 a = resA[set][g], b = resB[set][g]; uint4 c = resC[set][g]; path r; r.xs = a.xyz; r.W = a.w; r.L = b.rgb; r.M = b.a; r.nx = c.x; r.id = c.y; r.u = c.z; r.kind = c.w; return r; }
void save_path(uint set, uint2 g, path r) { if (bad(r.L) || bad(r.xs) || !isfinite(r.W)) { r.L = 0; r.W = 0; r.xs = 0; } resA[set][g] = float4(r.xs, min(r.W, 60000)); resB[set][g] = float4(min(r.L, 60000), r.M); resC[set][g] = uint4(r.nx, r.id, r.u, r.kind); }
float3 light_of(float3 n, float3 p, path r) { float3 d = r.xs - p; return r.L * saturate(dot(n, d) / max(length(d), 1e-4)) / PI; }
float3 unpack_n(uint v) { return oct(float2(v & 32767, v >> 15 & 32767) / 32766); }
uint seed_of(uint2 px, uint salt) { uint s = px.x * 1973 + px.y * 9277 + (P.o2.z * 31 + salt) * 26699; pcg(s); s ^= px.y << 16; pcg(s); return s; }
float3 cos_dir(float3 n, float2 u) { float r = sqrt(u.x), v = u.y * 2 * PI; return normalize(mul(float3(r * cos(v), r * sin(v), sqrt(1 - u.x)), frame_of(n))); }
float3 dir_of(place b, uint u) { return lift(cos_dir(b.n, float2(u & 65535, u >> 16) / 65535.0), b.f); }
bool alike(float4 a, float4 b) { if (a.w > 1e20 || b.w > 1e20) return false; float3 n = unpacked(a.w), m = unpacked(b.w); float f = distance(a.xyz, eye()); return dot(n, m) > 0.7 && max(abs(dot(n, b.xyz - a.xyz)), abs(dot(m, b.xyz - a.xyz))) < 0.03 * f + 0.02; }
// where this pixel was last frame
float2 was_at(uint2 px)
{
	float2 uv = (px + 0.5) / P.size, jit = 0; float4 dj = c4(P.o2.x); if (cam.Load(P.o2.y) != 0) jit = float2(dj.z, -dj.w) - float2(dj.x, -dj.y);
	return (uv + t2[px].xy + jit) * P.size;
}
