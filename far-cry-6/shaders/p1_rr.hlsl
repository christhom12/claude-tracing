// FC6 RTGI: the guide buffers for DLSS Ray Reconstruction, written inside FC6's own command list right before
// the TAA resolve that RR replaces. One pass, one pixel per thread:
//   depth   FC6's D32 plane copied to R32F (reversed Z, as FC6 has it)
//   motion  previous - current position in pixels, jitter removed (camera motion: no TLAS on this queue)
//   albedo  diffuse albedo from FC6's G-buffer RT0 (checkerboarded YCoCg, gamma), linear
//   normal  world-space normal from RT1.rg (octahedral), roughness from RT0.a in .w (Roughness_Mode_Packed)
//   spec    specular albedo: split-sum environment BRDF approximation, F0 = 0.04 (no metalness known yet)
//   colour  RR's input: FC6's composite + albedo x ReSTIR GI (p1_gi.hlsl), when GI is on
//   ocean   where FC6 drew water (stencil bit 5: FC6's water writes no depth), its reflection is blended
//           toward the ray-traced one (water_trace in p1_gi.hlsl) by Fresnel; the guides describe the water
//           surface (its depth, roughness, and the reflection's mirror-image motion). GI under water is faded
//           by the water the light crosses. Also builds next frame's sea-level histogram from the shoreline
//           (dry pixels next to stencil water, within 3 m of it).
//   GI weight  when the GI is denoised first (RELAX / REBLUR, p1_nrd.hlsl), the colour is written without it and
//           what it has to be multiplied by goes here (.a = how much ambient occlusion may act: fades out far
//           away, 0 on sky and water); light_apply adds it
//   reflection motion  where the picture in a reflection was last frame (it doesn't move with the surface it is on)
//   uncovered  1 where something stood in front last frame: RR drops its history there (no trail)
// PLAIN: for DLSS and FSR, which don't take the last two nor the specular albedo: none of that is computed.
// Root signature: b0 (root CBV), table t0..t4 + u0..u15.

#define GI_ENTO 24   // row of ento in gi_constants (src/rr.hpp checks it)
cbuffer RRConstants : register(b0)
{
	row_major float4x4 g_inv_view;
	row_major float4x4 g_inv_proj;        // jittered, as FC6 rendered this frame
	row_major float4x4 g_prev_view_proj;  // last frame's jittered view-projection
	float4 g_cam_pos;
	float4 g_size;                        // w, h, 1/w, 1/h
	float4 g_jit;                         // NDC jitter: xy this frame, zw last frame
	uint4  g_flags;                       // x bit 0 = last frame valid, bit 1 = g_entmv valid, bit 2 = g_rhit valid, y = GI mode (0 off, 1 add, 2 GI only; +4: the GI is added later, by light_apply),
	                                      // z = ocean mode (0 off, 1 on, 2 reflection only), w = ocean traced this frame
	float4 g_gi_params;                   // x = GI strength, y = ocean strength, z = water murkiness (GI fade under water), w = 1 if level set by hand
	float4 g_crack;                       // x = how dark small cracks get (0 = off), y = their reach in metres; water: z = distance (m) over which haze takes the reflection, w = caustics
	float4 g_ento_old;
	float4 g_time;                        // x = seconds since the last frame, y = frame (uint), z, w = how much of sunrise's and sunset's orange, of the night's blue to take out
	float4 g_eye;                         // the water's surface: x last frame's eye height, y sea level, z 1 = both known
};
// p1_gi.hlsl's constants of this frame. The entity scene: its origin, w = 1 if it was built (known only when FC6 submits its list).
cbuffer GIConstants : register(b1) { float4 g_gic[GI_ENTO + 1]; };
#define g_ento (float4(g_gic[GI_ENTO].xyz, (g_flags.x & 64) ? g_gic[GI_ENTO].w : 0))
RaytracingAccelerationStructure g_tlas : register(t6);   // FC6's ray tracing scene and the entities' (p1_gi.hlsl). Valid: g_flags.x bit 6
RaytracingAccelerationStructure g_ent : register(t7);

