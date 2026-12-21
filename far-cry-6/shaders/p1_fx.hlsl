// FC6 RTGI: fire, explosions, sparks and muzzle flashes as light sources for ReSTIR (p1_gi.hlsl, gi_initial).
//
// FC6 draws them as sprites on top of the lit picture: no surface, no depth, nothing a ray can hit. What we know:
//   g_before / g_after   FC6's lit picture before the first of those sprites and after the last: the light they add
//   g_near / g_far       depth of the nearest and farthest sprite (src/effects.hpp draws FC6's sprites again, depth
//                        only, 1/8 of the render size)
// Out of that, a list of glowing spots: one per 8x8 pixels, in the middle of the flame's depth, with its radiance in
// the units of the final picture (the one the GI shades its hits with).
//
//   fx_mean    the picture's average brightness without the effects (first, so a muzzle flash counts in its one frame)
//   fx_cells   one group per 64x64 pixel tile: 8x8 spots and their running sum of power
//   fx_cdf     running sum over the tiles (drawing a spot = two binary searches), how much the
//              total changed since last frame (an explosion makes the GI drop its history there)
//
// Smoke, dust and glass also add light to the picture. Only what outshines the picture's average counts as a source.

cbuffer Cam : register(b0) { row_major float4x4 g_inv_view; row_major float4x4 g_inv_proj; };
cbuffer Args : register(b1)
{
	uint2 g_wh;        // render size
	uint2 g_tiles;     // 64 px tiles
	float g_strength;
	uint  g_fresh;     // 1 = no effects last frame
	uint  g_tame;      // 1 = limits as below (the tests measure without)
	uint  g_unused;
};
Texture2D<float4> g_before : register(t0);
Texture2D<float4> g_after : register(t1);
Texture2D<float4> g_lit : register(t2);     // the final picture at render size
Texture2D<float> g_near : register(t3);     // reversed Z: the largest depth
Texture2D<float> g_far : register(t4);      // the smallest
Texture2D<float> g_depth : register(t5);    // the scene
// [0] total power, [4] change 0..1, [8] tiles x, [12] tiles y, [16] mean brightness, [20] spots, [24] brightest spot's distance
// [64 ...] running sum per tile, [65600 ...] spots, 32 bytes: radiance, running sum in
// its tile, world position, (sqrt of its area, share of the picture's light that is the effect's) as halves
RWByteAddressBuffer g_fx : register(u0);
static const uint RUN = 64, SPOTS = 65600;

float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

groupshared float gs_w[64];
groupshared uint gs_n;

[numthreads(64, 1, 1)]
void fx_mean(uint gi : SV_GroupIndex)
{
	// 64 x 32 points all over the picture
	float s = 0, c = 0;
	for (uint i = 0; i < 32; ++i)
	{
		const int3 q = int3((float2(gi, i) + 0.5) / float2(64, 32) * g_wh, 0);
		const float3 l = g_lit.Load(q).rgb, a = g_after.Load(q).rgb, b = g_before.Load(q).rgb;
		const float v = lum(l - l * saturate((a - b) / max(a, 1e-6)));
		if (v >= 0 && v < 65000) { s += v; c += 1; }
	}
	gs_w[gi] = s / max(c, 1.0);
	GroupMemoryBarrierWithGroupSync();
	if (gi) return;
	float m = 0;
	for (uint k = 0; k < 64; ++k) m += gs_w[k];
	g_fx.Store(16, asuint(m / 64)); g_fx.Store(28, 0);
}

