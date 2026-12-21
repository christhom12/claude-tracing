// FC6 RTGI: ReSTIR GI (diffuse, one bounce per frame, infinite bounces through the feedback loop).
// Runs inside FC6's graphics command list right before its first DispatchRays of the frame: the G-buffer and
// depth are finished and FC6's TLAS is complete there (FC6 is about to trace against it on this queue).
//
//   gi_initial   1 ray per pixel, cosine-weighted from the G-buffer normal. Hybrid: a short screen-space march
//                through this frame's depth first (characters, foliage, fences: not in the BVH), then FC6's TLAS.
//                Hit radiance = last frame's Ray Reconstruction output at the hit, if the hit is on screen and the
//                depth there agrees; otherwise a world-space hash-grid radiance cache. Misses: the sky, from last
//                frame's image if that direction was on screen, else a cache of sky directions.
//   gi_temporal  merges with last frame's reservoir at the reprojected pixel (M capped), rejected on normal/depth
//   gi_spatial   merges 5 neighbours' reservoirs within a radius, then resolves: gi = L cos W / pi
//                (outgoing diffuse = albedo * gi; the albedo is applied at the composite, before RR)
// Characters, vehicles, held items and moving props have their own small ray-tracing scene (entities.hpp: FC6's
// draws, skinned again every frame). Every ray here is also traced against it, and where a pixel shows one of them
// (ent_motion, run first) its rays start on that surface itself: millimetre offsets instead of centimetres and no
// screen march, so a nose shades a cheek. Its motion is known too: history and motion vectors follow it.
// The chosen sample gets a visibility ray from this pixel (g_aop.w bit 1): reused light can be blocked here.
// No Jacobian on reuse: slightly biased.
// The player has no body in FC6 (first person: arms only), so the entity scene gets one (entities.hpp: a posed mesh
// under the camera, instance mask 4; g_aop.w bit 0): it blocks light like any other character. Without an entity
// scene three capsules stand in.
//
// Light from bright surfaces (gi_tiles, gi_cdf, gi_initial): a flashlight's beam lights a small patch, and rays shot at
// random rarely find it. So every pixel also draws candidates from last frame's image, the brighter the likelier,
// weighs them against its own random ray (multiple importance sampling: nothing counts twice) and checks the
// chosen one with a ray. ReSTIR then keeps and shares it like any other sample. When the light itself moves (a beam
// swings, a lamp goes on), tiles notice: their picture no longer agrees with the radiance cache. Pixels lit from there
// drop their history, and kept samples that went dark are looked up again, so bounce light follows within a frame or two.
//
// Light from fire, explosions, sparks and muzzle flashes (p1_fx.hlsl): FC6 draws them as sprites no ray can hit. Their
// glowing spots come as a list; every pixel draws candidates from it and sends one ray to the chosen one. Such a sample
// is a point: its light falls off with the distance squared. It is kept with a negative radiance to tell it apart, and
// its brightness is looked up again every frame, so flickering flames flicker.
//
// Sun shadows (sun_trace, p1_sun.hlsl): FC6's own sun rays don't know the player or anything else that moves. These
// trace toward the same sun (direction and size read from FC6's constants) against the entity scene; the result
// darkens FC6's shadow mask before its lighting reads it.
//
// Ocean reflections (same root signature, run first when on):
//   water_level  finds the sea level from last frame's histogram (rr_prep: heights of the shoreline, where
//                FC6's stencil-marked water meets dry land), smooths it, clears the histogram
//   water_trace  for pixels whose view ray meets the sea plane before the opaque scene: one reflection ray
//                from the sea surface (animated waves, faded into roughness with distance) into FC6's TLAS.
//                Hits on screen take last frame's image; gaps in leaf cards are stepped through; hidden hits
//                use the radiance cache; misses look for far geometry in last frame's depth, then the sky.
//                Writes the hit distance (rr_prep turns it into the reflection's motion) and the roughness.
//
// Hybrid reflections (run before FC6's reflection rays, at FC6's reflection size = half the render size):
//   refl_trace   one GGX-sampled reflection ray per pixel into FC6's TLAS (plus a short march through this frame's
//                depth for characters, which aren't in the TLAS). Where last frame's image shows the hit point
//                (or the sky in that direction), its colour is the reflection: full texture detail and the game's
//                real lighting instead of FC6's one-colour-per-triangle ray shading. Nothing is blurred or
//                accumulated: one exact point per ray, depth-checked, so moved or hidden points are rejected.
//                Hidden and off-screen hits are left to FC6's own ray (a = 0). refl_clean (p1_refl.hlsl) swaps
//                them in, after converting to FC6's encoding (sqrt of exposed radiance: the exposure factor is
//                measured, see g_rcal).

cbuffer GIConstants : register(b0)
{
	row_major float4x4 g_inv_view;
	row_major float4x4 g_inv_proj;
	row_major float4x4 g_view_proj;       // this frame, jittered
	row_major float4x4 g_prev_view_proj;  // last frame, jittered
	float4 g_cam_pos;
	float4 g_size;                        // w, h, 1/w, 1/h
	uint4  g_info;                        // x frame, y parity (current set), z bit 0 = last frame's reservoirs valid, bit 1 = last frame's image valid, bits 2-3 = reflection resolution
	float4 g_params;                      // x ray length, y spatial radius (px), z M cap, w cache cell size at 1 m
	float4 g_water;                       // x time (s), y roughness, z ray length, w sea level set by hand
	uint4  g_winfo;                       // x water mode, y 1 = sea level set by hand, z wave slope (float bits), w 1 = g_wdepth has this frame's water
	float4 g_grid;                        // GI resolution: x, y grid size, z scale (grid / render size), w 1 / scale
	float4 g_aop;                         // ambient occlusion: x radius (m), y radius added per metre of distance, z rays,
	                                      // w flags: 1 = the player blocks light, 2 = visibility ray for reused GI samples,
	                                      // 4 = GI also samples what last frame's image shows brightly lit (gi_tiles),
	                                      // 8 = last frame had glowing effects (g_fx is valid), 16 = effects light the scene
	float4 g_ento;                        // entity scene: xyz = its origin (world), w = 1 if it was built this frame, 2 = with the player's body in it
	row_major float4x4 g_prev_inv;        // p1_pt.hlsl: last frame's picture back to the world
	float4 g_pt;                          // p1_pt.hlsl: x partners per pixel, y 1 = duplication map; FC6's lamps (p1_lamps.hlsl): z flags: 1 = shadows, 2 = light for the GI, 4 = the sun's shadows are on; w = strength for the GI
};

RaytracingAccelerationStructure g_tlas : register(t0);
Texture2D<float> g_depth : register(t1);       // FC6's depth, this frame (reversed Z)
Texture2D<float4> g_rt0 : register(t2);        // G-buffer RT0 copy
Texture2D<float4> g_rt1 : register(t3);        // G-buffer RT1 copy (normal)
Texture2D<float4> g_prev_lit : register(t4);   // last frame's Ray Reconstruction output (linear HDR)
Texture2D<float> g_prev_depth : register(t5);  // last frame's depth
RWByteAddressBuffer g_cache : register(u0);    // hash grid, 32 bytes per cell
RWTexture2D<float4> g_resA[2] : register(u1);  // reservoir: xyz = sample point (world), w = W
RWTexture2D<float4> g_resB[2] : register(u3);  // rgb = sample radiance, a = M
RWTexture2D<float4> g_geo[2] : register(u5);   // xy = octahedral normal, z = depth, w = 1 if surface
RWTexture2D<float4> g_tmpA : register(u7);
RWTexture2D<float4> g_tmpB : register(u8);
RWTexture2D<float4> g_gi : register(u9);       // rgb = L cos W / pi
RWTexture2D<float4> g_water_out : register(u10);  // rgb = reflected radiance; a = 0 not sea, < 0 sea without radiance,
                                                  // else the reflection's hit distance (65000 = sky)
RWTexture2D<float4> g_opaque : register(u11);     // the water's surface: x roughness (waves too small to see included), yz its flat normal's xy, w how far from the eye
RWTexture2D<float4> g_rhit : register(u13);       // hybrid reflections: rgb = radiance, a = hit distance (< 0: rough, not
                                                  // used to measure the exposure), 0 = no screen data (keep FC6's ray)
RWByteAddressBuffer g_rcal : register(u14);       // exposure measurement: [0] sum of log2 ratios x 64 (int), [4] count,
                                                  // [8] log2 k (float), [12] 1 = k valid
RWTexture2D<float> g_rmask : register(u15);       // 1 where FC6 traced a reflection ray last frame (written by refl_clean)
RWTexture2D<float> g_ao : register(u16);          // ao_trace: mean hit distance / radius (1 = open)
RaytracingAccelerationStructure g_ent : register(t6);   // entities, relative to g_ento: mask 1 = drawn in the G-buffer, 2 = only in shadow maps, 4 = the player's body, 8 = what is drawn of them in first person (on screen, blocks light only for itself)
ByteAddressBuffer g_ent_pos : register(t7);       // their triangles, 3 x float3 each, this frame
ByteAddressBuffer g_ent_prev : register(t8);      // and last frame
RWTexture2D<float4> g_entmv : register(u17);      // ent_motion: last frame's world position minus this frame's, a = 1 where a pixel shows an entity, 2 = arms or weapon in first person (both positions as the picture shows them)
RWByteAddressBuffer g_estat : register(u18);      // pixels: [0] characters, [4] of those matched, [8] within 1.5 m, [12] matched, [16] other entities,
                                                  // [20] near ones a ray through the pixel hits at another depth, [24] sum of those depth ratios x 256;
                                                  // the sun (p1_sun.hlsl): [32] direction to it, [44] tan of its radius, [48] 1 = valid, [52] pixels darkened; [56] pixels where something stands in a lamp's light
RWTexture2D<float4> g_sun : register(u19);        // sun_trace: r = share of the sun entities and the player leave visible, gba = the same for the lamps that own these channels of FC6's shadow mask
RWByteAddressBuffer g_tiles : register(u20);      // gi_tiles: [0] total, [16 ...) running sums, one float per tile, [16384 ...) how much its light just changed, 0..1
RWByteAddressBuffer g_fx : register(u21);         // p1_fx.hlsl's glowing spots, seen from last frame's camera
RWTexture2D<uint4> g_resC[2] : register(u22);     // p1_pt.hlsl: x = names the sample (0 = none), y = normal of the light point (2 x 16 bit octahedral, ~0 = unknown),
                                                  // z = the two random numbers of its ray, w bit 0 = found by the pixel's own ray, bit 1 = sky
Texture2D<uint2> g_stencil : register(t10);       // FC6's stencil in .g: 0x40 = arms and weapon
RWTexture2D<float3> g_lampd : register(u28);      // sun_trace: diffuse light of FC6's shadowless lamps that entities and the player should block (albedo left out, exposed)
RWByteAddressBuffer g_lamps : register(u29);      // p1_lamps.hlsl
RWTexture2D<float4> g_rmo : register(u30);        // refl_trace, next to g_rhit: how the moving thing that is reflected moved (last frame minus now, world), a = 1
RWTexture2D<float> g_caus : register(u31);        // water_trace: sunlight on the ground under water, focused by the waves: 1 = as without waves
Texture2D<float> g_wdepth : register(t11);        // the water FC6 drew this frame, as depth (watershape.hpp); valid: g_winfo.w
RWByteAddressBuffer g_wstats : register(u12);     // [0, 16384) height histogram: 2048 x (count, sum of frac*1024),
                                                  // 1 m buckets from -512 m (FC6's sea is at ~291 m);
                                                  // 16384 level, 16388 valid, 16392 frames unseen, 16396 last peak,
                                                  // 16400 ray-traced water pixels, 16404 shore samples,
                                                  // 16408 water pixels in FC6's stencil

#define FOG_REG t12
#include "p1_fogview.hlsli"                        // FC6's fog of last frame, seen from last frame's camera: g_prev_lit has it in it. Valid: g_aop.w bit 32
Texture2D<float4> g_skymap : register(t13);       // p1_fog.hlsl: FC6's sky with its clouds, all around (octahedral). Valid: g_aop.w bit 64

static const float PI = 3.14159265;
static const uint CELLS = 1u << 20;

uint hash(uint x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16; return x; }
float rnd(inout uint s) { s = hash(s); return (s & 0xffffff) / 16777216.0; }
float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

float3 oct_decode(float2 e)
{
	e = e * 2 - 1;
	float3 n = float3(e, 1 - abs(e.x) - abs(e.y));
	const float t = saturate(-n.z);
	n.xy += float2(n.x >= 0 ? -t : t, n.y >= 0 ? -t : t);
	return normalize(n);
}
float2 oct_encode(float3 n)
{
	n /= abs(n.x) + abs(n.y) + abs(n.z);
	float2 e = n.z >= 0 ? n.xy : (1 - abs(n.yx)) * float2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1);
	return e * 0.5 + 0.5;
}

float3 world_pos(float2 pxc, float d)
{
	const float2 ndc = float2(pxc.x * g_size.z * 2 - 1, 1 - pxc.y * g_size.w * 2);
	const float4 v = mul(g_inv_proj, float4(ndc, d, 1));
	return mul(g_inv_view, float4(v.xyz / v.w, 1)).xyz;
}

// ---- GI resolution --------------------------------------------------------------------------------------
// GI traces on a grid of g_grid.z x the render size (settings: GI resolution). Grid cell g samples the render
// pixel at (g + j) / scale, j moving each frame (R2 sequence), so over a few frames every pixel gets traced;
// gi_upsample brings the result back to full size, guided by depth and normals.
float2 grid_jitter() { return frac(0.5 + g_info.x * float2(0.7548776662, 0.5698402910)); }
int2 grid_px(int2 g) { return min(int2((float2(g) + grid_jitter()) * g_grid.w), int2(g_size.xy) - 1); }
bool off_grid(int2 g) { return g.x >= (int)g_grid.x || g.y >= (int)g_grid.y; }

// ---- radiance cache -------------------------------------------------------------------------------------
uint cell_key(float3 p)
{
	const float dist = length(p - g_cam_pos.xyz);
	const int level = clamp((int)floor(log2(max(dist, 1.0))), 0, 14);
	const float size = g_params.w * exp2((float)level);
	const int3 c = (int3)floor(p / size);
	return hash((uint)c.x ^ hash((uint)c.y ^ hash((uint)c.z ^ hash((uint)level + 77)))) | 1u;
}
uint sky_key(float3 d)
{
	const uint2 b = (uint2)min(oct_encode(d) * 16, 15.0);
	return hash(0x51c0ffeeu ^ (b.y * 16 + b.x)) | 1u;
}
static const uint SKY_ALL = 0x2badd00du, SKY_MAP = 0x2badd00fu;   // all of the sky seen so far; FC6's sky map in the same directions