Texture2D<float> g_depth_in : register(t0);
Texture2D<float4> g_rt0 : register(t1);
Texture2D<float4> g_rt1 : register(t2);
Texture2D<float4> g_color : register(t3);     // FC6's composite (temporal pass #1's input)
RWTexture2D<float4> g_entmv : register(u11);  // characters and moving things (ent_motion): last frame's world position minus this one's, a = 1
// FC6 draws smoke, dust and fire as sprites over the lit picture: before them, after them, and the nearest one's depth (1/8 size). Valid: g_flags.x bit 10
Texture2D<float4> g_fx_before : register(t8);
Texture2D<float4> g_fx_after : register(t9);
Texture2D<float> g_fx_near : register(t10);
Texture2D<uint2> g_stencil : register(t4);    // FC6's stencil (plane 1 of its depth buffer), in .g
#define FOG_REG t5
#include "p1_fogview.hlsli"                    // FC6's fog of this frame: it lies over g_color, so what we add has to go through it too. Valid: g_flags.x bit 5
RWTexture2D<float> g_depth : register(u0);
RWTexture2D<float2> g_mv : register(u1);
RWTexture2D<float4> g_albedo : register(u2);
RWTexture2D<float4> g_normal : register(u3);
RWTexture2D<float4> g_spec : register(u4);
RWTexture2D<float4> g_gi : register(u5);      // ReSTIR GI: outgoing diffuse = albedo * gi
RWTexture2D<float4> g_color_out : register(u6);
RWTexture2D<float4> g_water : register(u7);   // water_trace: rgb reflection, a = 0 not sea, < 0 no radiance, else hit distance
RWTexture2D<float4> g_opaque : register(u8);  // water_trace: x the water's roughness, yz its normal's xy, w how far from the eye
RWTexture2D<float4> g_giw : register(u10);    // GI weight, see above
RWTexture2D<float2> g_specmv : register(u12);
RWTexture2D<float> g_prev_depth : register(u13); // g_depth of the last frame
RWTexture2D<float> g_uncovered : register(u14);
RWTexture2D<float4> g_rhit : register(u15);   // hybrid reflections (p1_gi.hlsl), half size, or full size if g_flags.x bit 4: |a| = distance to what the reflection shows, 0 = unknown
RWTexture2D<float3> g_lampd : register(u16);  // light of FC6's lamps that the player and entities block (p1_gi.hlsl, sun_trace); valid: g_flags.x bit 3
RWTexture2D<float> g_caus : register(u17);    // water_trace: sunlight on the ground under water, focused by waves (1 = even)
RWTexture2D<float4> g_rmo : register(u18);    // refl_trace: how what is reflected moved (last frame minus now), a = 1 where it did; same size as g_rhit
RWByteAddressBuffer g_wstats : register(u9);  // histogram + sea level (layout in p1_gi.hlsl); rr_meter's numbers from METER on

RWByteAddressBuffer g_cells : register(u19);  // the radiance cache, with the detail map behind it
#define DETAIL_BUF g_cells
#define DETAIL_FRAME asuint(g_time.y)
#include "p1_detail.hlsli"
float detail_dist(float3 p) { return length(p - g_cam_pos.xyz); }
float detail_air(float3 p)
{
	if (!(g_flags.x & 1)) return -1e9;
	const float4 c = mul(g_prev_view_proj, float4(p, 1)); if (c.w <= 1e-4) return -1e9;
	const float2 uv = float2(c.x / c.w * 0.5 + 0.5, 0.5 - c.y / c.w * 0.5); if (any(uv < 0) || any(uv >= 1)) return -1e9;
	const float d = g_prev_depth[int2(uv * g_size.xy)];
	return d <= 0 ? 1e9 : c.w * (c.z / c.w / d - 1);
}

// How much of the surface still shows through the smoke in front of it, 0..1
float seen_behind(int2 px, float d, float4 fog)
{
	if (!(g_flags.x & 1024)) return 1;
	uint2 wh; g_fx_near.GetDimensions(wh.x, wh.y);
	if (g_fx_near.Load(int3(min((uint2)px / 8, wh - 1), 0)) <= d) return 1;   // none here, or all behind it
	const float3 a = max(g_fx_after.Load(int3(px, 0)).rgb, 0) + 1e-9, b = max(g_fx_before.Load(int3(px, 0)).rgb, 0) + 1e-9, bf = b * exp(-fog.a) + fog.rgb;   // (FC6's fog may have come in between)
	const float3 r0 = min(a, b) / max(a, b), r1 = min(a, bf) / max(a, bf);
	const float k = max(min(r0.r, min(r0.g, r0.b)), min(r1.r, min(r1.g, r1.b)));
	return k == k ? saturate(k * 1.02) : 1;
}
float3 world_at(int2 q, float d)
{
	const float2 ndc = float2((q.x + 0.5) * g_size.z * 2 - 1, 1 - (q.y + 0.5) * g_size.w * 2);
	const float4 v = mul(g_inv_proj, float4(ndc, d, 1));
	return mul(g_inv_view, float4(v.xyz / v.w, 1)).xyz;
}

// last frame's position minus this frame's, in pixels, jitter removed; h = world point (w 1) or direction (w 0)
float2 motion(float4 h, float2 cur_ndc)
{
	if (!(g_flags.x & 1)) return 0;
	const float4 pc = mul(g_prev_view_proj, h);
	const float2 prev_ndc = pc.w > 1e-6 ? pc.xy / pc.w : cur_ndc + g_jit.zw - g_jit.xy;
	const float2 mv_ndc = (prev_ndc - g_jit.zw) - (cur_ndc - g_jit.xy);
	return float2(mv_ndc.x * 0.5 * g_size.x, -mv_ndc.y * 0.5 * g_size.y);
}

// Was something nearer in front of this point last frame? prev = pixel position then, want = its depth then.
float uncovered(float2 prev, float want)
{
	if (any(prev < 0) || any(prev >= g_size.xy)) return 1;
	const int2 o[5] = { int2(0, 0), int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };
	float far = 1e30;   // reversed depth: the smallest is the farthest
	[unroll] for (int i = 0; i < 5; ++i) far = min(far, g_prev_depth[clamp(int2(prev) + o[i], int2(0, 0), int2(g_size.xy) - 1)]);
	return far > max(want * 1.1, 1e-6) ? 1 : 0;
}

float3 oct_decode(float2 e)
{
	e = e * 2 - 1;
	float3 n = float3(e, 1 - abs(e.x) - abs(e.y));
	const float t = saturate(-n.z);
	n.xy += float2(n.x >= 0 ? -t : t, n.y >= 0 ? -t : t);
	return normalize(n);
}

