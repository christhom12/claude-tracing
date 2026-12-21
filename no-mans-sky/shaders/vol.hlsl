// Light in the air: sunbeams and the glow around lamps, with real shadows in them. Half resolution.
//   MARCH     some places along the line of sight, from each a ray to the sun and one to a lamp
//   TEMPORAL, BLUR   calm it down      APPLY   back to full size along the edges of things, added to the picture
#include "lights.hlsli"
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;     // light, distance of what lies behind
uint2 full(uint2 q) { return min(q * 2, P.size - 1); }
// evenly spread over neighbours and frames, so a small blur takes it all out; pure chance leaves blotches
float even(uint2 px, uint frame) { float2 q = px + 5.588238 * (frame & 63); return frac(52.9829189 * frac(dot(q, float2(0.06711056, 0.00583715)))); }
float deep(float d) { return min(d, P.vol_range); }      // behind the last of the lit air all depths look the same
#ifdef MARCH
// light thrown forward, 1 = the same in all directions
float phase(float c) { float g = P.vol_aim; return (1 - g * g) / pow(max(1 + g * g - 2 * g * c, 1e-4), 1.5) * 0.0795775; }
float near_(float3 to) { float d = dot(to, to); return d / (d + 0.25); }      // right at a lamp its light would grow without end
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.half_size)) return;
	uint2 q = full(px); float4 g = t0[q]; float3 v = normalize(ray_dir((q + 0.5) / P.size)), e = eye(); float end = g.w > 1e20 ? 1e5 : distance(g.xyz, e), way = min(end, P.vol_range);
	uint s = px.x * 3163 + px.y * 6841 + P.o2.z * 21893; pcg(s); s ^= px.y << 16; pcg(s); uint inst;
	float3 to_sun = sun(), sc = max(0, rec2020(c4(P.o1.y).rgb * c4(P.o1.y).w)), sum = 0; bool sunny = (P.vol_on & 1) && any(sc > 0) && dot(to_sun, to_sun) > 0.5; to_sun = normalize(to_sun + float3(0, 1e-6, 0));
	uint word[16], total = 0; if (P.vol_on & 2) for (uint w = 0; w < 16; ++w) { word[w] = stats.Load(64 + w * 4); total += countbits(word[w]); }
	uint steps = max(P.vol_steps, 1); float start = even(px, P.o2.z);
	for (uint i = 0; i < steps; ++i)
	{
		// closer together near the eye
		float x = (i + start) / steps, t = way * x * x, dt = way * 2 * x / steps; float3 o = e + v * t;
		float left = exp(-P.vol_density * t), give = P.vol_density * left * dt;
		// beyond the reach it fades, so there is no wall of light at its end
		give *= saturate((P.vol_range - t) / (P.vol_range * 0.3)) * air_at(o);
		if (give <= 0) continue;
		if (sunny) { float3 d = to_sun; if (trace_ray(o, d, 0.02, P.sun_range, 3, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, inst) < 0) sum += sc * phase(dot(v, d)) * give; }
		if (!total) continue;
		float all_ = 0, mine = 0; uint pick = ~0u;
		for (uint w = 0; w < 16; ++w)
		{
			uint bits = word[w];
			while (bits)
			{
				uint b = w * 32 + firstbitlow(bits); bits &= bits - 1; lamp_t l = lamp_of(b); float3 to = l.pos - o; float a = lamp_at(l, to) * near_(to);
				if (a <= 0) continue;
				float y = a * dot(lamp_colour(b), float3(0.25, 0.6, 0.15)); if (!(y > 0)) continue;
				all_ += y; if (rnd(s) * all_ <= y) { pick = b; mine = y; }
			}
		}
		if (pick == ~0u || mine <= 0) continue;
		lamp_t l = lamp_of(pick); float3 to = l.pos - o;
		if (lamp_seen(l, o, s) > 0) sum += lamp_colour(pick) * lamp_at(l, to) * near_(to) * (all_ / mine) * phase(dot(v, normalize(to))) * give * P.vol_lamps;
	}
	if (any(isnan(sum)) || any(isinf(sum))) sum = 0;
	outp[px] = float4(min(sum, 1000), min(end, 60000));
}
#endif
#ifdef TEMPORAL
// t0 this frame, t1 the sum so far, t2 motion, t3 how many frames are in it
[[vk::binding(12, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> count;
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	int2 px = id.xy; if (any(px >= (int2)P.half_size)) return;
	float4 now = t0[px]; float3 m1 = 0, m2 = 0; float c = 0;
	for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) { float3 v = t0[clamp(px + int2(x, y), 0, (int2)P.half_size - 1)].rgb; m1 += v; m2 += v * v; c += 1; }
	m1 /= c; float3 dev = sqrt(max(0, m2 / c - m1 * m1));
	float2 jit = 0; float4 dj = c4(P.o2.x); if (cam.Load(P.o2.y) != 0) jit = float2(dj.z, -dj.w) - float2(dj.x, -dj.y);
	float2 at = ((px + 0.5) / P.half_size + t2[full(px)].xy + jit) * P.half_size - 0.5; int2 b = floor(at); float2 f = at - b; float4 old = 0; float w = 0;
	for (int k = 0; k < 4; ++k)
	{
		int2 o = int2(k & 1, k >> 1), q = b + o; if (any(q < 0) || any(q >= (int2)P.half_size)) continue;
		float4 h = t1[q]; if (abs(deep(h.w) - deep(now.w)) > 0.2 * deep(now.w) + 0.5) continue;
		float ww = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 1e-4; old += float4(h.rgb, t3[q].x) * ww; w += ww;
	}
	float len = 1; float3 r = now.rgb;
	if (w > 0.01) { old /= w; len = min(old.w + 1, P.history); r = lerp(clamp(old.rgb, m1 - dev * 3 - m1 * 0.15, m1 + dev * 3 + m1 * 0.15), now.rgb, 1 / len); }
	outp[px] = float4(r, now.w); count[px] = len;
}
#endif
#ifdef BLUR
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	int2 px = id.xy; if (any(px >= (int2)P.half_size)) return;
	float4 v = t0[px]; float4 sum = float4(v.rgb, 1); 
	for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x)
	{
		int2 q = px + int2(x, y) * (int)P.step; if (!(x | y) || any(q < 0) || any(q >= (int2)P.half_size)) continue;
		float4 h = t0[q]; sum += float4(h.rgb, 1) * exp(-0.35 * (x * x + y * y) - abs(deep(h.w) - deep(v.w)) / (0.2 * deep(v.w) + 0.3));
	}
	outp[px] = float4(sum.rgb / sum.a, v.w);
}
#endif
#ifdef APPLY
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float3> pic;
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.size)) return;
	float4 g = t1[px]; float d = g.w > 1e20 ? 60000 : min(distance(g.xyz, eye()), 60000);
	float2 at = (px + 0.5) * 0.5 - 0.5; int2 b = floor(at); float2 f = at - b; float4 sum = 0;
	for (int k = 0; k < 4; ++k)
	{
		int2 o = int2(k & 1, k >> 1); float4 h = t0[clamp(b + o, 0, (int2)P.half_size - 1)];
		sum += float4(h.rgb, 1) * ((o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 0.01) * (exp(-abs(deep(h.w) - deep(d)) / (0.05 * deep(d) + 0.1)) + 1e-4);
	}
	float3 l = sum.rgb / sum.a * P.vol_strength;
	pic[px] = P.debug_view == 6 ? l : pic[px] + l;
}
#endif