// rr_meter (p1_rr.hlsl) on last frame's picture: how much its light just changed, 0..1; how many times its usual brightness it has
float quake() { return g_wstats.Load(16460) ? asfloat(g_wstats.Load(16464)) : 0; }
bool flashing() { return g_wstats.Load(16460) != 0 && asfloat(g_wstats.Load(16468)) > 1.6; }
// All light here is as bright as FC6's picture shows it: times its exposure. That goes from 0.1 to over 10000, and at night by ten times within a
// second. What is kept is kept with the exposure it was seen at (cells: [24]; 0 = none) and read at today's; else light from the dark
// comes back ten times too bright, and in a picture that looks at itself it stays.
float expo_now() { const float e = asfloat(g_lamps.Load(4)); return g_info.x - g_lamps.Load(16) < 240 && e > 0 ? e : 0; }
float expo_since(uint addr) { const float was = asfloat(g_cache.Load(addr + 24)), now = expo_now(); return was > 0 && now > 0 ? clamp(now / was, 1e-5, 1e5) : 1; }
float expo_step() { const float was = asfloat(g_lamps.Load(24)), now = expo_now(); return g_info.x - g_lamps.Load(16) < 2 && was > 0 && now > 0 ? clamp(now / was, 0.1, 10) : 1; }   // since last frame; a frame without FC6's fog has no new exposure, so no step either
// Night: the blue and teal that FC6's ambient light lays over everything isn't a light of its own. Taken from the picture as one, it would come
// back with every bounce and mirror image. Its share above the red goes, as the night slider says; lamps and screens keep theirs.
float3 calm_blue(float3 L)
{
	const float k = smoothstep(3, 6, log2(max(expo_now(), 1))) * saturate(2 - g_pt.y);
	if (k <= 0) return L;
	const float usual = g_wstats.Load(16460) ? exp2(asfloat(g_wstats.Load(16452))) : lum(L), y = lum(L);
	const float own = max(smoothstep(4, 12, y / max(usual, 1e-9)) * smoothstep(0.15, 0.4, (L.b - L.g) / max(L.b + L.g, 1e-9)), smoothstep(30, 90, y / max(usual, 1e-9)));
	const float cool = smoothstep(-0.4, -0.15, (L.b - L.g) / max(L.b + L.g, 1e-9));   // not the green of grass
	return lerp(L, min(L, L.r * 1.4), k * cool * (1 - own));
}
void cache_write(uint key, float3 L, uint most = 30, bool as_is = false)   // most: how many earlier looks the average keeps
{
	const uint frame = g_info.x;
	for (uint i = 0; i < 4; ++i)
	{
		const uint addr = ((hash(key) + i) & (CELLS - 1)) * 32;
		uint prev;
		g_cache.InterlockedCompareExchange(addr, 0, key, prev);
		if (prev != 0 && prev != key)
		{
			if (frame - g_cache.Load(addr + 20) < 600) continue;   // someone else's, still in use
			g_cache.Store(addr, key); g_cache.Store(addr + 4, 0);     // stale: take it over
		}
		const uint count = g_cache.Load(addr + 4);
		if (count && flashing()) return;   // lightning: what is off screen would keep glowing long after it
		const float3 old = count ? asfloat(g_cache.Load3(addr + 8)) * (as_is ? 1 : expo_since(addr)) : L;
		const float3 v = lerp(old, L, 1.0 / (min(count, most) + 1));
		g_cache.Store3(addr + 8, asuint(v));
		g_cache.Store(addr + 4, count + 1);
		g_cache.Store2(addr + 20, uint2(frame, as_is ? 0 : asuint(expo_now())));
		return;
	}
}
bool cache_read(uint key, out float3 L)
{
	L = 0;
	uint found = ~0u;
	[unroll] for (uint i = 0; i < 4; ++i)
	{
		const uint addr = ((hash(key) + i) & (CELLS - 1)) * 32;
		if (found == ~0u && g_cache.Load(addr) == key && g_cache.Load(addr + 4) != 0) found = addr;
	}
	if (found == ~0u) return false;
	const uint3 v = g_cache.Load3(found + 8);
	L = asfloat(v) * expo_since(found);
	return true;
}

// ---- FC6's lamps (p1_lamps.hlsl) ---------------------------------------------------------------------------
struct lamp { float3 p, col, dir; float cap, inv_r4, ks, ko, r; uint flags; };   // p in the world
bool lamps_live() { return g_info.x - g_lamps.Load(8) < 3 && g_info.x - g_lamps.Load(16) < 120 && g_lamps.Load(0) != 0; }
lamp lamp_at(uint i)
{
	const uint at = 64 + i * 128;
	const float4 a = asfloat(g_lamps.Load4(at)), b = asfloat(g_lamps.Load4(at + 16)), c = asfloat(g_lamps.Load4(at + 32)); const uint3 d = g_lamps.Load3(at + 48);
	lamp l; l.p = a.xyz + g_cam_pos.xyz; l.cap = a.w; l.col = b.xyz; l.inv_r4 = b.w; l.dir = c.xyz; l.ks = c.w; l.ko = asfloat(d.x); l.flags = d.y; l.r = asfloat(d.z);
	return l;
}
// Falloff without the range's end; v = from the point to the lamp, d its length
float lamp_cone(lamp l, float3 v, float d)
{
	const uint type = l.flags & 7;
	if (type != 3 && type != 5) return 1;
	const float c = -dot(v, l.dir) / d;
	if (type == 5 && c * d < rsqrt(l.cap)) return 0;
	const float f = saturate(c * l.ks + l.ko);
	return f * f;
}
float lamp_box(uint i, float3 p)
{
	float f = 1;
	[unroll] for (uint k = 0; k < 4; ++k) { const float4 b = asfloat(g_lamps.Load4(64 + i * 128 + 64 + k * 16)); f *= saturate(dot(b.xyz, p - g_cam_pos.xyz) - b.w); }
	return f * f * (3 - 2 * f);
}
float lamp_end(float d, float inv_r4) { const float w = saturate(1 - d * d * d * d * inv_r4); return w * w; }
// What FC6 lets a lamp add at a point, N.L left out
float lamp_fc6(uint i, lamp l, float3 p, float3 v, float d)
{
	const float f = min(l.cap, 1 / (d * d)) * lamp_end(d, l.inv_r4) * lamp_cone(l, v, d);
	return f > 0 && (l.flags & 64) ? f * lamp_box(i, p) : f;
}
// One lamp, the more power the likelier. Returns its chance.
float lamp_pick(float u, out uint i)
{
	const float total = asfloat(g_lamps.Load(12));
	uint lo = 0, hi = g_lamps.Load(0) - 1;
	while (lo < hi) { const uint m = (lo + hi) >> 1; if (asfloat(g_lamps.Load(64 + m * 128 + 60)) > u * total) hi = m; else lo = m + 1; }
	i = lo;
	return total > 0 ? (asfloat(g_lamps.Load(64 + lo * 128 + 60)) - (lo ? asfloat(g_lamps.Load(64 + lo * 128 - 68)) : 0)) / total : 0;
}
// FC6 cuts every lamp off at its range. This is the light beyond that, up to 4 times as far, where it ends too.
float lamp_rest(lamp l, float d) { return max(lamp_end(d, l.inv_r4 / 256) - lamp_end(d, l.inv_r4), 0); }
// Lamp samples are points like fire (negative radiance); the lowest bit of their place tells them apart
float3 mark_lamp(float3 x, bool is) { x.x = asfloat((asuint(x.x) & ~1u) | (is ? 1 : 0)); return x; }
bool is_lamp(float3 x, float3 L) { return min(L.r, min(L.g, L.b)) < 0 && (asuint(x.x) & 1); }

// ---- the detail map, and where FC6's ray tracing scene isn't what the picture shows -----------------------
#define DETAIL_BUF g_cache
#define DETAIL_FRAME g_info.x
#include "p1_detail.hlsli"
// How much farther than a point the picture shows something there, in metres (0: it shows the point, or something in front of it)
float shown_behind(float3 p)
{
	const float4 pc = mul(g_view_proj, float4(p, 1)); if (pc.w <= 1e-4) return 0;
	const float2 uv = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5); if (any(uv < 0) || any(uv >= 1)) return 0;
	const int2 q = int2(uv * g_size.xy); const float d = g_depth.Load(int3(q, 0));
	if (d <= 0) return 1e9;
	return max(pc.w * (pc.z / pc.w / d - 1), 0);   // reversed infinite depth
}
float detail_dist(float3 p) { return length(p - g_cam_pos.xyz); }
float detail_air(float3 p)
{
	const float4 c = mul(g_view_proj, float4(p, 1)); if (c.w <= 1e-4) return -1e9;
	const float2 uv = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5); if (any(uv < 0) || any(uv >= 1)) return -1e9;
	const float d = g_depth.Load(int3(int2(uv * g_size.xy), 0));
	return d <= 0 ? 1e9 : c.w * (c.z / c.w / d - 1);
}
// Blades are thin: part of the light goes through them. Grass itself gets less of its neighbours' shade: FC6 has painted that on already.
static const float LEAF_THROUGH = 0.3, LEAF_OWN = 0.75;
float leaf_lets(bool leaf) { return leaf ? LEAF_OWN : LEAF_THROUGH; }
// Grass, bushes, leaves in every effect (the setting). reach: how far such a ray looks; it fades out where the map ends, without a visible edge.
bool leaves_at(float dist0, float noise) { return ((uint)g_aop.w & 256) && dist0 < LEAF_FAR * (0.75 + 0.25 * noise); }
static const float LEAF_GI = 0.7, LEAF_SHADOW = 0.6;   // bounce light; sun and lamps
float leaf_less(float dist0) { return lerp(1, 0.5, smoothstep(5, 12, dist0)); }   // far away the rays of the GI look less far
// FC6's ray tracing scene has stand-ins: a solid card where the picture shows leaves with gaps. Is a hit one of those? Never the terrain
// (InstanceID bit 2): behind it there is nothing.
bool stand_in(float3 x, uint id) { return !(id & 4) && shown_behind(x) > 0.1 + 0.05 * length(x - g_cam_pos.xyz); }
// Its terrain and rocks are coarser than the picture's. Where they lie over what the picture shows, rays from there would start inside
// and find nothing but the inside: they start on the stand-in's outside instead. (FC6's own reflection rays cull front faces, so
// those are the insides.)
float seat_up(float3 o, float3 ng, float dist0)   // how far, 0 = it is free
{
	RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
	RayDesc ray; ray.Origin = o; ray.Direction = ng; ray.TMin = 0; ray.TMax = min(0.05 + 0.02 * dist0, 1);
	q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray); q.Proceed();
	return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT && q.CommittedTriangleFrontFace() ? q.CommittedRayT() + 0.005 + 0.0005 * dist0 : 0;
}
float3 seat(int2 px, float3 o, float3 ng, float dist0);   // ent_motion has looked already, once for all passes: g_entmv.a below 0.1
// The sky's light at night. FC6's exposure is 0.1 to 1 by day, hundreds to thousands at night; then its picture is lit by the sky's ambient light
// alone, and a second helping of that from our rays laid a blue veil over everything.
float3 night(float3 L)
{
	const float e = g_info.x - g_lamps.Load(16) < 240 ? asfloat(g_lamps.Load(4)) : 0, k = smoothstep(3, 6, log2(max(e, 1)));
	return k > 0 ? lerp(L, lerp(dot(L, float3(0.2126, 0.7152, 0.0722)).xxx, L, 0.5 + 0.5 * (g_pt.y - 1)) * (g_pt.y - 1), k) : L;
}

// ---- fog, haze --------------------------------------------------------------------------------------------
// The radiance cache and everything taken from last frame's picture is light as it leaves a surface, without the fog between
// it and the camera; then the fog between the two ends of the ray is put on.
bool fog_live() { return ((uint)g_aop.w & 32) != 0; }
// Last frame's picture at uv, where it shows something at distance z: without the fog in front
float3 clear(float2 uv, float z, float3 L)
{
	if (!fog_live()) return L;
	const float4 f = fog_look(uv, z);
	const float3 s = max(L - f.rgb * 1.1, 0);   // (a tenth more: what we know of FC6's fog isn't exact)
	// Where the picture is nearly all fog, what's left is mostly its error (night: the moonlit haze, teal), and this light comes round again
	// next frame: it counts less the smaller its share, and is never made more than 6 times as bright.
	return s * min(exp(f.a), 6) * saturate(4 * lum(s) / max(lum(L), 1e-9));
}
// The light a long way through the fog scatters, at most: near the camera a lamp's glow or a thin slice's rounding says nothing about kilometres
float3 air_most(float2 uv)
{
	const float4 f = fog_look(uv, 3000);
	return f.rgb / max(1 - exp(-f.a), 0.02) * 2;
}
// How thick the air is at a place (optical depth per metre) and the light it scatters, from how FC6's fog grows along the view there.
// Behind the camera: as far in front of it, at the same height.
float4 air_at(float3 p)
{
	float3 v = p - g_cam_pos.xyz;
	float4 pc = mul(g_prev_view_proj, float4(p, 1));
	if (pc.w < 0.2 * length(v)) { v.xy = -v.xy; pc = mul(g_prev_view_proj, float4(g_cam_pos.xyz + v, 1)); }
	const float len = length(v), z = max(pc.w, max(0.5 * len, 1));
	const float2 uv = saturate(float2(pc.x / z * 0.5 + 0.5, 0.5 - pc.y / z * 0.5));
	const float z1 = z * 0.7, z2 = z * 1.4;
	const float4 a = fog_look(uv, z1), b = fog_look(uv, z2);
	const float od = b.a - a.a;
	if (od <= 1e-6) return 0;
	return float4(min(max(b.rgb - a.rgb, 0) / max(exp(-a.a) - exp(-b.a), 1e-6), air_most(uv)), od / ((z2 - z1) * max(len / z, 1)));
}
// Light L on its way from b to a
float3 through(float3 a, float3 b, float3 L)
{
	const float3 d = b - a; const float len = length(d);
	if (!fog_live() || len < 1 || len > 9000) return L;   // (that far is the sky: the picture has its fog already)
	float4 m;
	if (len < 60) m = air_at(a + d * 0.5);
	else { const float4 p = air_at(a + d * 0.2), q = air_at(a + d * 0.8); m = float4((p.rgb * p.a + q.rgb * q.a) / max(p.a + q.a, 1e-9), (p.a + q.a) * 0.5); }
	const float t = exp(-m.a * len);
	return L * t + night(m.rgb) * (1 - t);
}
float through(float3 a, float3 b) { return fog_live() ? exp(-air_at((a + b) * 0.5).a * length(b - a)) : 1; }   // a point of light: only what gets through

// ---- fire, explosions -------------------------------------------------------------------------------------
bool fx_live() { return ((uint)g_aop.w & 8) != 0; }
uint fx_spot(int2 q)
{
	const uint2 c = uint2(q) >> 3, t = c >> 3;
	return 65600 + ((t.y * g_fx.Load(8) + t.x) * 64 + (c.y & 7) * 8 + (c.x & 7)) * 32;
}
// Share of last frame's image at a pixel that isn't an effect in front of it
float fx_behind(int2 q) { return fx_live() ? 1 - f16tof32(g_fx.Load(fx_spot(q) + 28) >> 16) : 1; }
bool is_fx(float3 L) { return min(L.r, min(L.g, L.b)) < 0; }
// A big sprite right at a surface fills half its view at most: its light as one point would be hundreds of times that (geom stops at 20 cm).
float fx_soft(uint at, float3 x, float3 to)
{
	const float side = f16tof32(g_fx.Load(at + 28) & 0xffff); const float3 v = x - to;
	return min(1, max(dot(v, v), 0.04) / max(side * side / PI, 0.04));
}
// The radiance an effect's sample has now (negative: see above). Off screen: as it was.
float3 fx_now(float3 x, float3 L, float3 to)
{
	if (is_lamp(x, L)) return ((uint)g_pt.z & 2) && lamps_live() ? L : 0;
	if (!((uint)g_aop.w & 16)) return 0;
	if (!(g_info.z & 2)) return L;
	const float4 pc = mul(g_prev_view_proj, float4(x, 1));
	if (pc.w <= 1e-4) return L;
	const float2 uv = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5);
	if (any(uv < 0) || any(uv >= 1)) return L;
	const uint at = fx_spot(int2(uv * g_size.xy));
	return fx_live() ? -asfloat(g_fx.Load3(at)) * fx_soft(at, x, to) * through(to, x) : 0;
}
#ifdef GI_LIGHT   // AMD and Intel: half the candidates (see gi_light in src/rr.hpp)
static const uint FX_N = 2, LAMP_N = 2;
#else
static const uint FX_N = 4, LAMP_N = 4;   // candidates per pixel
#endif

// ---- last frame's image -----------------------------------------------------------------------------------
// At the shore FC6 draws the sea and its waves over the sand without depth: last frame's picture shows the water there, teal and glinting,
// not the sand or rock a ray met. Below the sea level, and where the waves run up, the picture isn't taken as the light of what is there.
bool under_sea(float3 p)
{
	if (g_wstats.Load(16388) == 0) return false;
	const float level = asfloat(g_wstats.Load(16384));
	return g_cam_pos.z > level + 0.1 && p.z < level + 0.4;
}
// There the picture is still used (the waves washing up, foam, wet sand), but its teal isn't: green and blue no more than 15% over red.
// White foam and sand pass as they are; the water's teal turns into its own brightness in grey-yellow.
float3 shore_tame(float3 p, float3 L) { return under_sea(p) ? min(L, L.r * 1.15) : L; }
bool prev_radiance(float3 p, out float3 L)
{
	L = 0;
	if (!(g_info.z & 2)) return false;
	const float4 pc = mul(g_prev_view_proj, float4(p, 1));
	if (pc.w <= 1e-4) return false;
	const float3 ndc = pc.xyz / pc.w;
	const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
	if (any(uv < 0) || any(uv >= 1)) return false;
	const int2 q = int2(uv * g_size.xy);
	const float d0 = g_prev_depth.Load(int3(q, 0));
	if (d0 <= 0 || ndc.z <= 0) return false;
	if (abs(ndc.z / d0 - 1) > 0.04) return false;   // something else was in front there (or it's behind)
	L = clear(uv, pc.w, g_prev_lit.Load(int3(q, 0)).rgb * fx_behind(q));
	L = shore_tame(p, calm_blue(L));
	return all(L == L) && all(L < 65000);
}