// Motion of what is seen in the reflection: its mirror image lies behind the surface, nearer on a curved one.
float2 reflection_motion(int2 px, float2 cur_ndc, float3 pw, float3 off, float3 n, float rough, float2 surface)
{
	if (!(g_flags.x & 4) || rough > 0.5) return surface;
	const float dist = length(pw - g_cam_pos.xyz);
	const int2 hs = (int2(g_size.xy) + 1) / 2, p = px / 2;
	float sum = 0, cnt = 0, mn = 0; float3 mo = 0;   // mean of 1 / distance: far and near hits of a rough surface don't jump about
	[unroll] for (int y = -1; y <= 1; ++y)
		[unroll] for (int x = -1; x <= 1; ++x)
		{
			const int2 q = clamp(p + int2(x, y), int2(0, 0), hs - 1);
			const float a = abs(g_rhit[(g_flags.x & 16) ? q * 2 : q].a);
			const float dq = g_depth_in.Load(int3(min(q * 2, int2(g_size.xy) - 1), 0)), d = g_depth_in.Load(int3(px, 0));
			if (a > 0 && abs(dq - d) < 0.05 * d) {
				sum += 1 / a; cnt += 1;
				const float4 mv = g_rmo[(g_flags.x & 16) ? q * 2 : q]; if (mv.a > 0.5) { mo += mv.xyz; mn += 1; }
			}
		}
	if (cnt == 0) return surface;
	float hit = cnt / sum;
	// someone or something moving is reflected: its mirror image moves too, mirrored
	if (mn * 2 > cnt) off += reflect(mo / mn, n);
	const int2 r = int2(px.x + 2 < (int)g_size.x ? 2 : -2, 0), u = int2(0, px.y + 2 < (int)g_size.y ? 2 : -2);
	const float dr = g_depth_in.Load(int3(px + r, 0)), du = g_depth_in.Load(int3(px + u, 0)), d0 = g_depth_in.Load(int3(px, 0));
	float k = 0;
	if (abs(dr - d0) < 0.05 * d0) k = max(k, length(oct_decode(g_rt1.Load(int3(px + r, 0)).rg) - n) / max(length(world_at(px + r, dr) - pw), 1e-4));
	if (abs(du - d0) < 0.05 * d0) k = max(k, length(oct_decode(g_rt1.Load(int3(px + u, 0)).rg) - n) / max(length(world_at(px + u, du) - pw), 1e-4));
	if (k < 0.02) k = 0;   // the G-buffer's rounding
	hit /= 1 + 2 * k * hit;
	const float2 m = motion(float4(pw + off + (pw - g_cam_pos.xyz) / max(dist, 1e-4) * hit, 1), cur_ndc);
	return lerp(m, surface, smoothstep(0.25, 0.5, rough));
}

float2 env_brdf(float rough, float nov)
{
	const float4 c0 = float4(-1, -0.0275, -0.572, 0.022), c1 = float4(1, 0.0425, 1.04, -0.04);
	const float4 r = rough * c0 + c1;
	const float a004 = min(r.x * r.x, exp2(-9.28 * nov)) * r.x + r.y;
	return float2(-1.04, 1.04) * a004 + r.zw;
}

// How bright FC6's picture is, over time. Lightning and other flashes: the GI is made of last frame's picture, so it
//   * is one frame late: when the picture goes dark again, the light of the flash goes with it (and not a frame later)
//   * comes on top of what the flash lights directly: far above the usual brightness it grows slower than the flash
//   [METER] this frame, [+4] the usual brightness (both log2), [+8] what the GI is multiplied with, [+12] 1 = valid,
//   [+16] how much the picture's light just changed, 0..1, [+20] how many times the usual brightness it has: p1_gi.hlsl, next frame
static const uint METER = 16448;
groupshared float gs_m[64];
[numthreads(64, 1, 1)]
void rr_meter(uint i : SV_GroupIndex)
{
	float s = 0;
	[loop] for (uint j = 0; j < 36; ++j)
	{
		const int3 q = int3((float2(i, j) + 0.5) / float2(64, 36) * g_size.xy, 0); const float3 c = g_color.Load(q).rgb;
		const float l = dot(c, float3(0.2126, 0.7152, 0.0722));
		s += log2(l >= 1e-6 && l < 65000 ? l : 1e-6);
	}
	gs_m[i] = s / 36;
	GroupMemoryBarrierWithGroupSync();
	if (i) return;
	float now = 0;
	[loop] for (uint g = 0; g < 64; ++g) now += gs_m[g] / 64;
	const bool was = g_wstats.Load(METER + 12) != 0 && (g_flags.x & 1);   // not across a cut
	const float before = was ? asfloat(g_wstats.Load(METER)) : now;
	float usual = was ? asfloat(g_wstats.Load(METER + 4)) : now;
	usual = lerp(usual, now, 1 - exp(-clamp(g_time.x, 0.001, 0.1) / (now < usual ? 0.25 : 0.7)));
	const float drop = exp2(min(now - before, 0)), over = exp2(now - usual);
	g_wstats.Store4(METER, uint4(asuint(now), asuint(usual), asuint(lerp(drop, 1, smoothstep(0.6, 0.85, drop)) * (over > 3 ? sqrt(3 / over) : 1)), 1));
	g_wstats.Store2(METER + 16, asuint(float2(smoothstep(0.7, 1.5, abs(now - before)), over)));
}

