// Adds up results over time, found again by place in the world: a pixel's history only counts if it was the same spot of the same surface.
// t0 this frame's place and normal, t1 last frame's, t2 motion, t3 history; in2 = this frame's noisy result.
#include "common.hlsli"
[[vk::binding(10, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> in2;
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	int2 px = id.xy; if (any(px >= (int2)P.size)) return;
	float4 g = t0[px]; float2 now = in2[px].xy;
	if (g.w > 1e20) { outp[px] = float4(1, 1, 1, 0); return; }
	float3 n = unpacked(g.w); float dist = distance(g.xyz, eye());
	// spread of the neighbourhood on the same surface: old values far outside it are out of date
	float2 m1 = 0, m2 = 0; float c = 0, soft = 0;
	for (int y = -3; y <= 3; ++y) for (int x = -3; x <= 3; ++x)
	{
		int2 q = clamp(px + int2(x, y), 0, (int2)P.size - 1); float4 h = t0[q];
		if (h.w > 1e20 || abs(dot(n, h.xyz - g.xyz)) > 0.01 * dist + 0.02) continue;
		float3 s = in2[q].xyz; float2 v = s.xy; soft = max(soft, s.z); m1 += v; m2 += v * v; c += 1;
	}
	m1 /= max(c, 1); float2 dev = sqrt(max(0, m2 / max(c, 1) - m1 * m1));
	float4 old = 0; float w = 0;
	float2 uv = (px + 0.5) / P.size, jit = 0; float4 dj = c4(P.o2.x);
	if (cam.Load(P.o2.y) != 0) jit = float2(dj.z, -dj.w) - float2(dj.x, -dj.y);
	float2 at = (uv + t2[px].xy + jit) * P.size - 0.5; int2 b = floor(at); float2 f = at - b;
	for (int k = 0; k < 4; ++k)
	{
		int2 o = int2(k & 1, k >> 1), q = b + o;
		if (any(q < 0) || any(q >= (int2)P.size)) continue;
		float4 h = t1[q];
		if (h.w > 1e20) continue; h.xyz += moved_now();
		// still things: the very same plane in the world. Things that move were elsewhere; their normal has to do.
		float3 nh = unpacked(h.w);
		if (!same_spot(g.xyz, n, dist, h.xyz, nh, length(t2[px].xy) > 0.0005, 0.004)) continue;
		float ww = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 1e-4;
		old += t3[q] * ww; w += ww;
	}
	float len = 0;
	if (w > 0.01) { old /= w; len = old.z; }
	len = min(len + 1, P.history);
	if (len > 1) old.xy = clamp(old.xy, m1 - dev * 1.5 - 0.05, m1 + dev * 1.5 + 0.05);
	// a shadow with a sharp edge has no noise: older frames would only smear it
	float width = len > 1 ? max(old.w, soft) : soft; float2 a = float2(1 / len, max(1 / len, 0.6 - 0.2 * width / (0.0012 * dist)));
	outp[px] = float4(len > 1 ? lerp(old.xy, now, a) : now, len, len > 1 ? lerp(old.w, soft, max(0.15, 1 / len)) : soft);
}