float3 sky_map(float3 d) { return g_skymap.SampleLevel(g_fogs, oct_encode(d) * (62.0 / 64) + 1.0 / 64, 0).rgb; }
float sky_mean() { float3 M; return cache_read(SKY_MAP, M) ? lum(M) : 0; }
// How bright FC6's sky map is in the picture: 1, or the exposure's change since it was made
float sky_ratio()
{
	float3 L, M;
	return cache_read(SKY_ALL, L) && cache_read(SKY_MAP, M) && lum(M) > 0 ? clamp(lum(L) / lum(M), 0.1, 10) : 1;
}
float3 sky_seen(float3 d, bool write)
{
	float3 L;
	const float4 pc = mul(g_prev_view_proj, float4(d, 0));
	if ((g_info.z & 2) && pc.w > 1e-4)
	{
		const float2 uv = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5);
		if (all(uv >= 0) && all(uv < 1))
		{
			const int2 q = int2(uv * g_size.xy);
			if (g_prev_depth.Load(int3(q, 0)) <= 0)
			{
				L = g_prev_lit.Load(int3(q, 0)).rgb * fx_behind(q);
				if (write)
				{
					// The discs of sun and moon: their light on surfaces is FC6's direct light already, and one ray that hits one would make the
					// whole sky bright (night: thousands of times the sky). Several times FC6's sky there, by the ratio known so far, is the most.
					if ((uint)g_aop.w & 64)
					{
						const float3 M = sky_map(d);
						const float k = sky_ratio(), most = 4 * k * max(lum(M), 0.25 * sky_mean()), l = lum(L);
						if (most > 0 && l > most) L *= most / l;
						cache_write(SKY_MAP, M, 30, true);   // the map's own units
					}
					cache_write(sky_key(d), L); cache_write(SKY_ALL, L);
				}
				return L;
			}
		}
	}
	if (cache_read(sky_key(d), L)) return L;
	if (!((uint)g_aop.w & 64)) { cache_read(SKY_ALL, L); return L; }
	// never seen: FC6's own sky there, clouds and all. How bright that is in the picture, the directions seen so far tell.
	return sky_map(d) * sky_ratio();
}
float3 sky_radiance(float3 d, bool write) { return calm_blue(sky_seen(d, write)); }

// The setting: light from the sky comes from the sun, at night the moon, only: what the air and the clouds scatter around it, not an even dome.
float sky_share(float3 d)
{
	if (!((uint)g_aop.w & 512)) return 1;
	const float3 sun = asfloat(g_estat.Load3(32));   // FC6's light, the moon when it has taken over
	if (dot(sun, sun) < 0.5) return 1;
	const float k = saturate(0.5 + 0.5 * dot(d, sun)); return k * k * k * k;
}

// ---- entities ---------------------------------------------------------------------------------------------
struct ent_hit { float t; float3 x, xp, ng; bool body, held, fur, over; };   // distance, point now, where the picture showed it last frame, geometric normal (toward the ray); the player's body (no light from there); arms or weapon in first person

// Arms and weapon have their own field of view in first person: the picture shows them stretched around the view axis, at
// the same depth. Rays, light and shadows use their true place (g_ent has it); these two go from one to the other.
float3 view_dir() { return -float3(g_inv_view[0][2], g_inv_view[1][2], g_inv_view[2][2]); }
float3 stretch(float3 p, float3 cam, float3 f, float k) { const float3 v = p - cam; return cam + v * k + f * (dot(f, v) * (1 - k)); }
float held_scale() { return g_ento.w != 0 ? asfloat(g_ent_prev.Load(0)) : 0; }
float3 as_shown(float3 p) { return stretch(p, g_cam_pos.xyz, view_dir(), held_scale()); }
float3 as_is(float3 p) { const float k = held_scale(); return k > 0.2 ? stretch(p, g_cam_pos.xyz, view_dir(), 1 / k) : p; }
// Arms or weapon: a triangle of them (2), or FC6's stencil says so but none fits (0.25)
bool held_px(int2 px) { const float a = g_ento.w != 0 ? g_entmv[px].a : 0; return a > 1.5 || (a > 0.1 && a < 0.4); }
float3 true_pos(int2 px, float3 pw) { return held_px(px) ? as_is(pw) : pw; }

bool ent_closest(float3 o, float3 d, float tmin, float tmax, uint mask, out ent_hit h)
{
	h.t = tmax; h.x = h.xp = 0; h.ng = 0; h.body = h.held = h.fur = h.over = false;
	if (g_ento.w == 0 || tmax <= tmin) return false;
	RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
	RayDesc ray; ray.Origin = o - g_ento.xyz; ray.Direction = d; ray.TMin = tmin; ray.TMax = tmax;
	q.TraceRayInline(g_ent, RAY_FLAG_NONE, mask, ray);
	q.Proceed();
	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return false;
	h.t = q.CommittedRayT();
	if (q.CommittedInstanceID() == 0xffffff) { h.x = h.xp = o + d * h.t; h.ng = -d; h.body = true; return true; }
	const uint a = (q.CommittedInstanceID() + q.CommittedPrimitiveIndex()) * 36;
	const float2 bc = q.CommittedTriangleBarycentrics();
	const float3 w = float3(1 - bc.x - bc.y, bc);
	const float3 p0 = asfloat(g_ent_pos.Load3(a)), p1 = asfloat(g_ent_pos.Load3(a + 12)), p2 = asfloat(g_ent_pos.Load3(a + 24));
	h.x = p0 * w.x + p1 * w.y + p2 * w.z + g_ento.xyz;
	h.held = (g_ent_prev.Load(a) & 1) != 0; h.fur = (g_ent_prev.Load(a + 4) & 1) != 0;
	h.xp = asfloat(g_ent_prev.Load3(a)) * w.x + asfloat(g_ent_prev.Load3(a + 12)) * w.y + asfloat(g_ent_prev.Load3(a + 24)) * w.z + g_ento.xyz;
	if (h.held) h.xp = stretch(h.xp, asfloat(g_ent_prev.Load3(8)) + g_ento.xyz, asfloat(g_ent_prev.Load3(20)), asfloat(g_ent_prev.Load(4)));
	const float3 n = cross(p1 - p0, p2 - p0);
	const float l = length(n);
	h.ng = l > 0 ? n / l : -d;
	if (dot(h.ng, d) > 0) h.ng = -h.ng;
	h.body = q.CommittedInstanceIndex() == 2;   // the player's
	return true;
}
bool ent_any(float3 o, float3 d, float tmin, float tmax, uint mask)
{
	if (g_ento.w == 0 || tmax <= tmin) return false;
	RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
	RayDesc ray; ray.Origin = o - g_ento.xyz; ray.Direction = d; ray.TMin = tmin; ray.TMax = tmax;
	q.TraceRayInline(g_ent, RAY_FLAG_NONE, mask, ray);
	q.Proceed();
	return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}
bool shows_ent(int2 px) { return g_ento.w != 0 && g_entmv[px].a > 0.5; }
bool moved(int2 px) { return g_ento.w != 0 && g_entmv[px].a > 0.1; }   // g_entmv has its motion

// The entity surface a pixel shows: a short ray around the point its depth gives.
// Fur and hair lie a few cm over the skin we have: there the skin behind counts (over), it moves the same way.
bool character_px(int2 px) { return (uint(g_rt1.Load(int3(px, 0)).a * 255.0 + 0.5) >> 6) == 2; }
bool ent_at(int2 px, float3 pw, float dist0, out ent_hit h)
{
	const float tol = 0.01 + 0.002 * dist0;
	if (dist0 < 4 && held_scale() > 0)
	{
		const float3 p = as_is(pw), u = normalize(p - g_cam_pos.xyz);
		if (ent_closest(p - u * tol, u, 0, 2 * tol, 9, h) && h.held) return true;
	}
	const float3 v = (pw - g_cam_pos.xyz) / max(dist0, 1e-4);
	if (!ent_closest(pw - v * tol, v, 0, 2 * tol + 0.06, 9, h) || h.held) return false;
	h.over = h.t > 2 * tol;
	return !h.over || h.fur || character_px(px);
}

// Where a pixel's rays start.
struct surface { float3 o, ng, p; bool ent, held, leaf; };   // leaf: grass, leaves. p = the surface itself (arms and weapon: where they really are)
// The flat normal of what a pixel shows, from its neighbours' depth: across an edge, the side that goes on straighter.
// n: FC6's normal there, with the bumps of its normal map. Rays leave and arrive at the flat surface.
float3 flat_normal(int2 q, float3 x, float3 n)
{
	const int2 last = int2(g_size.xy) - 1;
	const float d = g_depth.Load(int3(q, 0));
	float3 e[2]; bool ok = d > 0;
	[unroll] for (uint i = 0; i < 2; ++i)
	{
		const int2 o = i ? int2(0, 1) : int2(1, 0), a = q + o, b = q - o;
		const float da = all(a <= last) ? g_depth.Load(int3(a, 0)) : 0, db = all(b >= 0) ? g_depth.Load(int3(b, 0)) : 0;
		const bool fwd = abs(da - d) < abs(db - d);   // depth is linear in the picture along a flat surface
		const float dn = fwd ? da : db;
		if (dn <= 0 || abs(dn / max(d, 1e-9) - 1) > 0.1) ok = false;
		e[i] = (world_pos(float2(fwd ? a : b) + 0.5, max(dn, 1e-9)) - x) * (fwd ? 1 : -1);
	}
	const float3 c = cross(e[0], e[1]); const float l = dot(c, c);
	if (!ok || !(l > 1e-20)) return n;
	const float3 f = c / sqrt(l) * (dot(c, g_cam_pos.xyz - x) < 0 ? -1 : 1);
	return dot(f, n) > 0.2 ? f : n;   // grass, leaves: no flat surface here
}
surface surface_at(int2 px, float3 pw, float3 n, float dist0)
{
	surface s;
	s.ng = n; s.p = pw; s.ent = s.held = false; s.leaf = g_stencil.Load(int3(px, 0)).g & 1;
	ent_hit h;
	if (held_px(px) && !shows_ent(px)) { s.p = as_is(pw); s.o = s.p + n * 0.005; s.ent = s.held = true; return s; }   // a part no triangle explains: still not where the picture shows it
	if (shows_ent(px) && ent_at(px, pw, dist0, h)) { s.o = (h.over ? pw : h.x) + h.ng * (0.001 + 0.0002 * dist0); s.ng = h.ng; s.ent = true; s.held = h.held; if (h.held) s.p = h.x; }
	else { s.ng = flat_normal(px, pw, n); s.o = pw + s.ng * (0.02 + 0.002 * dist0); }
	return s;
}
float3 seat(int2 px, float3 o, float3 ng, float dist0)
{
	if (g_ento.w == 0) return o + ng * seat_up(o, ng, dist0);
	const float a = g_entmv[px].a;
	return a < 0.1 ? o + ng * (a / 0.09) : o;
}
// The shading normal can point a ray into the (flatter) real surface: bring it back above
float3 above(surface s, float3 d)
{
	const float k = dot(d, s.ng);
	return k < 0.02 ? normalize(d + s.ng * (0.04 - 2 * k)) : d;
}
// FC6's world: the bumps are painted on. A direction of theirs that leads into the flat surface carries no light.
bool into(surface s, float3 d) { return !s.ent && dot(d, s.ng) < 0.005; }
// Entities along a pixel's ray. What only a shadow map shows can be a coarser copy of the surface the ray starts on
// (or the player's own body around the arms): skipped close by then.
static const float ENT_COARSE = 0.4;
uint body_mask(surface s)   // the player's body is in the entity scene and this point sees it: one ray finds both
{
	const float3 v = s.o - g_cam_pos.xyz;
	if (s.ent && dot(v.xy, v.xy) < 0.25 && v.z < -0.5) return 0;   // FC6's own drawing of the player's legs: inside ours
	return ((uint)g_aop.w & 1) && g_ento.w > 1.5 && !s.held && length(v) >= 0.65 ? 4 : 0;
}
bool ent_ray(surface s, float3 d, float tmax, uint body, out ent_hit h)
{
	// one trace in the code, run twice on characters: every ray query in a shader costs registers (AMD feels it most)
	ent_hit a; bool hit = false;
	h = (ent_hit)0; h.t = tmax;
	for (uint i = 0; i < (s.ent ? 2u : 1u); ++i)
		if (ent_closest(s.o, d, i ? ENT_COARSE : s.ent ? 0 : 0.005, h.t, i ? 2 | body : s.ent ? (s.held ? 9 : 1) : 3 | body, a)) { h = a; hit = true; }
	return hit;
}

// ---- tracing ----------------------------------------------------------------------------------------------
// Short march through this frame's depth. Returns true on a hit; xs = the surface point there.
bool screen_march(float3 o, float3 dir, float dist0, inout uint seed, out float3 xs)
{
	xs = 0;
	const float len = clamp(dist0 * 0.25, 0.5, 6.0);
	const float j = rnd(seed);
	const float4 c0 = mul(g_view_proj, float4(o, 1)), c1 = mul(g_view_proj, float4(dir, 0));
	for (uint i = 0; i < 12; ++i)
	{
		const float f = (i + j) / 12.0;
		const float t = len * f * f + 0.03;
		const float4 pc = c0 + c1 * t;
		if (pc.w <= 1e-4) return false;
		const float3 ndc = pc.xyz / pc.w;
		const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
		if (any(uv < 0) || any(uv >= 1)) return false;
		const int2 q = int2(uv * g_size.xy);
		const float ds = g_depth.Load(int3(q, 0));
		if (ds <= 0) continue;                       // sky there
		if (ds > ndc.z && ds / ndc.z - 1 < 0.08)     // the point is just behind the visible surface
		{
			xs = world_pos(float2(q) + 0.5, ds);
			if (length(xs - g_cam_pos.xyz) < 0.4) return false;   // the weapon / arms
			if (shows_ent(q)) continue;                           // their real shape is traced instead
			return true;
		}
	}
	return false;
}

