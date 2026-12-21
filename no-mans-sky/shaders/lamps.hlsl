// Shadows of the game's lamps. The game adds the light of all lamps in one go; what that pass added is multiplied by the part of it that arrives.
//   KEEP  before that pass: remember the picture      TRACE  per pixel, pick a lamp by how much it gives here and look whether it is in sight
//   APPLY picture = before + (after - before) * part in sight
#include "lights.hlsli"
#ifdef KEEP
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float3> pic;
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID) { if (all(id.xy < P.size)) outp[id.xy] = float4(pic[id.xy], 0); }
#endif
#ifdef APPLY
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float3> pic;
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.size)) return;
	float part = t0[px].x;
	if (P.debug_view == 5) { pic[px] = part; return; }
	float3 now = pic[px], lamps = max(0, now - t1[px].rgb);
	float k = lerp(1, part, P.lamp_strength);
	if (k < 0.999 && any(lamps > 0)) pic[px] = now - lamps * (1 - k);
}
#endif
#ifdef TRACE
// t0 place and normal, t2 the game's light groups of a surface, tu its list of lamps per 8x8 pixels: 16 words, 4x4 texels
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.size)) return;
	float4 g = t0[px];
	outp[px] = float4(1, 1, 0, 0);
	if (g.w > 1e20) return;
	float3 n = unpacked(g.w), rel = g.xyz - eye(); float dist = length(rel); uint groups = uint(t2[px].x * 255 + 0.5);
	uint s = px.x * 2473 + px.y * 7919 + P.o2.z * 30011; pcg(s); s ^= px.y << 16; pcg(s);
	uint2 tile = px / 8 * 4; float sum = 0; uint pick[4] = { ~0u, ~0u, ~0u, ~0u }; uint rays = clamp(P.lamp_rays, 1, 4), k;
	for (uint w = 0; w < 16; ++w)
	{
		uint bits = tu[tile + uint2(w & 3, w >> 2)].x;
		if (all((px & 7) == 0) && bits) stats.InterlockedOr(64 + w * 4, bits);      // the lamps in use, for the light in the air
		while (bits)
		{
			uint b = firstbitlow(bits); bits &= bits - 1;
			lamp_t l = lamp_of(w * 32 + b);
			if (!(l.groups & 15 & groups) || ((l.groups >> 4) && (l.groups >> 4) != (groups >> 4 & 15))) continue;
			float3 to = l.pos - g.xyz; float a = lamp_at(l, to);
			if (a <= 0) continue;
			float give = a * dot(lamp_colour(w * 32 + b), float3(0.25, 0.6, 0.15)) * (saturate(dot(n, normalize(to))) + 0.01);
			if (!(give > 0)) continue;
			sum += give;
			for (k = 0; k < rays; ++k) if (rnd(s) * sum <= give) pick[k] = w * 32 + b;
		}
	}
	if (sum <= 0) return;
	float bias = P.bias * (0.004 + dist * 0.0012), seen = 0; float3 o = g.xyz + n * bias - rel / dist * bias;
	for (k = 0; k < rays; ++k) seen += pick[k] == ~0u ? 1 : lamp_seen(lamp_of(pick[k]), o, s);
	outp[px] = float4(seen / rays, 1, 0, 0);
}
#endif