// Sunrise and sunset: less of the orange; night: less of the blue that FC6's ambient light lays over everything. Colour by colour, so
// what has another colour keeps it, as bright as before. g_time.z, w: how much (0 by day), from the sun's height and FC6's exposure.
// The picture is graded before next frame's rays take their light from it, so their light has it too.
float3 grade(float3 c)
{
	if (g_time.z + g_time.w <= 0) return c;
	const float y = dot(c, float3(0.2126, 0.7152, 0.0722));
	if (y <= 1e-7) return c;
	const float warm = smoothstep(0.04, 0.45, (c.r - c.b) / (c.r + c.b)) * smoothstep(-0.06, 0.08, (c.r - c.g) / (c.r + c.g));   // not green
	const float cool = smoothstep(0.02, 0.3, (c.b - c.r) / (c.b + c.r)) * smoothstep(-0.4, -0.15, (c.b - c.g) / (c.b + c.g));   // blue and teal, not the green of grass
	const float usual = g_wstats.Load(METER + 12) ? exp2(asfloat(g_wstats.Load(METER + 4))) : y;
	const float lamp = max(smoothstep(4, 12, y / max(usual, 1e-6)) * smoothstep(0.15, 0.4, (c.b - c.g) / (c.b + c.g)), smoothstep(30, 90, y / max(usual, 1e-6)));   // blue lamps and screens at night stay blue
	return lerp(c, y, saturate(g_time.z * warm * 0.8 + g_time.w * cool * 0.8 * (1 - lamp)));
}

// What stands within a few cm of a point, in the world: six short rays in directions fixed to the surface, so there is no noise
// and nothing depends on where the camera looks. Through the detail map (everything as FC6 draws it) and the moving things' real
// meshes; not through FC6's ray tracing scene, whose stand-ins are off by more than a crack is wide.
// ents: something that moves may be that near
float nearby(float3 pw, float3 ng, float3 w0, float3 w1, float dist, bool ent, bool ents)
{
	const float reach = 3 * g_crack.y; float3 o = pw + ng * (0.003 + 0.0007 * dist);
	if (ent && g_ento.w != 0)   // start on the mesh itself: the picture's depth is a little off it
	{
		RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> q; RayDesc r; const float k = 0.01 + 0.002 * dist;
		r.Origin = pw + ng * k - g_ento.xyz; r.Direction = -ng; r.TMin = 0; r.TMax = 2 * k;
		q.TraceRayInline(g_ent, RAY_FLAG_NONE, 1, r); q.Proceed();
		if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return 0;   // not the mesh we have: rays would start inside it
		o = pw + ng * (k - q.CommittedRayT() + 0.003 + 0.0005 * dist);
	}
	int3 a0; uint bits[8]; bool still = detail_near(pw, ng, reach + 0.02, a0, bits); still = still && dist < DETAIL_FAR + 1;
	if (!still && !ents) return 0;
	float sum = 0; const float more = 1 - smoothstep(3, 5, dist);   // every second ray fades out with distance: three are enough where a crack is a few pixels wide
	[loop] for (uint i = 0; i < 6; i += more > 0 ? 1 : 2)
	{
		const float a = (i + 0.25) * 1.0471976, up = (i & 1) ? 0.5 : 0.25;
		const float3 d = (w0 * cos(a) + w1 * sin(a)) * sqrt(1 - up * up) + ng * up;
		float t = still ? detail_short(o, d, 0.003, reach, a0, bits) : reach;
		if (ents)
		{
			RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_SKIP_PROCEDURAL_PRIMITIVES> e;
			RayDesc ray; ray.Origin = o - g_ento.xyz; ray.Direction = d; ray.TMin = 0.002; ray.TMax = t;
			e.TraceRayInline(g_ent, RAY_FLAG_NONE, 1, ray); e.Proceed();
			if (e.CommittedStatus() == COMMITTED_TRIANGLE_HIT) t = e.CommittedRayT();
		}
		const float f = 1 - t / reach; sum += f * f * (3 - 2 * f) * (i & 1 ? more : 1);
	}
	return sum / (3 + 3 * more) * 2.2 * (ent ? 1 : 1 - smoothstep(DETAIL_FAR - 3, DETAIL_FAR, dist));   // no edge where the map ends
}