// ---- the player's body, and visibility --------------------------------------------------------------------
// Distance along the ray to a vertical capsule (axis from z0 up to z1 at xy), or -1
float ray_capsule(float3 o, float3 d, float2 axis, float z0, float z1, float r)
{
	const float2 p = o.xy - axis;
	const float a = dot(d.xy, d.xy), b = dot(p, d.xy), c = dot(p, p) - r * r;
	if (a > 1e-8)
	{
		const float h = b * b - a * c;
		if (h < 0) return -1;
		const float t = (-b - sqrt(h)) / a, z = o.z + d.z * t;
		if (z >= z0 && z <= z1) return t > 0 ? t : -1;
	}
	else if (c > 0) return -1;
	// the end caps
	float best = 1e30;
	[unroll] for (int i = 0; i < 2; ++i)
	{
		const float3 q = o - float3(axis, i ? z1 : z0);
		const float qb = dot(q, d), qh = qb * qb - dot(q, q) + r * r;
		if (qh < 0) continue;
		const float t = -qb - sqrt(qh);
		if (t > 0) best = min(best, t);
	}
	return best < 1e29 ? best : -1;
}
// The player's body (a mesh in the entity scene), else head, torso and legs as capsules under the camera. Crouched, the legs sink into the ground, where they block nothing.
// Surfaces within ~0.65 m of the eye (the arms and weapon) don't see the body they belong to.
bool hit_player(float3 o, float3 d, float tmax, out float t)
{
	t = tmax;
	if (!((uint)g_aop.w & 1)) return false;
	const float3 cam = g_cam_pos.xyz;
	if (length(o - cam) < 0.65) return false;
	if (g_ento.w > 0) return false;   // the body is a mesh in the entity scene (body_mask)
	const float t0 = ray_capsule(o, d, cam.xy, cam.z - 0.10, cam.z, 0.11);
	const float t1 = ray_capsule(o, d, cam.xy, cam.z - 0.95, cam.z - 0.42, 0.24);
	const float t2 = ray_capsule(o, d, cam.xy, cam.z - 1.55, cam.z - 0.95, 0.17);
	if (t0 > 0) t = min(t, t0);
	if (t1 > 0) t = min(t, t1);
	if (t2 > 0) t = min(t, t2);
	return t < tmax;
}
// Is light from xs kept from reaching o? Players, then characters on screen (not in the TLAS), then the TLAS.
bool blocked(surface s, float3 xs, float dist0, bool fx, inout uint seed)
{
	const float3 o = s.o;
	const float3 v = xs - o;
	const float len = length(v);
	float3 d = v / max(len, 1e-4);
	if (dot(d, s.ng) < (s.ent ? -0.3 : 0)) return true;   // behind the surface
	if (s.ent) d = above(s, d);   // the flat triangles' edge of shadow, softened
	const float tmax = len > 5000 ? g_params.x : len * 0.97 - (fx ? (asuint(xs.x) & 1) ? 0.3 : 0.2 : 0.05);   // a flame starts on what burns
	if (tmax < 0.05) return false;
	float t;
	if (hit_player(o, d, tmax, t)) return true;
	// Without the entity scene (it has their real shapes), characters from the picture only: the march is random, and grass it found for the first ray would be tested (and darkened) twice
	float3 hs;
	const uint body = body_mask(s);
	bool near = false;
	for (uint i = 0; i < (s.ent ? 2u : 1u) && !near; ++i)
		near = ent_any(o, d, i ? ENT_COARSE : s.ent ? 0 : 0.005, tmax, i ? 2 | body : s.ent ? (s.held ? 9 : 1) : 3 | body);
	if (near) return true;
	if (!s.held && rnd(seed) > leaf_lets(s.leaf) && leaves_at(dist0, rnd(seed))) { const float far = min(tmax, 0.4 * leaf_less(dist0)); if (detail_leaf(o, d, 0.02, far) < far) return true; }
	if (g_ento.w == 0 && !s.ent && screen_march(o, d, dist0, seed, hs) && length(hs - o) < tmax * 0.9)
	{
		const float4 pc = mul(g_view_proj, float4(hs, 1));
		const int2 q = int2(float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5) * g_size.xy);
		if ((uint(g_rt1.Load(int3(q, 0)).a * 255.0 + 0.5) >> 6) == 2) return true;
	}
	RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> rq;
	RayDesc ray; ray.Origin = o; ray.Direction = d; ray.TMin = 0.01; ray.TMax = tmax;
	rq.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray);
	rq.Proceed();
	if (rq.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return false;
	if (!stand_in(o + d * rq.CommittedRayT(), rq.CommittedInstanceID())) return true;
	RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> r2;   // (that was any hit: now in order)
	for (uint go = 0; go < 3; ++go)
	{
		r2.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray); r2.Proceed();
		if (r2.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return false;
		if (!stand_in(o + d * r2.CommittedRayT(), r2.CommittedInstanceID())) return true;
		ray.TMin = r2.CommittedRayT() + 0.05;
	}
	return false;
}

// A candidate's weight after its shadow ray. Where it matters little next to the rest, only some pixels trace it, and count it more.
float seen(float w, float rest, surface s, float3 xs, float dist0, bool fx, inout uint seed)
{
	if (!(w > 0)) return 0;
	const float p = clamp(4 * w / max(rest, 1e-12), 0.1, 1);
	if (p < 1 && rnd(seed) >= p) return 0;
	return blocked(s, xs, dist0, fx, seed) ? 0 : w / p;
}
float geom(float3 n, float3 pw, float3 xs, float3 L)
{
	const float3 v = xs - pw;
	const float d2 = max(dot(v, v), 1e-8), c = max(0, dot(n, v) / sqrt(d2));
	return is_fx(L) ? c / max(d2, 0.04) : c;
}
float phat(float3 n, float3 pw, float3 xs, float3 L) { return lum(abs(L)) * geom(n, pw, xs, L); }

// Which pixels show an entity, and where that point was last frame (for the history of every later pass and the
// upscaler's motion vectors). Also counts how well the skinned shapes fit the picture.
[numthreads(8, 8, 1)]
void ent_motion(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (px.x >= (int)g_size.x || px.y >= (int)g_size.y) return;
	const float d = g_depth.Load(int3(px, 0));
	float4 o = 0;
	bool chr = false, near = false;
	if (d > 0 && g_ento.w != 0)
	{
		const float3 pw = world_pos(float2(px) + 0.5, d);
		const float dist0 = length(pw - g_cam_pos.xyz);
		chr = character_px(px); near = dist0 < 1.5;
		ent_hit h;
		const bool hit = ent_at(px, pw, dist0, h), arms = held_scale() > 0 && (g_stencil.Load(int3(px, 0)).g & 0x40) != 0;
		if (arms && !(hit && h.held))   // moves with the view, as far as we know
		{
			const float4 w = mul(g_prev_inv, float4((px.x + 0.5) * g_size.z * 2 - 1, 1 - (px.y + 0.5) * g_size.w * 2, d, 1));
			o = float4(abs(w.w) > 1e-12 ? w.xyz / w.w - pw : 0, 0.25);
			if (!all(abs(o.xyz) < 5)) o.xyz = 0;
		}
		else if (hit) o = h.held ? float4(h.xp - as_shown(h.x), 2) : float4(h.xp - h.x, 1);
		else
		{
			 const float3 ng = flat_normal(px, pw, oct_decode(g_rt1.Load(int3(px, 0)).rg));
			o.a = min(seat_up(pw + ng * (0.02 + 0.002 * dist0), ng, dist0), 1.05) * 0.09;
#ifndef NO_STATS
			if (chr && near && ((px.x | px.y) & 7) == 0 && ent_closest(g_cam_pos.xyz, (pw - g_cam_pos.xyz) / dist0, 0.02, 4, 9, h))
			{ g_estat.InterlockedAdd(20, 1); g_estat.InterlockedAdd(24, (uint)(h.t / dist0 * 256)); }   // in the way, but at another depth
#endif
		}
	}
	g_entmv[px] = o;
#ifndef NO_STATS
	const bool m = o.a > 0.5;
	const bool looked = true;
#else
	const bool m = o.a > 0.5, looked = ((px.x | px.y) & 3) == 0; chr = chr && looked; near = near && looked;   // every 16th pixel: the log's numbers cost nothing then
#endif
	const uint c0 = WaveActiveCountBits(chr), c1 = WaveActiveCountBits(chr && m), c2 = WaveActiveCountBits(chr && near), c3 = WaveActiveCountBits(chr && near && m), c4 = WaveActiveCountBits(m && !chr && looked);
	if (WaveIsFirstLane() && c0 + c4) { g_estat.InterlockedAdd(0, c0); g_estat.InterlockedAdd(4, c1); g_estat.InterlockedAdd(8, c2); g_estat.InterlockedAdd(12, c3); g_estat.InterlockedAdd(16, c4); }
}

// ---- the sun's shadow of entities and the player ----------------------------------------------------------
groupshared uint gs_near[4];        // lamps whose range reaches this 8x8 block
groupshared float3 gs_lo[64], gs_hi[64];
[numthreads(8, 8, 1)]
void sun_trace(uint3 id : SV_DispatchThreadID, uint gi : SV_GroupIndex)
{
	const int2 px = int2(id.xy);
	const bool in_ = px.x < (int)g_size.x && px.y < (int)g_size.y;
	const float d = in_ ? g_depth.Load(int3(px, 0)) : 0;
	const float3 pw = d > 0 ? world_pos(float2(px) + 0.5, d) : 0;
	uint i, k;
	const bool lamps = ((uint)g_pt.z & 1) && g_ento.w != 0 && lamps_live();
	if (lamps)
	{
		if (gi < 4) gs_near[gi] = 0;
		gs_lo[gi] = d > 0 ? pw : 1e30; gs_hi[gi] = d > 0 ? pw : -1e30;
		GroupMemoryBarrierWithGroupSync();
		float3 lo = gs_lo[0], hi = gs_hi[0];
		for (i = 1; i < 64; ++i) { lo = min(lo, gs_lo[i]); hi = max(hi, gs_hi[i]); }
		const uint n = g_lamps.Load(0);
		for (i = gi; i < n; i += 64)
		{
			const float3 c = asfloat(g_lamps.Load3(64 + i * 128)) + g_cam_pos.xyz, e = max(max(lo - c, c - hi), 0);
			const float r = asfloat(g_lamps.Load(64 + i * 128 + 56));
			if (dot(e, e) < r * r) InterlockedOr(gs_near[i >> 5], 1u << (i & 31));
		}
		GroupMemoryBarrierWithGroupSync();
	}
	if (!in_) return;
	g_lampd[px] = 0;
	const bool sunny = ((uint)g_pt.z & 4) && g_estat.Load(48) != 0;
	if (d <= 0 || !(sunny || lamps)) { g_sun[px] = 1; return; }
	const float3 n = oct_decode(g_rt1.Load(int3(px, 0)).rg);
	const float dist0 = length(pw - g_cam_pos.xyz);
	const surface s = surface_at(px, pw, n, dist0);
	// interleaved gradient noise, turned by the golden ratio every frame: even inside any small block of pixels
	const float ign = frac(frac(dot(float2(px), float2(0.06711056, 0.00583715))) * 52.9829189 + (g_info.x & 63) * 0.61803399);
	const uint body = body_mask(s), mask = 3 | body;
	float4 vis = 1;
	if (sunny)
	{
		const float4 sun = asfloat(g_estat.Load4(32));
		const float3 t = normalize(abs(sun.z) < 0.9 ? cross(sun.xyz, float3(0, 0, 1)) : cross(sun.xyz, float3(1, 0, 0))), b = cross(sun.xyz, t);
		float lit = 0;
		for (k = 0; k < 4; ++k)
		{
			if (k == 2 && lit != 1) { lit *= 2; break; }   // one near the sun's middle, one at its rim: if they agree, no penumbra here
			const uint j = k == 1 ? 3 : k == 0 ? 0 : k - 1;
			const float r = sqrt((j + ign) * 0.25) * sun.w, a = 2 * PI * (ign + j * 0.38196601);
			const float3 dir = normalize(sun.xyz + t * (r * cos(a)) + b * (r * sin(a)));
			float tp;
			// what moves shades itself in FC6's own shadow map already: from there only things a little further away count
			lit += ent_any(s.o, dir, s.ent ? ENT_COARSE : 0.005, 500, mask) || hit_player(s.o, dir, 500, tp) ? 0 : 1;
		}
		vis.r = lit * 0.25;
		// grass and leaves close by: FC6's shadows don't have them. They let some light through.
		if (lit > 0 && !s.held && !s.leaf && dot(n, sun.xyz) > 0 && leaves_at(dist0, frac(ign * 5.77)) && detail_leaf(s.o, sun.xyz, 0.02, LEAF_SHADOW) < LEAF_SHADOW) vis.r *= 0.4;
	}
	if (lamps)
	{
		// FC6's light falls on the surface where the picture shows it; what is in the way is looked for where it really is
		float sum = 0; uint w, bits;
		for (w = 0; w < 4; ++w)
			for (bits = gs_near[w]; bits; bits &= bits - 1)
			{
				i = w * 32 + firstbitlow(bits);
				const lamp l = lamp_at(i); const float3 v = l.p - pw; const float dl = max(length(v), 1e-3);
				sum += lum(l.col) * lamp_fc6(i, l, pw, v, dl) * saturate(dot(n, v) / dl);
			}
		float3 gone = 0; uint left = 12;
		for (w = 0; w < 4 && sum > 0; ++w)
			for (bits = gs_near[w]; bits && left; bits &= bits - 1)
			{
				i = w * 32 + firstbitlow(bits);
				const lamp l = lamp_at(i); const float3 v = l.p - pw; const float dl = max(length(v), 1e-3);
				const float3 E = l.col * (lamp_fc6(i, l, pw, v, dl) * saturate(dot(n, v) / dl));
				if ((l.flags & 0x80000000u) || lum(E) < 0.02 * sum) continue;
				--left;
				// a bulb of 3 cm; the ray ends a little before it, in what holds it
				const float3 to = l.p - s.o; const float len = length(to);
				const float3 dir0 = to / max(len, 1e-3), t = normalize(abs(dir0.z) < 0.9 ? cross(dir0, float3(0, 0, 1)) : cross(dir0, float3(1, 0, 0)));
				const float a = 2 * PI * frac(ign + i * 0.38196601), r = 0.03 * sqrt(frac(ign * 7.31 + 0.5));
				const float3 to2 = to + t * (r * cos(a)) + cross(dir0, t) * (r * sin(a)), dir = to2 / length(to2);
				const float tmax = len - max(0.25, min(rsqrt(l.cap), 0.5));
				const uint ch = (l.flags >> 10) & 3;
				float tp;
				// with a channel, FC6's own shadow has what moves itself; without, nothing does
				bool hit = hit_player(s.o, dir, tmax, tp);
				if (!hit && s.ent && ch == 0) hit = ent_any(s.o, dir, 0, tmax, s.held ? 9 : 1);
				if (!hit) hit = ent_any(s.o, dir, s.ent ? ENT_COARSE : 0.005, tmax, s.ent && ch == 0 ? 2 | body : mask);
				const bool leaf = !hit && !s.held && !s.leaf && leaves_at(dist0, frac(ign * 5.77)) && tmax > 0.05 && detail_leaf(s.o, dir, 0.02, min(tmax, LEAF_SHADOW)) < min(tmax, LEAF_SHADOW);
				if (leaf) { if (ch == 0) gone += E * 0.6; else vis[ch] = min(vis[ch], 0.4); continue; }
				if (!hit) continue;
				if (ch == 0) gone += E; else vis[ch] = 0;
			}
		g_lampd[px] = gone * asfloat(g_lamps.Load(4));
#ifndef NO_STATS
		const uint c = WaveActiveCountBits(any(gone > 0) || any(vis.gba < 1));
		if (WaveIsFirstLane() && c) g_estat.InterlockedAdd(56, c);
#endif
	}
	g_sun[px] = vis;
}

// ---- candidates from last frame's image: bright surfaces ----------------------------------------------------
static const uint2 TILES = uint2(64, 36);
static const uint NTILES = 64 * 36, CELL_AT = 49152, CELL_LOOKS = 4;   // g_tiles, [CELL_AT ...): running shares of a tile's 64 cells
#ifdef GI_LIGHT
static const uint IMG_N = 2;
#else
static const uint IMG_N = 4;         // candidates per pixel
#endif
int2 tile_lo(uint2 t) { return int2(t * g_size.xy / float2(TILES)); }

// What last frame's image shows at a pixel of this one (moving things where they were)
bool lit_at(int2 q, float3 x, out float3 L) { return prev_radiance(shows_ent(q) ? x + g_entmv[q].xyz : x, L); }

