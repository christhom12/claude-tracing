// FC6 RTGI: what the upscaler made, checked against what it got. At depth edges Ray Reconstruction now and then makes a dot thousands of times
// as bright as anything in its input (tests/test_frame.cpp: 16000 from a picture that ends at 0.4). Such a dot glows through FC6's
// bloom and lights its surroundings in the next frame's rays. Limit: 16 times the brightest input pixel near it, or what was there last frame (a lamp smaller than a pixel
// isn't in every frame's input). Pixels within the limit are not touched.

cbuffer guard_cb : register(b0)
{
	uint2 g_in;    // render size
	uint2 g_out;   // the upscaler's output
};
Texture2D<float4> g_src : register(t0);    // its input
Texture2D<float4> g_last : register(t1);   // last frame's picture, render size
RWTexture2D<float4> g_dst : register(u0);

float top(float3 c) { return max(c.r, max(c.g, c.b)); }
[numthreads(8, 8, 1)]
void rr_guard(uint2 p : SV_DispatchThreadID)
{
	if (any(p >= g_out)) return;
	const float3 c = g_dst[p].rgb; const float y = top(c);
	const int2 q = int2((p + 0.5) * float2(g_in) / float2(g_out)), last = int2(g_in) - 1;
	if (y <= 16 * top(g_src.Load(int3(min(q, last), 0)).rgb)) return;   // nearly all
	float most = 1e-4;
	[loop] for (int i = 0; i < 25; ++i)
	{
		const int2 o = int2(i % 5, i / 5) - 2; const int3 at = int3(clamp(q + o, int2(0, 0), last), 0);
		const float a = 16 * top(g_src.Load(at).rgb), b = all(abs(o) < 2) ? top(g_last.Load(at).rgb) : 0;
		if (a < 1e6) most = max(most, a); if (b < 1e6) most = max(most, b);
	}
	if (!(y <= most)) g_dst[p] = float4(y < 1e6 ? c * (most / y) : g_src.Load(int3(min(q, last), 0)).rgb, 1);
}
