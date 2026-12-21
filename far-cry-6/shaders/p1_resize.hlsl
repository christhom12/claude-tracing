// FC6 RTGI: the last step from DLSS's or FSR's output to the screen, when that is smaller than the screen (rr_out_size in src/rr.hpp).
// A sharp 4x4 bicubic (Catmull-Rom and a little more), on colours squeezed into 0..1 so bright dots don't ring, kept within
// what the four pixels around show: a little below them for sharpness, never above the brightest (near the top of the squeezed scale
// a little more is many times as bright: a dot of 12.6 beside pixels of 6.4, at 5120x2160 from 4096x1728).

cbuffer size_cb : register(b0)
{
	uint2 g_out;   // screen
	uint2 g_in;    // the upscaler's output
};
Texture2D<float4> g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);   // (the table has a t1 for p1_guard.hlsl)

float3 squeeze(float3 c) { c = max(c, 0); return c / (1 + max(c.r, max(c.g, c.b))); }
float3 back(float3 c) { return c / max(1 - max(c.r, max(c.g, c.b)), 1e-4); }
float4 cubic(float f)   // weights of the pixels at -1, 0, 1, 2
{
	const float A = -0.65; const float4 x = float4(1 + f, f, 1 - f, 2 - f);
	const float2 m = ((A + 2) * x.yz - (A + 3)) * x.yz * x.yz + 1, o = ((A * x.xw - 5 * A) * x.xw + 8 * A) * x.xw - 4 * A;
	return float4(o.x, m.x, m.y, o.y);
}
[numthreads(8, 8, 1)]
void rr_resize(uint2 p : SV_DispatchThreadID)
{
	if (any(p >= g_out)) return;
	const float2 at = (p + 0.5) * float2(g_in) / float2(g_out) - 0.5; const int2 i = int2(floor(at)); const float2 f = at - i;
	const float4 wx = cubic(f.x), wy = cubic(f.y); const int2 last = int2(g_in) - 1;
	float3 s = 0, lo = 1, hi = 0; float w = 0;
	[unroll] for (int y = 0; y < 4; ++y) [unroll] for (int x = 0; x < 4; ++x)
	{
		const float3 c = squeeze(g_src.Load(int3(clamp(i + int2(x, y) - 1, int2(0, 0), last), 0)).rgb); const float k = wx[x] * wy[y];
		s += c * k; w += k;
		if (x > 0 && x < 3 && y > 0 && y < 3) { lo = min(lo, c); hi = max(hi, c); }
	}
	const float3 room = (hi - lo) * 0.1;
	g_dst[p] = float4(back(clamp(s / w, max(lo - room, 0), min(hi, 0.9999))), 1);
}