// One group per tile, one thread per cell of it
groupshared float4 gs_t[64];   // the cell's light, what it has now and had in the cache, 1 = it was in both
[numthreads(64, 1, 1)]
void gi_tiles(uint3 gid : SV_GroupID, uint i : SV_GroupIndex)
{
	const uint tile = gid.x;
	const uint2 t = uint2(tile % TILES.x, tile / TILES.x);
	const int2 a = tile_lo(t), e = tile_lo(t + 1);
	uint seed = hash(tile * 64 + i) ^ hash(g_info.x + 4242u);
	float3 x = 0, L = 0, C; bool keep = false; float4 r = 0;
	{
		const int2 q = a + int2((float2(i & 7, i >> 3) + float2(rnd(seed), rnd(seed))) * 0.125 * float2(e - a));
		const float d = g_depth.Load(int3(q, 0));
		x = world_pos(float2(q) + 0.5, max(d, 1e-9));
		if (d > 0 && length(x - g_cam_pos.xyz) > 0.65 && !held_px(q) && lit_at(q, x, L))
		{
			keep = !shows_ent(q);
			float l = lum(L);
			[loop] for (uint j = 1; j < CELL_LOOKS; ++j)   // the picture alone: a look that isn't quite right only costs a little noise
			{
				const int2 q2 = a + int2((float2(i & 7, i >> 3) + float2(rnd(seed), rnd(seed))) * 0.125 * float2(e - a));
				const float v = lum(g_prev_lit.Load(int3(q2, 0)).rgb);
				l += v >= 0 && v < 65000 && g_depth.Load(int3(q2, 0)) > 0 ? v : 0;
			}
			r.x = l / CELL_LOOKS;
			if (keep && cache_read(cell_key(x), C)) r.yzw = float3(lum(L), lum(C), 1);
		}
	}
	gs_t[i] = r;
	GroupMemoryBarrierWithGroupSync();
	float4 s = 0; float to = 0;   // to: the light of the cells up to this one
	[loop] for (uint k = 0; k < 64; ++k) { s += gs_t[k]; if (k <= i) to += gs_t[k].x; }
	const float change = s.w >= 16 ? abs(s.y - s.z) / max(max(s.y, s.z), 1e-9) : 0;   // not where most of it is seen for the first time
	if (keep) cache_write(cell_key(x), L, change > 0.6 ? 1 : 30);
	const float least = s.x * (0.15 / 64) + 1e-12;   // no cell is impossible either
	g_tiles.Store(CELL_AT + (tile * 64 + i) * 4, asuint((to + least * (i + 1)) / (s.x + 64 * least)));
	if (i) return;
	g_tiles.Store(16 + tile * 4, asuint(s.x / 64));
	g_tiles.Store(16384 + tile * 4, asuint(smoothstep(0.55, 0.85, change)));
}
// Running sums over the tiles, a thread per row of them
groupshared float gs_row[64];
[numthreads(64, 1, 1)]
void gi_cdf(uint y : SV_GroupIndex)
{
	float sum = 0; uint x;
	if (y < TILES.y) [loop] for (x = 0; x < TILES.x; ++x) sum += asfloat(g_tiles.Load(16 + (y * TILES.x + x) * 4));
	gs_row[y] = sum;
	GroupMemoryBarrierWithGroupSync();
	if (y >= TILES.y) return;
	float total = 0, run = 0;
	[loop] for (x = 0; x < TILES.y; ++x) { total += gs_row[x]; if (x < y) run += gs_row[x]; }
	const float least = total * 0.1 / NTILES;   // no tile is impossible: it may hold a bright spot the looks missed
	run += least * (y * TILES.x);
	[loop] for (x = 0; x < TILES.x; ++x) { const uint at = 16 + (y * TILES.x + x) * 4; run += asfloat(g_tiles.Load(at)) + least; g_tiles.Store(at, asuint(run)); }
	if (y == TILES.y - 1) g_tiles.Store(0, asuint(run));
}
// 4096 draws from the tiles, in order: a pixel takes one with a single read instead of searching the sums
static const uint PICKS = 4096, PICK_AT = 25600;
[numthreads(64, 1, 1)]
void gi_pick(uint3 id : SV_DispatchThreadID)
{
	uint seed = hash(id.x + 77777u) ^ hash(g_info.x + 5151u);
	const float u = (id.x + rnd(seed)) / PICKS * asfloat(g_tiles.Load(0));
	uint lo = 0, hi = NTILES - 1;
	while (lo < hi) { const uint m = (lo + hi) >> 1; if (asfloat(g_tiles.Load(16 + m * 4)) > u) hi = m; else lo = m + 1; }
	const uint at = CELL_AT + lo * 256; const float v = rnd(seed); uint c0 = 0, c1 = 63;
	while (c0 < c1) { const uint m = (c0 + c1) >> 1; if (asfloat(g_tiles.Load(at + m * 4)) > v) c1 = m; else c0 = m + 1; }
	g_tiles.Store(PICK_AT + id.x * 4, lo * 64 + c0);
}
float tile_sum(int i) { return i < 0 ? 0 : asfloat(g_tiles.Load(16 + i * 4)); }
// A cell's pixels: [x, y)
int2 cell_lo(uint t, uint2 c) { const int2 a = tile_lo(uint2(t % TILES.x, t / TILES.x)), e = tile_lo(uint2(t % TILES.x, t / TILES.x) + 1); return a + int2(ceil(float2(c) * 0.125 * float2(e - a))); }
// Chance per pixel of being drawn
float pix_pdf(uint t, uint c, float total)
{
	const uint2 k = uint2(c & 7, c >> 3);
	const int2 s = max(cell_lo(t, k + 1) - cell_lo(t, k), 1);
	const uint at = CELL_AT + (t * 64 + c) * 4;
	return (tile_sum(t) - tile_sum((int)t - 1)) / total * (asfloat(g_tiles.Load(at)) - (c ? asfloat(g_tiles.Load(at - 4)) : 0)) / (s.x * s.y);
}
uint cell_of(uint t, int2 q)
{
	const int2 a = tile_lo(uint2(t % TILES.x, t / TILES.x)), e = tile_lo(uint2(t % TILES.x, t / TILES.x) + 1);
	const uint2 c = min(uint2((q - a) * 8 / max(e - a, 1)), 7u);
	return c.y * 8 + c.x;
}
// ... turned into a chance per solid angle seen from pw
float img_pdf(float ppix, float3 pw, float3 x, float3 nx)
{
	const float3 v = x - g_cam_pos.xyz, w = x - pw;
	const float dist = length(v), r = length(w);
	const float3 fwd = -float3(g_inv_view[0][2], g_inv_view[1][2], g_inv_view[2][2]);
	const float ca = max(dot(v, fwd) / dist, 0.05), cv = max(dot(nx, -v) / dist, 0.05), c2 = dot(nx, -w) / max(r, 1e-4);
	if (c2 <= 0.01) return 0;   // faces away from pw: no light from there
	const float px_angle = 4 * abs(g_inv_proj[0][0] * g_inv_proj[1][1]) * g_size.z * g_size.w * ca * ca * ca;
	return ppix * cv * r * r / (px_angle * dist * dist * c2);
}
// ... for a point a ray found: 0 unless this frame shows it
float img_pdf_of(float3 pw, float3 x, float total, uint nx)   // nx: its normal if known (pack_n)
{
	const float4 pc = mul(g_view_proj, float4(x, 1));
	if (pc.w <= 1e-4) return 0;
	const float2 uv = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5);
	if (any(uv < 0) || any(uv >= 1)) return 0;
	const int2 q = int2(uv * g_size.xy);
	const float d = g_depth.Load(int3(q, 0));
	if (d <= 0 || abs(pc.z / pc.w / d - 1) > 0.02 || length(x - g_cam_pos.xyz) < 0.65 || held_px(q)) return 0;
	uint2 t = min(uint2(uv * TILES), TILES - 1);
	t = uint2(int2(t) + int2(q >= tile_lo(t + 1)) - int2(q < tile_lo(t)));
	return img_pdf(pix_pdf(t.y * TILES.x + t.x, cell_of(t.y * TILES.x + t.x, q), total), pw, x, nx != 0xffffffffu ? oct_decode(float2(nx & 65535, nx >> 16) / 65535.0) : flat_normal(q, world_pos(float2(q) + 0.5, d), oct_decode(g_rt1.Load(int3(q, 0)).rg)));
}

int prev_lookup(float3 xs, out float3 L);
uint pack_n(float3 n) { const uint2 e = (uint2)(oct_encode(n) * 65535 + 0.5); return min(e.x | e.y << 16, 0xfffffffeu); }
// The normal of a point this frame shows
uint normal_at(float3 x)
{
	const float4 pc = mul(g_view_proj, float4(x, 1));
	const float2 uv = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5);
	if (pc.w <= 1e-4 || any(uv < 0) || any(uv >= 1)) return 0xffffffffu;
	const int2 q = int2(uv * g_size.xy);
	const float d = g_depth.Load(int3(q, 0));
	return d <= 0 || abs(pc.z / pc.w / d - 1) > 0.02 || held_px(q) ? 0xffffffffu : pack_n(flat_normal(q, world_pos(float2(q) + 0.5, d), oct_decode(g_rt1.Load(int3(q, 0)).rg)));
}
// Cosine-weighted direction around n
float3 cosine_dir(float3 n, float2 u, surface s)
{
	const float r = sqrt(u.x), phi = 2 * PI * u.y;
	const float3 t = normalize(abs(n.z) < 0.999 ? cross(n, float3(0, 0, 1)) : cross(n, float3(1, 0, 0)));
	const float3 d = normalize(t * (r * cos(phi)) + cross(n, t) * (r * sin(phi)) + n * sqrt(max(0, 1 - u.x)));
	return s.ent ? above(s, d) : d;
}
// A place neither the last picture nor the cache knows: lit by one of FC6's lamps, as a light grey surface would be
float3 lamp_bounce(float3 x, float3 dir, uint nx, inout uint seed)
{
#ifdef GI_LIGHT
	return 0;
#else
	if (!((uint)g_pt.z & 2) || !lamps_live()) return 0;
	uint i; const float p = lamp_pick(rnd(seed), i);
	if (p <= 0) return 0;
	const lamp l = lamp_at(i);
	const float3 o = x - dir * 0.03, v = l.p - o; const float d = max(length(v), 0.05);
	const float c = nx != 0xffffffffu ? saturate(dot(oct_decode(float2(nx & 65535, nx >> 16) / 65535.0), v) / d) : 0.5;   // its slope isn't known
	const float f = lamp_fc6(i, l, o, v, d) * c;
	if (f <= 0) return 0;
	RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
	RayDesc ray; ray.Origin = o; ray.Direction = v / d; ray.TMin = 0.01; ray.TMax = max(d - 0.3, 0.02);
	q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray);
	q.Proceed();
	return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT ? 0 : l.col * (0.3 * f * asfloat(g_lamps.Load(4)) / p);
#endif
}
// What a ray finds first and how bright that is. len: how far it got; card: it hit FC6's world; kind: 2 = sky
void first_hit(surface s, float3 dir, float dist0, bool write, inout uint seed, out float3 xs, out float3 L, out float len, out bool card, out uint nx, out uint kind)
{
	const float3 o = s.o;
	L = 0; len = 1e9; card = false; nx = 0xffffffffu; kind = 0;
	if (into(s, dir)) { xs = o + dir; return; }
	if (g_ento.w == 0 && !s.ent && screen_march(o, dir, dist0, seed, xs))   // only when moving things have no shapes of their own: else everything is found in the world
	{
		len = length(xs - o);
		if (!prev_radiance(xs, L)) cache_read(cell_key(xs), L);
		else if (write) cache_write(cell_key(xs), L);
	}
	else
	{
		RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		RayDesc ray; ray.Origin = o; ray.Direction = dir; ray.TMin = 0.01; ray.TMax = g_params.x;
		bool tri = false;
		for (uint go = 0; go < 2; ++go)
		{
			q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray);
			q.Proceed();
			tri = q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
			if (!tri || go || !stand_in(o + dir * q.CommittedRayT(), q.CommittedInstanceID())) break;
			ray.TMin = q.CommittedRayT() + 0.05;
		}
		float tp;
		ent_hit h;
		float tw = tri ? q.CommittedRayT() : g_params.x;
		bool blade = false;
		if (!s.held && rnd(seed) > leaf_lets(s.leaf) && leaves_at(dist0, rnd(seed)))   // grass and leaves, as FC6 draws them
		{ const float far = min(tw, LEAF_GI * leaf_less(dist0)), td = detail_leaf(o, dir, 0.02, far); if (td < far) { tw = td; tri = blade = true; } }
		bool body = hit_player(o, dir, tw, tp);
		const bool eh = ent_ray(s, dir, body ? tp : tw, body_mask(s), h);
		if (eh && h.body) { body = true; tp = h.t; }
		if (eh && !h.body)
		{
			// someone or something moving: its colour is where it was last frame. Not stored in the world cache.
			xs = h.x; len = h.t;
#ifdef GI_PT
			nx = pack_n(h.ng);
#endif
			if (!prev_radiance(h.xp, L)) cache_read(cell_key(xs), L);
		}
		else if (body) { xs = o + dir * tp; len = tp; }   // the body: no light from there
		else if (tri)
		{
			xs = o + dir * tw; len = tw; card = true;
			if (prev_radiance(xs, L)) { if (write && !blade) cache_write(cell_key(xs), L); }
			else if (!cache_read(cell_key(xs), L)) L = lamp_bounce(xs, dir, 0xffffffffu, seed);
		}
		else
		{
			xs = o + dir * 10000.0; kind = 2;
#ifdef GI_PT
			len = 10000;
#endif
			L = night(sky_radiance(dir, write)) * sky_share(dir);
		}
	}
#ifdef GI_PT
	if (nx == 0xffffffffu && kind == 0) nx = normal_at(xs);
#endif
	if (kind != 2) L = through(o, xs, L);
}
[numthreads(8, 8, 1)]
void gi_initial(uint3 id : SV_DispatchThreadID)
{
	const int2 g = int2(id.xy);
	if (off_grid(g)) return;
	const int2 px = grid_px(g);
	const uint cur = g_info.y & 1;
	const float d = g_depth.Load(int3(px, 0));
	if (d <= 0)
	{
		g_geo[cur][g] = 0; g_tmpA[g] = 0; g_tmpB[g] = 0;
#ifdef GI_AO
		g_ao[px] = 1;
#endif
		return;
	}
	float3 pw = world_pos(float2(px) + 0.5, d);
	const float3 n = oct_decode(g_rt1.Load(int3(px, 0)).rg);
	g_geo[cur][g] = float4(oct_encode(n), d, held_px(px) ? 2 : 1);

	uint seed = hash(g.x + g.y * 65536u) ^ hash(g_info.x * 0x9e3779b9u);
	// cosine-weighted direction around n
	const float u1 = rnd(seed), u2 = rnd(seed);
	const float dist0 = length(pw - g_cam_pos.xyz);
	surface s = surface_at(px, pw, n, dist0);
	if (!s.ent) s.o = seat(px, s.o, s.ng, dist0);
	pw = s.p;
	const float3 o = s.o;
	const float3 dir = cosine_dir(n, float2(u1, u2), s);
	const float c = max(dot(n, dir), 1e-4);
	const bool write = ((g.x ^ g.y ^ g_info.x) & 3) == 0;   // cache updates from a quarter of the pixels
	float3 xs, L;
	float free; bool card; uint nx, kind;   // free: how far this ray got: the same cosine rays ambient occlusion needs (GI_AO)
	first_hit(s, dir, dist0, write, seed, xs, L, free, card, nx, kind);
	kind |= 1;
#ifdef GI_AO
	// full resolution GI: no occlusion ray of its own
	const float4 vp = mul(g_inv_proj, float4((px + 0.5) * g_size.zw * float2(2, -2) + float2(-1, 1), d, 1));
	const float radius = g_aop.x + abs(vp.z / vp.w) * g_aop.y;
	float3 unused;
	if (free < radius && card && prev_lookup(xs, unused) == 2) free = radius;   // a gap in a leaf card
	g_ao[px] = saturate(free / radius);
#endif
	// A direction that only skims this pixel's bump is rare, so it would count for a lot; next door, where the bump leans the
	// other way, the same light arrives head-on and all of that weight counts. Passed on and on, light bubbled up on rough
	// walls. Below 0.2 the weight stays put, which costs about 1% of the light.
	const float cs = max(c, 0.2);
	float ph = lum(L) * c, W = ph > 0 ? PI / cs : 0;   // 1 / pdf for a single candidate
	const float total = ((uint)g_aop.w & 4) ? asfloat(g_tiles.Load(0)) : 0;
	float jump = 0;   // share of this pixel's light (before shadows) that wasn't there a moment ago: history counts for less
	float base = ph * W, asum = 0, aph = 0;   // weights: the pixel's own ray, the other candidates together; the one chosen among them:
	float3 ax = 0, aL = 0; bool afx = false; uint an = 0xffffffffu;
	if (total > 0)
	{
		// candidates from the image; each one's weight counts every way it could have been drawn (balance heuristic)
		float isum = 0, iph = 0, inew = 0;
		float3 ix = 0, iL = 0; float3 inn = 0;
		for (uint k = 0; k < IMG_N; ++k)
		{
			const uint lo = g_tiles.Load(PICK_AT + min((uint)((k + rnd(seed)) / IMG_N * PICKS), PICKS - 1) * 4);
			const uint tile = lo >> 6; const uint2 cl = uint2(lo & 7, (lo >> 3) & 7);
			const int2 ta = cell_lo(tile, cl), te = max(cell_lo(tile, cl + 1), ta + 1);
			const int2 q = ta + int2(float2(rnd(seed), rnd(seed)) * float2(te - ta));
			const float qd = g_depth.Load(int3(q, 0));
			if (qd <= 0) continue;
			const float3 x = world_pos(float2(q) + 0.5, qd);
			const float ci = dot(n, normalize(x - pw));
			float3 Li;
			if (ci <= 0 || length(x - g_cam_pos.xyz) < 0.65 || held_px(q) || length(x - pw) < 0.03 || !lit_at(q, x, Li)) continue;
			if (dot(x - pw, s.ng) < 0.001) continue;   // on the same flat surface
			const float3 qn = flat_normal(q, x, oct_decode(g_rt1.Load(int3(q, 0)).rg));
			const float pi_ = img_pdf(pix_pdf(tile, lo & 63, total), pw, x, qn);
			if (pi_ <= 0) continue;
			const float phi = lum(Li) * ci, w = phi / (max(ci, 0.2) / PI + IMG_N * pi_);
			isum += w; inew += w * asfloat(g_tiles.Load(16384 + tile * 4));
			if (rnd(seed) * isum < w) { ix = x; iL = Li; iph = phi; inn = qn; }
		}
		base = ph > 0 ? ph / (cs / PI + IMG_N * img_pdf_of(pw, xs, total, nx)) : 0;
		asum = isum; ax = ix; aL = iL; aph = iph; an = pack_n(inn);
		jump = inew / max(base + isum, 1e-12);
	}
	const float ftotal = fx_live() ? asfloat(g_fx.Load(0)) : 0;
	if (ftotal > 0)
	{
		const uint tiles = g_fx.Load(8) * g_fx.Load(12);
		float fsum = 0, fph = 0;
		float3 fp = 0, fL = 0;
		for (uint k = 0; k < FX_N; ++k)
		{
			// a spot, the more power the likelier: first its tile, then the spot
			float u = (k + rnd(seed)) / FX_N * ftotal;
			uint lo = 0, hi = tiles - 1;
			while (lo < hi) { const uint m = (lo + hi) >> 1; if (asfloat(g_fx.Load(64 + m * 4)) > u) hi = m; else lo = m + 1; }
			if (lo) u -= asfloat(g_fx.Load(60 + lo * 4));
			const uint base = 65600 + lo * 2048;
			lo = 0; hi = 63;
			while (lo < hi) { const uint m = (lo + hi) >> 1; if (asfloat(g_fx.Load(base + m * 32 + 12)) > u) hi = m; else lo = m + 1; }
			const uint at = base + lo * 32;
			const float3 x = asfloat(g_fx.Load3(at + 16)); const float near_ = fx_soft(at, x, pw);
			const float3 E = -asfloat(g_fx.Load3(at)) * near_;
			if (!is_fx(E)) continue;
			const float gm = geom(n, pw, x, E), w = gm * near_ * ftotal / FX_N;   // brightness x area / chance = the total power
			fsum += w;
			if (rnd(seed) * fsum < w) { fp = x; fL = E; fph = lum(-E) * gm; }
		}
		const float share = fsum / max(fsum + base + asum, 1e-12);
		jump = lerp(jump, smoothstep(0.15, 0.6, asfloat(g_fx.Load(4))), share);   // an explosion, a flame going out
		asum += fsum;
		if (fsum > 0 && rnd(seed) * asum < fsum) { ax = mark_lamp(fp, false); aL = fL; aph = fph; afx = true; }
	}
	if (((uint)g_pt.z & 2) && lamps_live())   // lamps, where FC6's own light from them ends
	{
		float lsum = 0, lph = 0; float3 lp = 0, lL = 0;
		const float scale = asfloat(g_lamps.Load(4)) * g_pt.w * PI;
		for (uint k = 0; k < LAMP_N; ++k)
		{
			uint i; const float p = lamp_pick((k + rnd(seed)) / LAMP_N, i);
			if (p <= 0) continue;
			const lamp l = lamp_at(i);
			const float3 v = l.p - pw; const float dl = max(length(v), 1e-3);
			const float3 E = -l.col * (scale * lamp_rest(l, dl) * lamp_cone(l, v, dl));
			if (!is_fx(E)) continue;
			const float gm = geom(n, pw, l.p, E), w = lum(-E) * gm / (p * LAMP_N);
			lsum += w;
			if (rnd(seed) * lsum < w) { lp = l.p; lL = E; lph = lum(-E) * gm; }
		}
		asum += lsum;
		if (lsum > 0 && rnd(seed) * asum < lsum) { ax = mark_lamp(lp, true); aL = lL; aph = lph; afx = true; }
	}
	if (asum > 0)   // one shadow ray for whichever was chosen
	{
		asum = seen(asum, base, s, ax, dist0, afx, seed);
		if (asum > 0 && rnd(seed) * (base + asum) < asum) { xs = ax; L = afx ? aL * through(pw, ax) : through(pw, ax, aL); ph = aph; nx = an; kind = 0; }
	}
	W = ph > 0 ? (base + asum) / ph : 0;
	g_tmpA[g] = float4(xs, W);
	g_tmpB[g] = float4(L, jump);
#ifdef GI_PT
	g_resC[0][g] = uint4(W > 0 ? hash(g.x + g.y * 65536u + g_info.x * 0x9e3779b9u) | 1u : 0, nx, (uint)(u1 * 65535 + 0.5) | (uint)(u2 * 65535 + 0.5) << 16, kind);
#endif
}