// Small cracks: occlusion by what is a few cm away, 0 (open) .. 1. Long rays and their denoiser blur that away, and the cracks of a
// bump texture aren't in any geometry. From two things that have no noise:
//   * the world around the point (nearby); only without ray tracing this frame, the depth: how far the surroundings rise
//   * the normals (the bumps): where those on both sides lean toward each other, there is a groove in between
float cracks(int2 px, float d, float3 pw)
{
	const int2 last = int2(g_size.xy) - 1;
	const float dist = length(pw - g_cam_pos.xyz);
	const float3 ex = world_at(px + int2(1, 0), d) - pw;
	const float pixel = length(ex), reach = g_crack.y / max(pixel, 1e-6);   // a pixel's size here (m); the reach in pixels
	const float seen = saturate(reach * 0.5 - 0.5);                         // too far away to see cracks
	if (seen <= 0) return 0;
	// the flat surface: along each axis the neighbour that goes on straighter
	const float l = g_depth_in.Load(int3(max(px - int2(1, 0), 0), 0)), r = g_depth_in.Load(int3(min(px + int2(1, 0), last), 0)),
		u = g_depth_in.Load(int3(max(px - int2(0, 1), 0), 0)), b = g_depth_in.Load(int3(min(px + int2(0, 1), last), 0));
	if (min(min(l, r), min(u, b)) <= 0) return 0;
	const float3 tx = abs(l - d) < abs(r - d) ? pw - world_at(px - int2(1, 0), l) : world_at(px + int2(1, 0), r) - pw;
	const float3 ty = abs(u - d) < abs(b - d) ? pw - world_at(px - int2(0, 1), u) : world_at(px + int2(0, 1), b) - pw;
	float3 ng = cross(tx, ty);
	ng /= max(length(ng), 1e-12);
	if (dot(ng, g_cam_pos.xyz - pw) < 0) ng = -ng;
	// Four directions fixed to the world (not to the screen) in the surface, and where a step along them leads in the picture
	const float3 w0 = normalize(abs(ng.z) < 0.7 ? cross(ng, float3(0, 0, 1)) : cross(ng, float3(1, 0, 0))), w1 = cross(ng, w0);
	const float xx = dot(tx, tx), yy = dot(ty, ty), xy = dot(tx, ty), dt = max(xx * yy - xy * xy, 1e-20);
	float2 way[4];
	[unroll] for (int j = 0; j < 4; ++j)
	{
		const float3 w = j == 0 ? w0 : j == 1 ? w1 : j == 2 ? (w0 + w1) * 0.7071 : (w0 - w1) * 0.7071;
		const float a = dot(w, tx), b2 = dot(w, ty);
		way[j] = float2(a * yy - b2 * xy, b2 * xx - a * xy) / dt * g_crack.y;   // pixels for the whole reach
	}
	const float4 em = (g_flags.x & 2) ? g_entmv[px] : 0;
	const bool rays = (g_flags.x & 64) != 0, held = em.a > 1.5 || (em.a > 0.1 && em.a < 0.4);   // arms and weapon aren't where the picture shows them
	bool ents = em.a > 0.5 || !(g_flags.x & 2);   // or one of the pixels around, as far as the rays go
	if (rays)
	{
		[unroll] for (int e = 0; e < 4; ++e)
		{
			const float2 st = way[e & 1] * (e & 2 ? -3 : 3); const float sl = max(max(abs(st.x), abs(st.y)), 1e-3);
			ents = ents || g_entmv[clamp(px + int2(round(st * (min(sl, 250) / sl))), int2(0, 0), last)].a > 0.1;
		}
		ents = WaveActiveAnyTrue(ents);   // the pixels beside this one have looked at other places
	}
	float sum = rays && !held ? nearby(pw, ng, w0, w1, dist, em.a > 0.5, ents && g_ento.w != 0) * 2 : 0;
	[unroll] for (int i = 0; i < 4; ++i)
	{
		float rise[2] = { 0, 0 }, groove = 0;
		[unroll] for (int s = 0; s < 2; ++s)
		{
			const float2 st = way[i] * (s ? 1 : 0.35); const float sl = max(max(abs(st.x), abs(st.y)), 1e-3);
			const int2 o = int2(round(st * (clamp(sl, 1, 64) / sl)));
			const int2 qa = clamp(px + o, int2(0, 0), last), qb = clamp(px - o, int2(0, 0), last);
			const float3 nd = oct_decode(g_rt1.Load(int3(qb, 0)).rg) - oct_decode(g_rt1.Load(int3(qa, 0)).rg);
			if (rays && dot(nd, nd) < 0.0144) continue;   // too flat for a groove, whatever the depth says
			const float da = g_depth_in.Load(int3(qa, 0)), db = g_depth_in.Load(int3(qb, 0));
			const float3 va = world_at(qa, max(da, 1e-7)) - pw, vb = world_at(qb, max(db, 1e-7)) - pw;
			const float la = max(length(va), 1e-5), lb = max(length(vb), 1e-5), far = 3 * g_crack.y;
			// (the first 0.08: the depth's rounding)
			if (!rays) rise[0] = max(rise[0], saturate(dot(va, ng) / la - 0.08) * saturate(2 - 2 * la / far));
			if (!rays) rise[1] = max(rise[1], saturate(dot(vb, ng) / lb - 0.08) * saturate(2 - 2 * lb / far));
			if (la < far && lb < far && (!rays || (abs(dot(va, ng)) < 0.15 * la && abs(dot(vb, ng)) < 0.15 * lb)))   // (a bump texture's: on one flat surface)
			{
				const float3 t = normalize(va - vb);
				const float lean = dot(nd, t) * 0.5;
				groove = max(groove, saturate(lean - 0.06));
			}
		}
		sum += max((rise[0] + rise[1]) * 0.75, groove);
	}
	return saturate(sum * 0.5) * seen;
}

// Reflections traced at more than FC6's size: FC6's light has them at half size; this is what the pixel's own ray adds to that.
// Zero on average over a pixel of FC6's, so it can't brighten or darken the picture, only sharpen it.
float3 reflection_detail(int2 px)
{
	if ((g_flags.x & 20) != 20) return 0;
	const float4 h = g_rhit[px];
	if (h.a == 0 || any(h.rgb < 0)) return 0;
	const float d = g_depth_in.Load(int3(px, 0));
	const float2 u = (px + 0.5) * 0.5 - 0.5, f = frac(u);
	const int2 i = int2(floor(u)), last = (int2(g_size.xy) + 1) / 2 - 1;
	float3 sum = 0; float n = 0;
	[unroll] for (int k = 0; k < 4; ++k)
	{
		const int2 o = int2(k & 1, k >> 1), q = clamp(i + o, int2(0, 0), last) * 2;
		const float4 b = g_rhit[q];
		const float dq = g_depth_in.Load(int3(q, 0));
		const float w = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) * (abs(dq - d) < 0.05 * d ? 1 : 1e-3);
		if (b.a == 0 || any(b.rgb < 0)) { if (w > 0.02) return 0; continue; }   // FC6's own ray is in there: nothing to compare with
		sum += b.rgb * w; n += w;
	}
	return n > 0 ? h.rgb - sum / n : 0;
}