[numthreads(8, 8, 1)]
void fx_cells(uint3 gid : SV_GroupID, uint gi : SV_GroupIndex, uint3 id : SV_DispatchThreadID)
{
	if (gi == 0) gs_n = 0;
	GroupMemoryBarrierWithGroupSync();
	const uint tile = gid.y * g_tiles.x + gid.x;
	const uint at = SPOTS + (tile * 64 + gi) * 32;
	const uint2 p0 = id.xy * 8;
	const float mean = asfloat(g_fx.Load(16));
	float3 E = 0;
	float l_all = 0, l_fx = 0, cnt = 0, n = 0, f = 1;
	if (all(p0 < g_wh))
	{
		// sprites here, or right beside (the small target only tests one point per 8x8 pixels)
		uint2 dim; g_near.GetDimensions(dim.x, dim.y);
		[unroll] for (int y = -1; y <= 1; ++y) [unroll] for (int x = -1; x <= 1; ++x)
		{
			const int2 q = clamp(int2(id.xy) + int2(x, y), int2(0, 0), int2(dim) - 1);
			const float a = g_near.Load(int3(q, 0));
			if (a > 0) { n = max(n, a); f = min(f, g_far.Load(int3(q, 0))); }
		}
		for (uint i = 0; i < 16; ++i)
		{
			const uint2 q = p0 + uint2(i & 3, i >> 2) * 2 + 1;
			if (any(q >= g_wh)) continue;
			const float3 l = g_lit.Load(int3(q, 0)).rgb;
			if (!(all(l == l) && all(l < 65000))) continue;
			l_all += lum(l); cnt += 1;
			if (n <= 0 || mean <= 0) continue;
			const float3 a = g_after.Load(int3(q, 0)).rgb, b = g_before.Load(int3(q, 0)).rgb;
			const float3 e = l * saturate((a - b) / max(a, 1e-6));
			const float le = lum(e);
			if (!(le > 0)) continue;
			const float hot = smoothstep(1.5, 5.0, le / mean);   // smoke, dust and mist only pass light on (one to three times the average): no source. Fire, sparks, flashes, an EMP are far above
			// FC6 draws them as bright as looks good through its bloom, not as bright as they light: beyond some 40 times the picture's average slower
			const float M = 40 * mean;
			E += e * hot * (g_tame ? log(1 + le / M) * M / le : 1); l_fx += le * hot;
		}
	}
	const float k = 1 / max(cnt, 1.0);
	E *= k;
	float w = 0;
	if (lum(E) > 0)
	{
		const uint2 c = min(p0 + 4, g_wh - 1);
		const float sd = g_depth.Load(int3(c, 0));
		f = max(f, sd); n = max(n, f);                      // sprites behind the scene's surface don't show
		const float d = 2 * n * f / max(n + f, 1e-12);      // middle of the flame
		const float2 ndc = float2((p0.x + 4.0) / g_wh.x * 2 - 1, 1 - (p0.y + 4.0) / g_wh.y * 2);
		float4 v = mul(g_inv_proj, float4(ndc, d, 1)); v.xyz /= v.w;
		const float3 pos = mul(g_inv_view, float4(v.xyz, 1)).xyz;
		const float side = 8 * abs(v.z) * sqrt(4 * abs(g_inv_proj[0][0] * g_inv_proj[1][1]) / (float(g_wh.x) * g_wh.y));
		if (all(pos == pos) && d > 0 && abs(v.z) < 1000)
		{
			E *= g_strength * (g_tame ? lerp(0.25, 1, smoothstep(0.6, 2.5, abs(v.z))) : 1);   // right at the eye: the own gun's flash, which FC6 lights with a lamp of its own
			w = lum(E) * side * side;
			g_fx.Store3(at + 16, asuint(pos));
			g_fx.Store(at + 28, f32tof16(side) | f32tof16(saturate(l_fx / max(l_all, 1e-9))) << 16);
			InterlockedAdd(gs_n, 1);
		}
	}
	if (w <= 0) { E = 0; g_fx.Store(at + 28, 0); }
	g_fx.Store3(at, asuint(E));
	gs_w[gi] = w;
	GroupMemoryBarrierWithGroupSync();
	float run = 0;
	for (uint i = 0; i <= gi; ++i) run += gs_w[i];
	g_fx.Store(at + 12, asuint(run));
	if (gi == 63)
	{
		g_fx.Store(RUN + tile * 4, asuint(run));
		if (gs_n) g_fx.InterlockedAdd(28, gs_n);
	}
}

[numthreads(1, 1, 1)]
void fx_cdf()
{
	const uint n = g_tiles.x * g_tiles.y;
	float run = 0;
	for (uint i = 0; i < n; ++i)
	{
		run += asfloat(g_fx.Load(RUN + i * 4));
		g_fx.Store(RUN + i * 4, asuint(run));
	}
	const float prev = g_fresh ? 0 : asfloat(g_fx.Load(0)), big = max(run, prev);
	g_fx.Store4(0, uint4(asuint(run), asuint(big > 0 ? abs(run - prev) / big : 0), g_tiles));
	g_fx.Store(20, g_fx.Load(28));
}