struct reservoir { float3 xs; float3 L; float W; float M; };
reservoir load_res(RWTexture2D<float4> a, RWTexture2D<float4> b, int2 q)
{
	const float4 x = a[q], y = b[q];
	reservoir r; r.xs = x.xyz; r.W = x.w; r.L = y.rgb; r.M = y.a;
	return r;
}

// A pixel that shows far more light than the 8x8 around it holds one lucky find. Spread to the neighbours and kept for
// 20 frames it would be a bubble of light: cut to 6 x the others' mean. Where only a few hold light at all, nothing is cut.
groupshared float gs_v[64];
float calm(uint gi, float v)   // call from every thread; returns what to multiply W with
{
	gs_v[gi] = v;
	GroupMemoryBarrierWithGroupSync();
	float sum = 0, n = 0;
	[loop] for (uint i = 0; i < 64; ++i) if (i != gi && gs_v[i] > 0) { sum += gs_v[i]; n += 1; }
	const float most = 6 * sum / max(n, 1);
	return n >= 20 && v > most ? most / v : 1;
}

float temporal_px(int2 g)
{
	if (off_grid(g)) return 0;
	const uint cur = g_info.y & 1, prv = cur ^ 1;
	const float4 geo = g_geo[cur][g];
	if (geo.w == 0) { g_resA[cur][g] = 0; g_resB[cur][g] = 0; return 0; }
	const float3 n = oct_decode(geo.xy), pic = world_pos(float2(grid_px(g)) + 0.5, geo.z), pw = true_pos(grid_px(g), pic);
	uint seed = hash(g.x * 7 + g.y * 131071u) ^ hash(g_info.x + 12345u);

	reservoir s = load_res(g_tmpA, g_tmpB, g);
	const float jump = s.M, shaken = max(jump, quake());
	s.M = 1;
	float ps = phat(n, pw, s.xs, s.L);
	float wsum = 0, M = 0;
	bool have_prev = false;
	reservoir p; float pp = 0;
	if (g_info.z & 1)
	{
		const int2 rp = grid_px(g);
		const float4 pc = mul(g_prev_view_proj, float4(moved(rp) ? pic + g_entmv[rp].xyz : pic, 1));
		if (pc.w > 1e-4)
		{
			const float3 ndc = pc.xyz / pc.w;
			const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
			const int2 q = min(int2(uv * g_grid.xy), int2(g_grid.xy) - 1);
			if (all(uv >= 0) && all(uv < 1))
			{
				const float4 g2 = g_geo[prv][q];
				// Normals: a loose test. Grass and leaves change normal from pixel to pixel and the GI grid samples a
				// different pixel each frame; a strict test threw their history away every frame (sparkle, flicker).
				if (g2.w > 0 && dot(n, oct_decode(g2.xy)) > 0.5 && abs(ndc.z / g2.z - 1) < 0.05)
				{
					p = load_res(g_resA[prv], g_resB[prv], q);
					p.L *= expo_step();
					if (is_fx(p.L)) p.L = fx_now(p.xs, p.L, pw);
					p.M = min(p.M, lerp(g_params.z, min(g_params.z, 0.2), shaken));
					// where the sample came from, the light may have gone (or come) since: take what is there now
					float3 Ln;
					if (!is_fx(p.L) && ((uint)g_aop.w & 4) && prev_radiance(p.xs, Ln))
					{
						Ln = through(pw, p.xs, Ln);
						const float a = lum(p.L), b = lum(Ln), k = min(a, b) / max(max(a, b), 1e-9);
						if (k < 0.5) { p.L = Ln; p.M *= saturate(4 * k); }
					}
					pp = phat(n, pw, p.xs, p.L);
					have_prev = p.M > 0 && p.W > 0 && pp > 0;
				}
			}
		}
	}
	// Firefly limit relative to the history: a new sample may be at most 8x the history's mean brightness here
	// (sun or sky seen through a gap in the leaves). No absolute level, so it works at any exposure or HDR setup.
	if (have_prev)
	{
		const float hist = pp * p.W, fresh = ps * s.W;
		const float most = lerp(8, 10000, jump);   // an effect's light is aimed at, so it has no such sparkles
		if (fresh > most * hist) s.W *= most * hist / fresh;
	}
	wsum = ps * s.W * s.M; M = s.M;
	if (have_prev)
	{
		const float w = pp * p.W * p.M;
		wsum += w; M += p.M;
		if (rnd(seed) * wsum < w) { s = p; ps = pp; }
	}
	const float W = ps > 0 ? wsum / (M * ps) : 0;
	g_resA[cur][g] = float4(s.xs, W);
	g_resB[cur][g] = float4(s.L, M);
	return ps * W;
}
[numthreads(8, 8, 1)]
void gi_temporal(uint3 id : SV_DispatchThreadID, uint gi : SV_GroupIndex)
{
	const int2 g = int2(id.xy);
	const float k = calm(gi, temporal_px(g));
	if (k < 1) g_resA[g_info.y & 1][g].w *= k;
}

[numthreads(8, 8, 1)]
void gi_spatial(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);   // grid cell
	if (off_grid(px)) return;
	const uint cur = g_info.y & 1;
	const float4 geo = g_geo[cur][px];
	if (geo.w == 0) { g_tmpA[px] = 0; return; }
	const float3 n = oct_decode(geo.xy), pic = world_pos(float2(grid_px(px)) + 0.5, geo.z), pw = true_pos(grid_px(px), pic);
	const bool held = held_px(grid_px(px));   // the hand and what is behind it share no light
	uint seed = hash(px.x * 31 + px.y * 8191u) ^ hash(g_info.x + 999u);

	reservoir s = load_res(g_resA[cur], g_resB[cur], px);
	float ps = phat(n, pw, s.xs, s.L);
	float wsum = ps * s.W * s.M, M = s.M;
	for (uint k = 0; k < 5; ++k)
	{
		const float a = 2 * PI * rnd(seed), r = g_params.y * g_grid.z * sqrt(rnd(seed));   // radius in render pixels
		const int2 q = px + int2(round(float2(cos(a), sin(a)) * r));
		if (any(q < 0) || off_grid(q) || all(q == px)) continue;
		const float4 g2 = g_geo[cur][q];
		if (g2.w == 0 || dot(n, oct_decode(g2.xy)) < 0.7 || abs(g2.z / geo.z - 1) > 0.1 || held_px(grid_px(q)) != held) continue;
		reservoir p = load_res(g_resA[cur], g_resB[cur], q);
		const float pp = phat(n, pw, p.xs, p.L);
		const float w = pp * p.W * p.M;
		wsum += w; M += p.M;
		if (rnd(seed) * wsum < w) { s = p; ps = pp; }
	}
	const float W = ps > 0 ? wsum / (M * ps) : 0;
	float3 gi = abs(s.L) * geom(n, pw, s.xs, s.L) * W / PI;
	if (((uint)g_aop.w & 2) && ps > 0)
	{
		const float dist0 = length(pic - g_cam_pos.xyz);
		surface from = surface_at(grid_px(px), pic, n, dist0); if (!from.ent) from.o = seat(grid_px(px), from.o, from.ng, dist0);
		if (blocked(from, s.xs, dist0, is_fx(s.L), seed)) gi = 0;
	}
	const float l = lum(gi);
	if (!(l == l) || l < 0 || any(gi != gi)) gi = 0;   // (fireflies: relative limits in gi_temporal and gi_upsample)
	g_tmpA[px] = float4(gi, min(length(s.xs - pw), 1000));   // grid size: gi_upsample writes g_gi; .a = hit distance (for RELAX / REBLUR)
}

// Grid -> render size: the 2x2 grid samples around the pixel, bilinear weights times depth and normal
// similarity (no bleeding across edges). At GI resolution 100% the grid is the render size and this is a copy.
// Bounce light far above what the picture is like: film-like, it goes on growing, but slower (fires side by side, a blast in a dark room: 100
// times the usual brightness becomes 28), and turns paler instead of painting everything orange.
float3 knee(float3 c)
{
	if (g_wstats.Load(16460) == 0) return c;
	const float y = lum(c), K = 8 * max(exp2(asfloat(g_wstats.Load(16452))), 1e-9);
	if (!(y > K)) return c;
	const float y2 = K * (1 + log(y / K)), s = y2 / y;
	return lerp(y2.xxx, c * s, 0.6 + 0.4 * s);
}
[numthreads(8, 8, 1)]
void gi_upsample(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (px.x >= (int)g_size.x || px.y >= (int)g_size.y) return;
	const float d = g_depth.Load(int3(px, 0));
	if (d <= 0) { g_gi[px] = 0; return; }
	const uint cur = g_info.y & 1;
	const float3 n = oct_decode(g_rt1.Load(int3(px, 0)).rg);
	const float2 gp = (float2(px) + 0.5) * g_grid.z - grid_jitter();   // where this pixel sits among the grid samples
	const int2 b = int2(floor(gp));
	const float2 f = gp - b;
	float3 sum = 0; float wsum = 0, best = -1; float3 nearest = 0; float hit = 0;
	float3 v[4]; float w[4], s[4], l[4], h[4];
	[unroll] for (int i = 0; i < 4; ++i)
	{
		const int x = i & 1, y = i >> 1;
		const int2 q = clamp(b + int2(x, y), int2(0, 0), int2(g_grid.xy) - 1);
		const float4 geo = g_geo[cur][q];
		const float4 ta = g_tmpA[q];
		v[i] = ta.rgb; h[i] = ta.a; l[i] = lum(v[i]);
		const float wb = (x ? f.x : 1 - f.x) * (y ? f.y : 1 - f.y) + 1e-3;
		const float wd = exp(-abs(geo.z / d - 1) * 60);
		const float wn = pow(saturate(dot(n, oct_decode(geo.xy))), 8);
		s[i] = geo.w == 0 ? -1 : wd * wn;
		w[i] = geo.w == 0 ? 0 : wb * wd * wn;
	}
	// A sample more than 4x brighter than every other usable sample around it is a firefly: limit it to that
	[unroll] for (int i = 0; i < 4; ++i)
	{
		float mo = 0; bool any_other = false;
		[unroll] for (int j = 0; j < 4; ++j) if (j != i && s[j] >= 0) { mo = max(mo, l[j]); any_other = true; }
		if (any_other && l[i] > 4 * mo + 1e-6) v[i] *= (4 * mo) / l[i];
	}
	[unroll] for (int i = 0; i < 4; ++i)
	{
		if (s[i] < 0) continue;
		sum += v[i] * w[i]; wsum += w[i];
		if (s[i] > best) { best = s[i]; nearest = v[i]; hit = h[i]; }
	}
	g_gi[px] = float4(knee(wsum > 1e-4 ? sum / wsum : nearest), hit);
}

// ---- ocean ------------------------------------------------------------------------------------------------
groupshared uint gs_max[64];
groupshared uint gs_idx[64];

[numthreads(64, 1, 1)]
void water_level(uint3 gt : SV_GroupThreadID)
{
	const uint t = gt.x;
	uint best = 0, bi = 0;
	for (uint i = 0; i < 32; ++i)
	{
		const uint b = t * 32 + i, c = g_wstats.Load(b * 8);
		if (c > best) { best = c; bi = b; }
	}
	gs_max[t] = best; gs_idx[t] = bi;
	GroupMemoryBarrierWithGroupSync();
	for (uint st = 32; st > 0; st >>= 1)
	{
		if (t < st && gs_max[t + st] > gs_max[t]) { gs_max[t] = gs_max[t + st]; gs_idx[t] = gs_idx[t + st]; }
		GroupMemoryBarrierWithGroupSync();
	}
	if (t == 0)
	{
		float level = asfloat(g_wstats.Load(16384));
		uint valid = g_wstats.Load(16388), since = g_wstats.Load(16392);
		const uint c = gs_max[0], b = gs_idx[0];
		if (g_winfo.y) { level = g_water.w; valid = 1; since = 0; }
		else if (c >= 150)
		{
			float zs = 0, cs = 0;
			for (int k = -1; k <= 1; ++k)
			{
				const int bb = (int)b + k;
				if (bb < 0 || bb >= 2048) continue;
				const uint cc = g_wstats.Load(bb * 8), sm = g_wstats.Load(bb * 8 + 4);
				zs += cc * (bb - 512.0) + sm / 1024.0; cs += cc;
			}
			const float m = zs / max(cs, 1.0);
			level = (valid && abs(m - level) < 3) ? lerp(level, m, 0.1) : m;
			valid = 1; since = 0;
		}
		else if (++since > 36000) valid = 0;   // no water seen for ~10 min: find it again (the next that is seen sets it at once)
		if (!(level == level)) { level = 0; valid = 0; }
		g_wstats.Store(16384, asuint(level)); g_wstats.Store(16388, valid); g_wstats.Store(16392, since);
		g_wstats.Store(16396, c); g_wstats.Store(16400, 0); g_wstats.Store(16404, 0); g_wstats.Store(16408, 0);
	}
	AllMemoryBarrierWithGroupSync();
	for (uint j = 0; j < 32; ++j) g_wstats.Store2((t * 32 + j) * 8, uint2(0, 0));
}

