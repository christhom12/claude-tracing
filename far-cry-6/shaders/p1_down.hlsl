// FC6 RTGI: Ray Reconstruction upscaling. RR's output is screen size; this box-filters it back to FC6's render
// size for what still reads the render-size image: the TAA resolve's target (in case FC6's own upscale pass
// runs after all) and next frame's GI hit shading (last frame's lit image).

cbuffer down_cb : register(b0)
{
	uint2 g_lo;   // render size
	uint2 g_hi;   // RR output (screen) size
};

Texture2D<float4> g_src : register(t0);
RWTexture2D<float4> g_dst : register(u0);

[numthreads(8, 8, 1)]
void rr_down(uint2 p : SV_DispatchThreadID)
{
	if (any(p >= g_lo)) return;
	const float2 sc = float2(g_hi) / float2(g_lo);
	const int2 i0 = int2(floor(float2(p) * sc));
	const int2 i1 = min(int2(ceil((float2(p) + 1) * sc)) - 1, int2(g_hi) - 1);
	float4 s = 0; float n = 0;
	for (int y = i0.y; y <= i1.y && y < i0.y + 4; ++y)
		for (int x = i0.x; x <= i1.x && x < i0.x + 4; ++x)
		{
			s += g_src[int2(x, y)];
			n += 1;
		}
	g_dst[p] = s / max(n, 1.0);
}