// Swimming: FC6's eye sits right at the surface (within a few cm of the detected level, either side) and it
// still draws the view from above the water. The reflecting plane then stays just under the eye. Only an eye
// more than SUBMERGED below the level is under water.
static const float SUBMERGED = 0.35;
float sea_plane(float level, float camz) { return min(level, camz - 0.02); }

[numthreads(8, 8, 1)]
void rr_prep(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	const int W = (int)g_size.x, H = (int)g_size.y;
	if (px.x >= W || px.y >= H) return;

	const float d = g_depth_in.Load(int3(px, 0));
	g_depth[px] = d;
	const bool sky = d <= 0.0;

	// world position (jittered matrices, pixel centre), then where last frame's camera saw it
	const float2 cur_ndc = float2((px.x + 0.5) * g_size.z * 2 - 1, 1 - (px.y + 0.5) * g_size.w * 2);
	float4 v = mul(g_inv_proj, float4(cur_ndc, sky ? 1e-6 : d, 1));
	const float3 pv = v.xyz / v.w;
	const float3 pw = mul(g_inv_view, float4(pv, 1)).xyz;
	float4 em = (g_flags.x & 2) ? g_entmv[px] : 0;
	// Arms and weapon (FC6's stencil, bit 6) that no traced shape explains (its rim, a part FC6 draws in another way): they
	// move like the nearest part that is known, else with the view. Never like the world behind them.
	bool stuck = false;
	if (em.a <= 0.5 && !sky && (g_flags.x & 2) && (g_stencil.Load(int3(px, 0)).g & 0x40))
	{
		stuck = true;
		const int2 around[8] = { int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1), int2(1, 1), int2(-1, -1), int2(1, -1), int2(-1, 1) };
		[loop] for (int i = 0; i < 24 && stuck; ++i)
		{
			const int2 q = px + around[i & 7] * (1 << (i >> 3));
			if (any(q < 0) || q.x >= W || q.y >= H || g_entmv[q].a < 1.5) continue;
			em = g_entmv[q]; stuck = false;
		}
	}
	const float4 before = float4(em.a > 0.5 ? pw + em.xyz : pw, 1);
	const float2 smv = stuck ? 0 : motion(before, cur_ndc);
	g_mv[px] = smv;
#ifndef PLAIN
	g_specmv[px] = smv;
	g_uncovered[px] = 0;
	if ((g_flags.x & 1) && em.a <= 0.5 && !stuck)
	{
		const float4 pc = mul(g_prev_view_proj, before);
		if (pc.w > 1e-6) g_uncovered[px] = uncovered(px + 0.5 + smv + float2(g_jit.z - g_jit.x, g_jit.y - g_jit.w) * 0.5 * g_size.xy, sky ? 0 : pc.z / pc.w);
	}
	// The eye going through the water's surface: where it was seen through the surface last frame and isn't now (or the other way), the
	// picture changed completely (FC6's underwater fog, the surface from below). History would smear it, so there is none there.
	if (g_eye.z > 0.5 && min(abs(g_cam_pos.z - g_eye.y), abs(g_eye.x - g_eye.y)) < 3)
	{
		const float lv = g_eye.y, pz = sky ? g_cam_pos.z + (pw.z - g_cam_pos.z) * 1e4 : pw.z;
		if (((g_cam_pos.z < lv) != (pz < lv)) != ((g_eye.x < lv) != (pz < lv))) g_uncovered[px] = 1;
	}