// Swimming: FC6's eye sits right at the surface (within a few cm of the detected level, either side) and it
// still draws the view from above the water. The reflecting plane then stays just under the eye. Only an eye
// more than SUBMERGED below the level is under water.
static const float SUBMERGED = 0.35;
float sea_plane(float level, float camz) { return min(level, camz - 0.02); }

// ---- ocean surface ----------------------------------------------------------------------------------------
// Four travelling waves (deep-water speeds, slowed for a calm sea). The pixel's footprint on the water decides
// which are drawn: a wave shorter than ~8 footprints fades out and its slope variance becomes roughness instead
// (the distance LOD: far water turns glossy instead of shimmering).
static const float WAVE_L[4] = { 11.0, 5.3, 2.3, 0.95 };   // wavelength (m)
static const float WAVE_A[4] = { 0.3, 2.2, 4.1, 5.5 };     // direction (rad)
static const float WAVE_S[4] = { 1.0, 0.8, 0.6, 0.45 };    // share of the slope setting

float2 wave_slope(float2 x, float t, float foot, float amp, out float var)
{
	float2 g = 0;
	var = 0;
	[unroll] for (int i = 0; i < 4; ++i)
	{
		const float k = 2 * PI / WAVE_L[i], w = 0.7 * sqrt(9.81 * k);
		const float2 dir = float2(cos(WAVE_A[i]), sin(WAVE_A[i]));
		const float s = amp * WAVE_S[i];
		const float vis = saturate(2 - foot * 8 / WAVE_L[i]);   // all of it below L/8, none past L/4
		g += dir * (s * vis * cos(k * dot(dir, x) - w * t + i * 1.7));
		var += s * s * 0.5 * (1 - vis * vis);
	}
	return g;
}

// Where last frame's image shows the point xs. 1 = there (L = its colour); 2 = the image shows something farther
// away or sky there, so the ray hit a see-through part of an alpha-tested card (L = what's behind it);
// 0 = hidden behind something nearer, or off screen.
int prev_lookup(float3 xs, out float3 L)
{
	L = 0;
	if (!(g_info.z & 2)) return 0;
	const float4 pc = mul(g_prev_view_proj, float4(xs, 1));
	if (pc.w <= 1e-4) return 0;
	const float3 ndc = pc.xyz / pc.w;
	const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
	if (any(uv < 0) || any(uv >= 1) || ndc.z <= 0) return 0;
	const int2 q = int2(uv * g_size.xy);
	L = g_prev_lit.Load(int3(q, 0)).rgb;
	if (!(all(L == L) && all(L < 65000))) { L = 0; return 0; }
	const float d0 = g_prev_depth.Load(int3(q, 0));
	if (d0 <= 0) return 2;
	L = shore_tame(xs, calm_blue(clear(uv, pc.w * ndc.z / d0, L)));
	const float r = d0 / ndc.z;   // (distance to the point) / (distance to what the image shows): reversed infinite Z
	if (r > 1.04) return 0;
	return r < 0.85 ? 2 : 1;
}

// The same for a point of FC6's fixed world. The picture may show someone right in front of it (within prev_lookup's
// tolerance): their colour isn't the wall's, and taking it left a trail of them in reflections.
int prev_fixed(float3 xs, out float3 L)
{
	const int r = prev_lookup(xs, L);
	if (r != 1 || g_ento.w < 0.5) return r;
	const float4 pc = mul(g_prev_view_proj, float4(xs, 1));
	const int2 q = int2(float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5) * g_size.xy), last = int2(g_size.xy) - 1;
	[unroll] for (int i = 0; i < 5; ++i)
	{
		const int2 o = i == 0 ? int2(0, 0) : i == 1 ? int2(2, 0) : i == 2 ? int2(-2, 0) : i == 3 ? int2(0, 2) : int2(0, -2);
		if (g_entmv[clamp(q + o, 0, last)].a > 0.5) { L = 0; return 0; }
	}
	return 1;
}

// Far field: geometry past the TLAS (FC6 keeps only the nearer world in it). March the ray through last frame's
// depth in growing steps out to 20 km; the first point that falls just behind a visible surface takes its colour.
bool far_field(float3 p, float3 rd, float t0, out float3 L, out float th)
{
	L = 0; th = 0;
	if (!(g_info.z & 2)) return false;
	const float k = pow(20000 / t0, 1.0 / 24);
	float t = t0;
	for (uint i = 0; i < 24; ++i, t *= k)
	{
		const float4 pc = mul(g_prev_view_proj, float4(p + rd * t, 1));
		if (pc.w <= 1e-4) return false;
		const float3 ndc = pc.xyz / pc.w;
		const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
		if (any(uv < 0) || any(uv >= 1)) return false;
		const int2 q = int2(uv * g_size.xy);
		const float d0 = g_prev_depth.Load(int3(q, 0));
		if (d0 <= 0 || ndc.z <= 0) continue;
		const float r = d0 / ndc.z;
		if (r > 1 && r < k * 1.15)
		{
			L = shore_tame(p + rd * t, calm_blue(clear(uv, pc.w * ndc.z / d0, g_prev_lit.Load(int3(q, 0)).rgb)));
			th = t / sqrt(k);
			return all(L == L) && all(L < 65000);
		}
	}
	return false;
}

// One reflection ray: rgb radiance, a = hit distance (65000 = sky), -1 = nothing known about the hit
float4 water_ray_clear(float3 p, float3 rd)
{
	float t0 = 0.02;
	float3 L;
	ent_hit h;
	if (leaves_at(length(p - g_cam_pos.xyz), 0.5)) { const float tl = detail_leaf(p, rd, 0.02, 2.5); if (tl < 2.5 && prev_fixed(p + rd * tl, L) == 1) return float4(L, tl); }   // reeds, grass on the shore
	const bool eh = ent_closest(p, rd, t0, g_water.z, 11, h);   // swimmers, boats, people on the shore
	for (uint seg = 0; seg < 4; ++seg)
	{
		if (eh && t0 >= h.t) break;
		RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
		RayDesc ray; ray.Origin = p; ray.Direction = rd; ray.TMin = t0; ray.TMax = eh ? h.t : g_water.z;
		q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray);
		q.Proceed();
		if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) break;
		const float th = q.CommittedRayT();
		const float3 xs = p + rd * th;
		const int vis = prev_fixed(xs, L);
		if (vis == 1) return float4(L, th);
		if (vis == 0) return cache_read(cell_key(xs), L) ? float4(L, th) : float4(0, 0, 0, -1);
		t0 = th + 0.05;   // a gap in a leaf card: keep going
		if (seg == 3) return float4(L, th);
	}
	if (eh) return prev_lookup(h.xp, L) == 1 ? float4(L, h.t) : float4(0, 0, 0, -1);
	float th;
	if (far_field(p, rd, max(t0, 30.0), L, th)) return float4(L, min(th, 60000.0));
	return float4(sky_radiance(rd, false), 65000);
}
float4 water_ray(float3 p, float3 rd)
{
	const float4 r = water_ray_clear(p, rd);
	return r.a > 0 && r.a < 65000 ? float4(through(p, p + rd * min(r.a, 8990), r.rgb), r.a) : r;
}

// Sunlight on the ground under water. Waves bend it, so it gathers in lines and leaves the rest darker. Where a bundle of
// light ends up: x + h * k * slope(x). How much it is squeezed on the way is 1 / the determinant of that map's derivative.
float caustic(float2 x, float h, float t)
{
	static const float L[5] = { 1.9, 1.27, 0.83, 0.61, 0.43 }, A[5] = { 0.2, 1.35, 2.5, 3.9, 5.2 };   // wavelengths (m), directions
	x += 0.22 * float2(sin(1.3 * x.y + 0.5 * t), sin(1.1 * x.x - 0.4 * t));   // no endless straight ridges
	float3 H = 0;   // second derivatives: xx, yy, xy
	[unroll] for (int i = 0; i < 5; ++i)
	{
		const float k = 2 * PI / L[i]; const float2 d = float2(cos(A[i]), sin(A[i]));
		H += float3(d.x * d.x, d.y * d.y, d.x * d.y) * (-0.11 * k * sin(k * dot(d, x) - 0.55 * sqrt(9.81 * k) * t + i * 1.7));
	}
	h = min(h, 1.2);   // deeper down the lines cross and blur
	H *= 0.25 * h;     // 1 - 1 / 1.33
	const float det = (1 + H.x) * (1 + H.y) - H.z * H.z;
	return min(1 / max(abs(det), 0.2), 4) / (1 + 0.2 * pow(h, 2.3));   // (the light stays the same on average)
}

// The water this pixel shows. FC6 draws water of any kind (sea, rivers, falls) without writing depth; watershape.hpp draws the
// same shapes again to get it. Until that works (its pipelines are made in the background): the sea as one plane.
bool water_here(int2 px, float d, out float3 ps, out float3 ng, out bool shape)
{
	ps = 0; ng = float3(0, 0, 1); shape = g_winfo.w != 0;
	const float3 cam = g_cam_pos.xyz;
	if (shape)
	{
		if (!(g_stencil.Load(int3(px, 0)).g & 0x20)) return false;
		const float w = g_wdepth.Load(int3(px, 0));
		if (w <= 0)
		{
			// Marked as water, but none of the shapes drawn again covers it: the open sea far out. Level water, once the level is known.
			const float far_level = asfloat(g_wstats.Load(16384)); const float3 out_ = normalize(world_pos(float2(px) + 0.5, 0.5) - cam);
			if (g_wstats.Load(16388) == 0 || cam.z <= far_level || out_.z >= -1e-4) return false;
			const float far_t = (far_level - cam.z) / out_.z; ps = cam + out_ * far_t;
			return far_t > 100 && far_t < 30000 && (d <= 0 || far_t < length(world_pos(float2(px) + 0.5, d) - cam));
		}
		if (w < d * 0.9995) return false;
		ps = world_pos(float2(px) + 0.5, w);
		// its flat normal: along each axis the neighbour that goes on straighter
		const int2 last = int2(g_size.xy) - 1; float3 e[2];
		[unroll] for (uint i = 0; i < 2; ++i)
		{
			const int2 o = i ? int2(0, 1) : int2(1, 0), a = px + o, b = px - o;
			const float wa = all(a <= last) ? g_wdepth.Load(int3(a, 0)) : 0, wb = all(b >= 0) ? g_wdepth.Load(int3(b, 0)) : 0;
			const bool fwd = wb <= 0 || (wa > 0 && abs(wa - w) < abs(wb - w)); const float wn = fwd ? wa : wb;
			if (wn <= 0) return cam.z > ps.z;   // (from below there is no mirror image)
			e[i] = (world_pos(float2(fwd ? a : b) + 0.5, wn) - ps) * (fwd ? 1 : -1);
		}
		const float3 c = cross(e[0], e[1]); const float l = length(c);
		if (l > 1e-12) { ng = c / l; if (ng.z < 0) ng = -ng; }
		if (dot(ng, cam - ps) <= 0)   // the far side of a wave, or the surface from below
		{
			if (cam.z < ps.z) return false;
			ng = float3(0, 0, 1);
		}
		// far away a pixel's depth step is larger than a wave: level water there
		const float far = saturate(length(ps - cam) / 150 - 1);
		if (ng.z > 0.9) ng = normalize(lerp(ng, float3(0, 0, 1), far));
		return true;
	}
	const float level = asfloat(g_wstats.Load(16384));
	if (g_wstats.Load(16388) == 0 || cam.z <= level - SUBMERGED) return false;
	const float3 dir = normalize(world_pos(float2(px) + 0.5, 0.5) - cam);
	if (dir.z >= -1e-4) return false;
	const float t = (sea_plane(level, cam.z) - cam.z) / dir.z, dop = d > 0 ? length(world_pos(float2(px) + 0.5, d) - cam) : 1e30;
	ps = cam + dir * t;
	return t < dop - 0.05 && t < 30000;
}

// Runs right before the guides (rr_prep), when FC6 has drawn its water
[numthreads(8, 8, 1)]
void water_trace(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (px.x >= (int)g_size.x || px.y >= (int)g_size.y) return;
	const float d = g_depth.Load(int3(px, 0));
	float4 o = 0, surf = 0;
	float light = 1;
	const float3 cam = g_cam_pos.xyz;
	float3 ps, ng; bool shape;
	if (water_here(px, d, ps, ng, shape))
	{
		const float3 dir = normalize(ps - cam);
		const float t = length(ps - cam), down = max(-dot(dir, ng), 1e-4);
		// the pixel's footprint on the water, stretched at grazing angles
		const float3 dir2 = normalize(world_pos(float2(px) + float2(0.5, 1.5), 0.5) - cam);
		const float foot = t * length(dir2 - dir) / max(down, 0.03);
		float var;
		const float level = smoothstep(0.9, 0.995, ng.z);   // running water: its shape is in the mesh, only ripples on top
		const float2 sl = wave_slope(ps.xy, g_water.x, foot, asfloat(g_winfo.z) * lerp(0.5, 1, level), var);
		const float rough = sqrt(g_water.y * g_water.y + var);
		surf = float4(rough, ng.xy, t);
		// The sea level from the water itself (rr_prep finds it at shorelines only: none on a boat or far out). One pixel in 8 x 8, of level water.
		if (shape && all((px & 7) == 0) && g_wdepth.Load(int3(px, 0)) > 0 && ng.z > 0.98 && t > 3)
		{
			const int b = (int)floor(ps.z) + 512;
			if (b >= 0 && b < 2048) { g_wstats.InterlockedAdd(b * 8, 1); g_wstats.InterlockedAdd(b * 8 + 4, (uint)((ps.z - floor(ps.z)) * 1024)); }
		}
		uint seed = hash(px.x + px.y * 65536u) ^ hash(g_info.x * 0x9e3779b9u + 17u);
		o.a = -1;
		if (ng.z > 0.5)   // steeper: a fall, white water without a mirror image
		{
			const float u1 = rnd(seed), u2 = rnd(seed);
			const float r = rough * sqrt(u1), ph = 2 * PI * u2;
			const float3 n0 = float3(ng.xy / ng.z, 1);
			float3 n = normalize(n0 + float3(-sl + r * float2(cos(ph), sin(ph)), 0));
			float3 rd = reflect(dir, n);
			// Seen edge-on (a swimmer's view of nearby water), a wave can be steeper than the view ray and
			// send the reflection down into the sea. Halve the tilt until the ray leaves at >= half the
			// mirror angle (the far side of a wave hides those slopes anyway).
			const float zmin = 0.5 * down;
			[unroll] for (int it = 0; it < 4; ++it)
				if (dot(rd, ng) < zmin) { n = normalize(ng + n); rd = reflect(dir, n); }
			if (dot(rd, ng) < zmin) rd = reflect(dir, ng);
			o = water_ray(ps + ng * 0.05, rd);
			if (!all(o.rgb == o.rgb) || any(o.rgb > 65000)) o = float4(0, 0, 0, -1);
		}
		// caustics on the ground below, where the sun gets in
		const float seen = saturate(2 - t / 40);
		if (d > 0 && seen > 0 && g_estat.Load(48) != 0)
		{
			const float3 sun = asfloat(g_estat.Load3(32)), ground = world_pos(float2(px) + 0.5, d);
			const float h = ps.z - ground.z;
			if (h > 0.02 && h < 12 && sun.z > 0.05)
			{
				const float2 in2 = sun.xy * 0.75; const float3 into3 = float3(in2, sqrt(1 - dot(in2, in2)));   // bent by the surface
				const float3 top = ground + into3 * (h / into3.z);
				RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH> q;
				RayDesc ray; ray.Origin = top + float3(0, 0, 0.05); ray.Direction = sun; ray.TMin = 0.02; ray.TMax = 500;
				q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray);
				q.Proceed();
				if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT && !ent_any(ray.Origin, sun, 0.02, 500, 3))
					light = lerp(1, caustic(top.xy, h / into3.z, g_water.x), seen * exp(-0.18 * h));
			}
		}
	}
	g_water_out[px] = o;
	g_opaque[px] = surf;
	g_caus[px] = light;
}

