// Smooths along surfaces: a neighbour counts by how far it lies off this pixel's plane in metres, not by its distance on the screen.
// t0 place and normal, t1 what to smooth (x occlusion, y sun, z frames gathered, w half width of the shadow's soft edge in metres).
#include "common.hlsli"
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	int2 px = id.xy; if (any(px >= (int2)P.size)) return;
	float4 g = t0[px], v = t1[px];
	if (g.w > 1e20) { outp[px] = v; return; }
	float3 n = unpacked(g.w); float dist = distance(g.xyz, eye());
	float plane = P.blur_plane * (0.002 * dist + 0.003), young = 1 + 3 * saturate(1 - v.z / 8);
	// a shadow is only smoothed as far as its edge is really soft there: the pattern of leaves stays
	float soft = v.w + 0.0004 * dist, k2 = 0.5 / (soft * soft);
	static const float kern[3] = { 0.375, 0.25, 0.0625 };
	float2 sum = v.xy * kern[0] * kern[0]; float2 ws = kern[0] * kern[0];
	for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x)
	{
		if (!(x | y)) continue;
		int2 q = px + int2(x, y) * (int)P.step;
		if (any(q < 0) || any(q >= (int2)P.size)) continue;
		float4 h = t0[q];
		if (h.w > 1e20) continue;
		float4 u = t1[q];
		float w = kern[abs(x)] * kern[abs(y)] * exp(-abs(dot(n, h.xyz - g.xyz)) / plane) * pow(saturate(dot(n, unpacked(h.w))), P.blur_normal);
		// edges inside the result (a shadow's outline) hold once enough frames are in
		float2 wv = w * exp(-abs(u.xy - v.xy) * float2(2.5, 5) * saturate(v.z / 16));
		float3 away = h.xyz - g.xyz; wv.y *= exp(-dot(away, away) * k2);
		sum += u.xy * wv; ws += wv;
	}
	outp[px] = float4(sum / ws, v.zw);
}
