// Puts the results into the game's own lighting. AO: the occlusion channel that its ambient and lamp light read. SUN: its sunlight buffer.
// No fixed formats: RenoDX may have upgraded them.
#include "common.hlsli"
#include "relief.hlsli"
#ifdef AO
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float4> mat;
#else
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float3> light;
[[vk::binding(11, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float3> ambient;
[[vk::binding(12, 0)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> geo;
float3 colour_of(uint i) { uint s = i * 7919 + 13; return float3(rnd(s), rnd(s), rnd(s)); }
#endif
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.size)) return;
	float4 r = t0[px];
#ifdef AO
	float4 m = mat[px];
	float ao = P.ao_mode ? lerp(1, pow(saturate(r.x), P.ao_power), P.ao_strength) : 1, fine = relief(px).open;
	// the occlusion painted into the materials stays; only the game's screen-space part is replaced
	float own = P.has_orig ? float(tu[px].x & 255) / 255 : 1;
	if (P.ao_mode == 1) m.x = min(own, ao); else if (P.ao_mode == 2) m.x = min(m.x, ao);
	m.x *= fine; mat[px] = m;
#else
	if (P.sun_on) light[px] *= lerp(1, r.y * relief(px).sun, P.sun_strength);
	if (P.debug_view)
	{
		float4 g = geo[px]; float3 c = 0;
		if (P.debug_view == 1) c = r.x * relief(px).open;
		else if (P.debug_view == 2) c = r.y * relief(px).sun;
		else
		{
			float3 v = normalize(ray_dir((px + 0.5) / P.size)); uint inst;
			float t = trace_ray(eye(), v, 0.01, 20000, 1, RAY_FLAG_NONE, inst);
			float dist = g.w > 1e20 ? -1 : distance(g.xyz, eye());
			if (P.debug_view == 3) c = t < 0 ? float3(0.02, 0.03, 0.06) : colour_of(inst) / (1 + t * 0.005);
			else if (dist < 0) c = t < 0 ? 0 : float3(0.3, 0, 0.3);                       // purple: rays hit where the picture shows sky
			else c = t < 0 ? float3(0.8, 0, 0) : abs(t - dist) < 0.01 * dist + 0.02 ? float3(0, 0.5, 0) : t < dist ? float3(0.8, 0.5, 0) : float3(0, 0.2, 0.9);
		}
		ambient[px] = c; light[px] = 0;
	}
#endif
}