// ---- hybrid reflections -------------------------------------------------------------------------------------
// The sky in direction d, if last frame's image showed sky there
bool sky_prev(float3 d, out float3 L)
{
	L = 0;
	if (!(g_info.z & 2)) return false;
	const float4 pc = mul(g_prev_view_proj, float4(d, 0));
	if (pc.w <= 1e-4) return false;
	const float2 uv = float2(pc.x / pc.w * 0.5 + 0.5, 0.5 - pc.y / pc.w * 0.5);
	if (any(uv < 0) || any(uv >= 1)) return false;
	const int2 q = int2(uv * g_size.xy);
	if (g_prev_depth.Load(int3(q, 0)) > 0) return false;
	L = g_prev_lit.Load(int3(q, 0)).rgb;
	return all(L == L) && all(L < 65000);
}

// GGX normal-distribution sample around n (alpha = roughness^2)
float3 ggx_half(float3 n, float a, float u1, float u2)
{
	const float phi = 2 * PI * u2;
	const float ct = sqrt((1 - u1) / (1 + (a * a - 1) * u1));
	const float st = sqrt(max(0, 1 - ct * ct));
	const float3 t = normalize(abs(n.z) < 0.999 ? cross(n, float3(0, 0, 1)) : cross(n, float3(1, 0, 0)));
	const float3 b = cross(n, t);
	return normalize(t * (st * cos(phi)) + b * (st * sin(phi)) + n * ct);
}

[numthreads(8, 8, 1)]
void refl_trace(uint3 id : SV_DispatchThreadID)
{
	// res 0: FC6's reflection size. 2: every pixel (rr_prep adds what that shows beyond FC6's size). 1: FC6's pixels and a third of
	// the others, in turn. FC6's pixel h always has its ray at h * 2.
	const uint res = (g_info.z >> 2) & 3;
	const uint2 rs = (uint2(g_size.xy) + 1) / 2;
	const int2 p = int2(id.xy), h2 = res ? p / 2 : p;
	if (any(id.xy >= (res ? uint2(g_size.xy) : rs))) return;
	if (res == 1 && any(p & 1))
	{
		const uint f = g_info.x % 3;
		if (any((p & 1) != (f == 0 ? int2(1, 1) : f == 1 ? int2(1, 0) : int2(0, 1)))) { g_rhit[p] = 0; g_rmo[p] = 0; return; }
	}
	if (p.x == 0 && p.y == 0)
	{
		// last frame's measurement of FC6's reflection encoding: k = raw^2 / radiance (its exposure), smoothed
		const uint cnt = g_rcal.Load(4);
		if (cnt >= 256)
		{
			const float m = (float)asint(g_rcal.Load(0)) / (64.0 * cnt);
			const float k = g_rcal.Load(12) ? lerp(asfloat(g_rcal.Load(8)), m, 0.15) : m;
			g_rcal.Store(8, asuint(k)); g_rcal.Store(12, 1);
		}
		g_rcal.Store(0, 0); g_rcal.Store(4, 0);
	}
	const int2 px = res ? p : min(p * 2, int2(g_size.xy) - 1);
	float4 o = 0, moved = 0; bool cached = false;
	const float d = g_depth.Load(int3(px, 0));
	const float rough = g_rt0.Load(int3(px, 0)).a;
	// Only where FC6 traced last frame (or next to it: the camera moves): elsewhere FC6 uses its denoised value
	// and a hybrid ray would be thrown away. FC6 skips most rough and foliage pixels.
	float fc6 = 0;
	[unroll] for (int y = -1; y <= 1; ++y)
		[unroll] for (int x = -1; x <= 1; ++x)
			fc6 = max(fc6, g_rmask[clamp(h2 + int2(x, y), int2(0, 0), int2(rs) - 1)]);
	// Moving objects (cars, characters): not in FC6's TLAS and without motion vectors, so Ray Reconstruction
	// can't build up history on them and a 1-ray reflection stays noisy. Found by reprojecting with the camera
	// alone: last frame's depth there doesn't match. Smooth ones get one deterministic mirror ray (no noise);
	// rough ones are marked (rgb = -1) so refl_clean gives them FC6's denoised reflection.
	bool moving = false;
	float3 pw = 0;
	if (d > 0 && (g_info.z & 2) && fc6 > 0)
	{
		pw = world_pos(float2(px) + 0.5, d);
		const float4 pc = mul(g_prev_view_proj, float4(pw, 1));
		if (pc.w > 1e-4)
		{
			const float3 ndc = pc.xyz / pc.w;
			const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
			if (all(uv >= 0) && all(uv < 1))
			{
				const float d0 = g_prev_depth.Load(int3(int2(uv * g_size.xy), 0));
				moving = d0 > 0 && abs(ndc.z / d0 - 1) > 0.02;
			}
		}
	}
	if (moving && rough > 0.3) o = float4(-1, -1, -1, 0);
	else if (d > 0 && (g_info.z & 2) && rough <= 0.6 && fc6 > 0)
	{
		// one ray of a rough surface's lobe is mostly noise: several there, averaged so that a single bright one doesn't decide
		const uint rays = moving || rough < 0.12 ? 1 : rough < 0.3 ? 2 : 4; float4 sum = 0; float ws = 0; float4 first = 0, m0 = 0; bool any_cached = false;
		for (uint ray_i = 0; ray_i < rays; ++ray_i)
		{
		o = moved = 0; cached = false;
		const float3 n = oct_decode(g_rt1.Load(int3(px, 0)).rg);
		const float3 vin = normalize(true_pos(px, pw) - g_cam_pos.xyz);
		uint seed = hash(p.x + p.y * 65536u) ^ hash(g_info.x * 0x9e3779b9u + 101u + ray_i * 7919u);
		const float a = max(rough * rough, 1e-3);
		float3 rd = reflect(vin, n);
		[unroll] for (int it = 0; it < 4 && !moving; ++it)
		{
			const float u1 = rnd(seed), u2 = rnd(seed);
			const float3 c = reflect(vin, ggx_half(n, a, u1, u2));
			if (dot(c, n) > 0.01) { rd = c; break; }
		}
		if (dot(rd, n) > 0.001)
		{
			const float dist0 = length(pw - g_cam_pos.xyz);
			surface s = surface_at(px, pw, n, dist0);
			if (!s.ent) s.o = seat(px, s.o, s.ng, dist0);
			const float3 org = s.o;
			rd = above(s, rd);
			float3 xs, L;
			ent_hit h;
			if (g_ento.w == 0 && !s.ent && screen_march(org, rd, dist0, seed, xs))
			{
				if (prev_fixed(xs, L) == 1) o = float4(L, max(length(xs - org), 0.01));
				else if (rough > 0.2 && cache_read(cell_key(xs), L)) { o = float4(L, max(length(xs - org), 0.01)); cached = true; }
			}
			else
			{
				float t0 = 0.01;
				bool done = false;
				const bool eh = ent_ray(s, rd, g_params.x, 8, h);
				const bool sharp = ((uint)g_aop.w & 128) && dist0 < 8;
				if ((sharp || leaves_at(dist0, rnd(seed))) && rough < 0.3)   // (a rougher surface shows no detail) high detail: what is near is found as FC6 draws it, not as its stand-in
				{
					const float far = min(eh ? h.t : 2.5, lerp(2.5, 0.6, rough / 0.3)), td = sharp ? detail_ray(org, rd, 0.02 + 0.002 * dist0, far) : detail_leaf(org, rd, 0.02 + 0.002 * dist0, far);
					if (td < far && prev_fixed(org + rd * td, L) == 1) { o = float4(L, max(td, 0.01)); done = true; }
				}   // the nearest character, vehicle or moving thing in the way
				for (uint seg = 0; seg < 3 && !done; ++seg)
				{
					RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
					RayDesc ray; ray.Origin = org; ray.Direction = rd; ray.TMin = t0; ray.TMax = eh ? h.t : g_params.x;
					if (t0 < ray.TMax) { q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray); q.Proceed(); }
					if (t0 >= ray.TMax || q.CommittedStatus() != COMMITTED_TRIANGLE_HIT)
					{
						if (eh) { if (prev_lookup(h.xp, L) == 1) { o = float4(L, max(h.t, 0.01)); moved = float4(h.xp - h.x, 1); } else if (rough > 0.2 && cache_read(cell_key(h.x), L)) { o = float4(L, max(h.t, 0.01)); cached = true; } done = true; break; }
						float th;
						if (far_field(org, rd, max(t0, g_params.x), L, th)) o = float4(L, min(th, 60000.0));
						else if (sky_prev(rd, L))
						{
							// sun or moon through a rough surface's lobe: FC6's own highlight has that light already
							if (rough > 0.12 && ((uint)g_aop.w & 64)) { const float most = 4 * sky_ratio() * max(lum(sky_map(rd)), 0.25 * sky_mean()), l = lum(L); if (most > 0 && l > most) L *= most / l; }
							o = float4(L, 65000);
						}
						done = true;
						break;
					}
					const float th = q.CommittedRayT();
					const int vis = prev_fixed(org + rd * th, L);
					if (vis == 1) o = float4(L, max(th, 0.01));
					// Not in the picture: the light the GI has found there, so both tell the same story off screen. Its cells are
					// too coarse for a clear mirror image, which keeps FC6's own.
					else if (vis == 0 && rough > 0.2 && cache_read(cell_key(org + rd * th), L)) { o = float4(L, max(th, 0.01)); cached = true; }
					if (vis != 2) done = true;
					t0 = th + 0.05;   // a gap in a leaf card: keep going
				}
			}
			if (o.a > 0 && o.a < 65000) o.rgb = through(org, org + rd * min(o.a, 8990), o.rgb)   /* what lies farther off isn't the sky, its fog was taken out: put it back */;
		}
		if (o.a > 0 && all(o == o) && all(o < 65500))
		{
			const float w = 1 / (1 + lum(o.rgb) / max(first.a > 0 ? lum(sum.rgb) / ws : lum(o.rgb), 1e-6));
			sum += float4(o.rgb * w, 0); ws += w; any_cached |= cached; if (first.a <= 0) { first = o; m0 = moved; }
		}
		}
		o = ws > 0 ? float4(sum.rgb / ws, first.a) : 0; moved = m0;
		if (o.a > 0 && (rough > 0.3 || moving || any_cached)) o.a = -o.a;   // rough / mirror ray: don't measure the exposure on it
	}
	if (!(all(o == o) && all(abs(o) < 65500))) o = 0;
	if (moving && o.a == 0) o = float4(-1, -1, -1, 0);
	g_rhit[p] = o; g_rmo[p] = o.a != 0 ? moved : 0;
}

// ---- path-traced ambient occlusion -------------------------------------------------------------------------
// Puts what this frame shows near the camera into the detail map, a quarter of the pixels each frame
[numthreads(8, 8, 1)]
void detail_write(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy) * 2 + int2(g_info.x & 1, g_info.x >> 1 & 1);
	if (px.x >= (int)g_size.x || px.y >= (int)g_size.y) return;
	const float d = g_depth.Load(int3(px, 0));
	// (nor the pixels around what moves: hair, rims, shells of fur that no shape explains)
	[unroll] for (uint k = 0; k < 4; ++k) if (moved(clamp(px + int2(k & 1 ? 3 : -3, k & 2 ? 3 : -3), int2(0, 0), int2(g_size.xy) - 1))) return;
	if (d <= 0 || moved(px) || (g_stencil.Load(int3(px, 0)).g & 0x40)) return;   // not what moves, not the arms and weapon
	const float3 p = world_pos(float2(px) + 0.5, d);
	const float dist = length(p - g_cam_pos.xyz);
	const bool leaf = g_stencil.Load(int3(px, 0)).g & 1;   // FC6's mark of grass and leaves
	if (dist < 0.3 || dist > (leaf ? LEAF_FAR : DETAIL_FAR)) return;
	if ((uint(g_rt1.Load(int3(px, 0)).a * 255.0 + 0.5) >> 6) == 2) return;   // FC6's mark of characters
	detail_put(p, flat_normal(px, p, oct_decode(g_rt1.Load(int3(px, 0)).rg)), leaf);
	const uint c = WaveActiveCountBits(leaf); if (WaveIsFirstLane() && c) g_estat.InterlockedAdd(60, c);
}

// World space: cosine-weighted rays through FC6's ray tracing scene and the entities', of the same length everywhere. Nothing
// of it comes from the screen, so it doesn't change with where the camera looks (but for holes in leaf cards). Stores the mean hit distance as a fraction of the radius, which is what
// REBLUR's occlusion denoiser takes; light_apply (p1_nrd.hlsl) darkens FC6's indirect light with the result.
[numthreads(8, 8, 1)]
void ao_trace(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (px.x >= (int)g_size.x || px.y >= (int)g_size.y) return;
	const float d = g_depth.Load(int3(px, 0));
	if (d <= 0) { g_ao[px] = 1; return; }
	const float3 pw = world_pos(float2(px) + 0.5, d);
	const float3 n = oct_decode(g_rt1.Load(int3(px, 0)).rg);
	const float dist0 = length(pw - g_cam_pos.xyz);
	surface s = surface_at(px, pw, n, dist0);
	const float3 o0 = s.o; if (!s.ent) s.o = seat(px, s.o, s.ng, dist0);
	const float3 o = s.o;
	const float4 v = mul(g_inv_proj, float4(float2(px.x + 0.5, px.y + 0.5) * g_size.zw * float2(2, -2) + float2(-1, 1), d, 1));
	const float radius = g_aop.x + abs(v.z / v.w) * g_aop.y;   // REBLUR's hit distance scale (A + |z| B)
	const float3 t = normalize(abs(n.z) < 0.999 ? cross(n, float3(0, 0, 1)) : cross(n, float3(1, 0, 0)));
	const float3 b = cross(n, t);
	uint seed = hash(px.x + px.y * 65536u) ^ hash(g_info.x * 0x9e3779b9u + 211u);
	const uint rays = clamp((uint)g_aop.z, 1u, 8u);
	float sum = 0;
	for (uint i = 0; i < rays; ++i)
	{
		const float u1 = rnd(seed), u2 = rnd(seed), r = sqrt(u1), phi = 2 * PI * u2;
		const float3 dir = above(s, normalize(t * (r * cos(phi)) + b * (r * sin(phi)) + n * sqrt(max(0, 1 - u1))));
		float hit = radius; const bool through_it = rnd(seed) < leaf_lets(s.leaf);   // this ray goes through blades
		float3 xs, L;
		if (dist0 < DETAIL_FAR * (0.75 + 0.25 * rnd(seed))) { const float reach = min(radius, 0.6), td = detail_ray(o0, dir, 0.004, reach); if (td < reach && !(d_leaf_hit && through_it)) hit = td; }
		if (hit >= radius && radius > 0.6 && !through_it && leaves_at(dist0, rnd(seed))) { const float far = min(radius, 1.5), td = detail_leaf(o0, dir, 0.6, far); if (td < far) hit = td; }
		{
			float t0 = 0.01;
			for (uint seg = 0; seg < 2; ++seg)
			{
				RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q;
				RayDesc ray; ray.Origin = o; ray.Direction = dir; ray.TMin = t0; ray.TMax = hit;
				if (t0 >= hit) break;
				q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, ray);
				q.Proceed();
				if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) break;
				const float th = q.CommittedRayT();
				if (!stand_in(o + dir * th, q.CommittedInstanceID())) { hit = th; break; }   // a gap in a leaf card: keep going
				t0 = th + 0.05;
				if (t0 >= radius) break;
			}
			float tp;
			if (hit_player(o, dir, hit, tp)) hit = tp;
			ent_hit h;
			if (ent_ray(s, dir, hit, body_mask(s), h)) hit = h.t;
		}
		sum += saturate(hit / radius);
	}
	g_ao[px] = sum / rays;
}
