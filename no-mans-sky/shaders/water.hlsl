// What the water mirrors. After the game has drawn its water: a ray from each spot of the surface, along the waves as they are drawn. Where it meets something,
// that takes the place of what the game mirrors there: its surroundings, or the picture itself where it found something in it.
// t0 unused, t1 places and normals of this frame, t2 the water's depth, t3 its mask (kind * 32 + cascade; 2 = seen from above), tu what the game found in the picture (optional, P.step)
#include "gi.hlsli"
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float4> light;
float3 place_of(int2 q, out bool ok) { bool in_ = all(q >= 0) && all(q < (int2)P.size); q = clamp(q, 0, (int2)P.size - 1); float z = t2[q].r, n = c4(P.o0.w).x, f = c4(P.o0.w).y, d = n / (z * (f - n) + n); ok = in_ && d < 0.999; return ray_dir((q + 0.5) / P.size) * d; }
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	int2 px = id.xy; if (any(px >= (int2)P.size)) return; float2 mask = t3[px].xy; if ((uint)(mask.x * 255 + 0.5) >> 5 != 2) return;
	bool ok, a, b, c, d; float3 p = place_of(px, ok), l = place_of(px - int2(1, 0), a), r = place_of(px + int2(1, 0), b), u = place_of(px - int2(0, 1), c), w = place_of(px + int2(0, 1), d); if (!ok) return;
	float far_ = length(p); float4 g = t1[px]; if (g.w < 1e20 && distance(g.xyz, eye()) < far_ - 0.01 - 0.002 * far_) return;      // something stands before it
	float3 tx = !b || (a && distance(l, p) < distance(r, p)) ? p - l : r - p, ty = !d || (c && distance(u, p) < distance(w, p)) ? p - u : w - p, n = cross(tx, ty), v = p / far_; float ln = length(n); if (!(ln > 0)) return; n /= ln; if (dot(n, v) > 0) n = -n;
	float3 to = reflect(v, n), at = p + eye(); uint s = seed_of(px, 11); hit_t h = meet(at + n * (0.01 + 0.002 * far_), to, max(P.refl_range, far_ * P.lod_reach), 3, 0, s); if (h.sky) return;
	float3 was = env_spec.SampleLevel(lin, env_uv(to), 0).rgb; if (!(P.gi_flags & GI_ENV)) was = 0;
	if (P.step) { uint k = tu[px].x; if (k & 1) was = float3(f16tof32((k >> 22 & 1023) << 5), f16tof32((k >> 11 & 2047) << 4), f16tof32((k >> 1 & 1023) << 5)); }
	float f = saturate(0.02 + 0.98 * pow(1 - saturate(-dot(n, v)), 5)); float3 add = (h.L - was) * f * P.refl_strength; float big = max(abs(add.r), max(abs(add.g), abs(add.b))); if (big > P.gi_clamp) add *= P.gi_clamp / big;
	float4 o = light[px]; if (!bad(add)) light[px] = float4(max(o.rgb + add, 0), o.a);
}