#endif

	float4 col = g_color.Load(int3(px, 0));
	const uint gm = g_flags.y & 3;
	const bool later = (g_flags.y & 4) != 0;
	if (later) g_giw[px] = 0;
	// Far out FC6 has no seabed: there is no depth behind the water, and it isn't sky
	const bool deep = sky && g_flags.z != 0 && g_flags.w != 0 && (g_stencil.Load(int3(px, 0)).g & 0x20) && g_water[px].a != 0;
	if (sky && !deep)
	{
		g_color_out[px] = float4(grade(col.rgb), col.a);
		g_albedo[px] = float4(1, 1, 1, 1);
		g_normal[px] = float4(-normalize(pw - g_cam_pos.xyz), 1);
#ifndef PLAIN
		g_spec[px] = float4(0, 0, 0, 1);
#endif
		return;
	}
	// RT0: r = Y, g = Co on even pixels ((x+y)&1 == 0) and Cg on odd ones; the other comes from the neighbour
	const float4 a = g_rt0.Load(int3(px, 0));
	const int nx = px.x + 1 < W ? px.x + 1 : px.x - 1;
	const float b = g_rt0.Load(int3(nx, px.y, 0)).g;
	const bool even = ((px.x + px.y) & 1) == 0;
	const float co = (even ? a.g : b) - 0.5, cg = (even ? b : a.g) - 0.5;
	const float3 srgb = saturate(float3(a.r + co - cg, a.r + cg, a.r - co - cg));
	const float3 albedo = pow(srgb, 2.2);
	const float rough = a.a;
	// the fog between the camera and this: what it adds, and what it lets through
	float4 fog = 0;
	const float2 fuv = (px + 0.5) * g_size.zw;
	const float4 vz = mul(g_inv_proj, float4(fuv * float2(2, -2) + float2(-1, 1), d, 1));
	if ((g_flags.x & 32) && !sky) fog = fog_look(fuv, abs(vz.z / vz.w));
	const float clear = exp(-fog.a);
	const float seen = sky ? 1 : seen_behind(px, d, fog);
	fog.rgb = min(fog.rgb, col.rgb);
	if (g_flags.x & 8)   // FC6 lit this through someone. It squares its albedo; highlights and metal aren't known here, so some light always stays
	{
		const float3 off = srgb * srgb * g_lampd[px] * clear * seen;
		col.rgb = max(col.rgb - off, col.rgb * 0.1);
	}
	const float4 n1 = g_rt1.Load(int3(px, 0));
	const float3 n = oct_decode(n1.rg);
	const float3 vdir = normalize(g_cam_pos.xyz - pw);

	// ocean
	const uint wm = g_flags.z;
	const float3 cam = g_cam_pos.xyz;
	const uint st = g_stencil.Load(int3(px, 0)).g;   // FC6 sets bit 5 (0x20) where it drew water (it writes no depth), bit 6 = weapon
	const bool sea_known = wm != 0 && g_wstats.Load(16388) != 0;
	const float level = asfloat(g_wstats.Load(16384));
	bool water = false, cand = false;
	float4 wv = 0;
	if (wm != 0 && g_flags.w != 0)
	{
		wv = g_water[px];
		if ((st & 0x20) && wv.a != 0) water = true;
		// sea level from the shoreline: a dry pixel with water 2 px away whose (seabed) point is within 3 m of it
		// is where the water surface meets land; its height goes into next frame's histogram
		if (!sky && !(st & 0x60) && length(pw - cam) > 2)
		{
			const int2 dirs[4] = { int2(2, 0), int2(-2, 0), int2(0, 2), int2(0, -2) };
			[unroll] for (int k = 0; k < 4; ++k)
			{
				const int2 q = px + dirs[k];
				if (cand || q.x < 0 || q.y < 0 || q.x >= W || q.y >= H) continue;
				if (!(g_stencil.Load(int3(q, 0)).g & 0x20)) continue;
				const float dq = g_depth_in.Load(int3(q, 0));
				if (dq > 0 && length(world_at(q, dq) - pw) < 3) cand = true;
			}
			if (cand)
			{
				const int b = (int)floor(pw.z) + 512;
				if (b >= 0 && b < 2048)
				{
					g_wstats.InterlockedAdd(b * 8, 1);
					g_wstats.InterlockedAdd(b * 8 + 4, (uint)((pw.z - floor(pw.z)) * 1024));
				}
				else cand = false;
			}
		}
		const uint nwat = WaveActiveCountBits((st & 0x20) != 0);
		if (WaveIsFirstLane() && nwat) g_wstats.InterlockedAdd(16408, nwat);
	}
	const uint nw = WaveActiveCountBits(water), nc = WaveActiveCountBits(cand);
	if (WaveIsFirstLane())
	{
		if (nw) g_wstats.InterlockedAdd(16400, nw);
		if (nc) g_wstats.InterlockedAdd(16404, nc);
	}

	// GI under water: FC6 fogs what's under water before we add GI, so our GI is faded by the water the light
	// crosses: from the surface down to the point, and from the point to the camera where that's under water
	// (red goes first, then green, then blue)
	float3 gi_fade = 1;
	const bool cam_under = sea_known && cam.z < level - SUBMERGED && cam.z > level - 60;   // (a mountain lake's level says nothing about the valley)
	const float wl = cam_under ? level : sea_plane(level, cam.z);   // the surface as FC6 draws it for this eye
	const float4 surf = water ? g_opaque[px] : 0;
	const float3 wp = cam - vdir * surf.w;   // this pixel's point of the water
	if (water && !sky) gi_fade = exp(-(length(pw - wp) + max(wp.z - pw.z, 0)) * g_gi_params.z * float3(0.35, 0.07, 0.05));
	else if (!water && sea_known && ((st & 0x20) || cam_under))
	{
		const float len = length(pw - cam), z0 = cam.z, z1 = pw.z;
		float under = 0;
		if (z0 < wl && z1 < wl) under = len;
		else if (z0 < wl || z1 < wl) under = len * (wl - min(z0, z1)) / max(abs(z1 - z0), 1e-3);
		under += max(wl - z1, 0);
		gi_fade = exp(-under * g_gi_params.z * float3(0.35, 0.07, 0.05));
	}
	const float flash = g_wstats.Load(METER + 12) ? asfloat(g_wstats.Load(METER + 8)) : 1;
	const float3 giw = gm && !sky ? albedo * g_gi_params.x * gi_fade * clear * seen * flash : 0;
	const float3 gi = later ? 0 : giw * g_gi[px].rgb;

	if (water)
	{
		// FC6's water already has a (screen-space / probe) reflection weighted by Fresnel: move that share toward
		// the ray-traced one. The seabed under it gets its (faded) GI first.
		const float3 wn = float3(surf.yz, sqrt(saturate(1 - dot(surf.yz, surf.yz))));
		const bool fall = wn.z <= 0.5;   // falling water: white, no mirror image
		const float cv = saturate(dot(wn, vdir));
		const float F = 0.02 + 0.98 * pow(1 - cv, 5);
		// FC6 has put its haze over the water already: what lies behind much of it must not shine through again
		const float w = wv.a > 0 ? saturate(F * g_gi_params.y) * smoothstep(0.5, 0.7, wn.z) * exp(-surf.w / max(g_crack.z, 1)) * seen : 0;
		if (later) g_giw[px] = float4(wm == 2 ? 0 : giw * (1 - w), 0);
		const float caus = 1 + (g_caus[px] - 1) * g_crack.w * 0.7 * (1 - F) * dot(gi_fade, 1.0 / 3);   // 0.7: the sun's share of the light
		const float3 under_col = gm == 2 ? gi : (col.rgb - fog.rgb) * max(caus, 0.3) + fog.rgb + gi;
		const float4 wfog = (g_flags.x & 32) ? fog_look(fuv, surf.w * abs(dot(vdir, float3(g_inv_view[0][2], g_inv_view[1][2], g_inv_view[2][2])))) : 0;   // up to the water
		g_color_out[px] = float4(wm == 2 ? (wv.a > 0 ? wv.rgb * F : float3(1, 0, 1) * 0.02) : grade(lerp(under_col, wv.rgb * exp(-wfog.a) + wfog.rgb, w)), col.a);
		// guides: the water surface (depth there, not the seabed's)
		const float3 dv = -vdir;
		const float tb = sky ? 1e9 : length(pw - cam), tp = clamp(surf.w, 0.01, tb);
		const float3 pv1 = mul(g_inv_proj, float4(cur_ndc, 0.5, 1)).xyz / mul(g_inv_proj, float4(cur_ndc, 0.5, 1)).w;
		const float zt = pv1.z / length(pv1) * tp;
		const float4 v0 = mul(g_inv_proj, float4(cur_ndc, 0, 1)), v1 = mul(g_inv_proj, float4(0, 0, 1, 0));
		const float dw = (zt * v0.w - v0.z) / (v1.z - zt * v1.w);
		if (dw > 0 && dw < 1) g_depth[px] = dw;
		// Two things are seen here: the mirror image, which moves like a point as far behind the surface as the ray went (sky: at
		// infinity), and the water with its ground. The colour's history follows the brighter one, the reflection's always the image.
		const float2 own = motion(float4(cam + dv * tp, 1), cur_ndc);
		float2 image = own;
		if (wv.a > 0 && !fall)
		{
			image = wv.a >= 60000 ? motion(float4(dv, 0), cur_ndc) : motion(float4(cam + dv * (tp + wv.a), 1), cur_ndc);
			image = lerp(own, image, smoothstep(0.8, 0.9, wn.z));   // the bends of a stream hold no still image
		}
		const float3 lw = float3(0.2126, 0.7152, 0.0722);
		g_mv[px] = dot(wv.rgb, lw) * w > dot(under_col, lw) * (1 - w) ? image : !sky && !fall && tb - tp < 3 ? smv : own;
#ifndef PLAIN
		g_specmv[px] = image; g_uncovered[px] = 0;
#endif
		if (fall)
		{
			const float y = dot(under_col, lw); const float3 tint = under_col / max(max(under_col.r, max(under_col.g, under_col.b)), 1e-6);
			g_albedo[px] = float4(y > 0 ? tint * 0.5 : 0.5, 1); g_normal[px] = float4(wn, 0.9);
#ifndef PLAIN
			g_spec[px] = float4(0.02, 0.02, 0.02, 1);
#endif
			return;
		}
		const float wr = clamp(surf.x, 0.02, 0.5);
		g_albedo[px] = float4(0.02, 0.03, 0.03, 1);
		g_normal[px] = float4(wn, wr);
#ifndef PLAIN
		const float2 wab = env_brdf(wr, cv);
		g_spec[px] = float4((0.02 * wab.x + wab.y).xxx, 1);
#endif
		return;
	}

#ifndef PLAIN
	const float2 ab = env_brdf(rough, saturate(dot(n, vdir)));
	g_specmv[px] = em.a > 1.5 || stuck ? smv : reflection_motion(px, cur_ndc, pw, em.a > 0.5 ? em.xyz : 0, n, rough, smv);
	g_spec[px] = float4((0.04 * ab.x + ab.y).xxx, 1);
	if (gm != 2) col.rgb = max(col.rgb + reflection_detail(px) * (0.04 * ab.x + ab.y) * clear, 0);
#endif
	float open = 1;
	if (g_crack.x > 0) open = 1 - saturate(cracks(px, d, pw) * g_crack.x) * dot(gi_fade, 1.0 / 3) * seen;   // under water FC6's fog lies over it already
	const float3 body = max(col.rgb - fog.rgb, 0);   // without the light of the fog, which no crack darkens
	const float lit = gm == 0 ? dot(body, 1) / max(dot(col.rgb, 1), 1e-6) : 1;   // (with GI light_apply finds its share by itself)
	if (later) g_giw[px] = float4(giw * open, saturate((250 - length(pw - cam)) / 150) * lit);
	g_albedo[px] = float4(albedo * open, 1);   // (the guide too: the upscaler then keeps the cracks as a detail of the surface)
	g_color_out[px] = float4(gm == 2 ? gi * open : grade((body + gi) * open + min(fog.rgb, col.rgb)), col.a);
	g_normal[px] = float4(n, rough);
}
