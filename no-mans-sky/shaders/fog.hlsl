// The game's own fog, clouds, smoke and glowing effects, set right in the world.
//   FOG      the share of the sun that reaches the fog along the line of sight: rays from places in the world, spread the way this pixel's fog is
//   SHADE    the game's fog image (its light, how much of it covers) is dimmed by that before the game lays it over the picture
//   SMOKE    the same for the image its smoke and particles are drawn into; where they are comes out of the depth sums the game keeps for them
//   CARRY, CELLS, ROWS, SUM   what effects add to the picture becomes a list of lights with a place in the world. What goes out of view stays in the list for a while:
//            the game stops drawing it there, but a fire behind you still shines
#include "gi.hlsli"
#include "glow.hlsli"
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float4> light;
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;
uint2 full(uint2 q) { return min(q * 2, P.size - 1); }
// evenly spread over neighbours and frames, so a small blur takes it all out; pure chance leaves blotches
float even(uint2 px, uint frame) { float2 q = px + 5.588238 * (frame & 63); return frac(52.9829189 * frac(dot(q, float2(0.06711056, 0.00583715)))); }
// metres from the eye for ray_dir, from the sums of depth: the game writes them with the sign turned round
float smoke_depth(float4 m, float all_, out float wide)
{
	float z = saturate(-m.x / all_), n = c4(P.o0.w).x, f = c4(P.o0.w).y; wide = sqrt(max(m.y / all_ - z * z, 0)) / max(z, 1e-6); return n / (z * (f - n) + n);
}
#ifdef FOG
// t0 = places, t1 = the game's fog
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.half_size)) return;
	uint2 q = full(px); float4 g = t0[q]; float3 v = normalize(ray_dir((q + 0.5) / P.size)), e = eye(), to = sun(); float end = g.w > 1e20 ? 1e5 : distance(g.xyz, e), way = min(end, 20000), a = saturate(t1[px].a);
	float4 sc = c4(P.o1.y); float seen = 1; uint inst;
	if (sc.w > 0 && any(sc.rgb > 0) && dot(to, to) > 0.5 && a > 0.004)
	{
		to = normalize(to); uint s = px.x * 3163 + px.y * 6841 + P.o2.z * 21893; pcg(s); s ^= px.y << 16; pcg(s);
		// as thick everywhere as it must be to cover this much: the thicker, the nearer its light comes from
		float k = -log(1 - min(a, 0.995)) / way, whole = 1 - exp(-k * way); uint n = max(P.fog_steps, 1); float start = even(px, P.o2.z); seen = 0;
		for (uint i = 0; i < n; ++i)
		{
			float u = (i + start) / n, t = k * way < 1e-3 ? u * way : -log(1 - u * whole) / k;
			float out_ = smoothstep(0.5, 1, t / P.fog_range);      // no wall where the rays end
			seen += out_ >= 1 || trace_ray(e + v * t, to, 0.02, P.sun_range, 3, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, inst) < 0 ? 1 : out_;
		}
		seen /= n;
	}
	outp[px] = float4(seen.xxx, min(end, 60000));
}
#endif
#ifdef SHADE
// t0 = share in the sun
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.half_size)) return;
	float4 f = light[px]; float k = lerp(1, saturate(t0[px].r), P.fog_shadow); light[px] = P.debug_view == 10 ? float4(k.xxx, 1) : float4(f.rgb * k, f.a);
}
#endif
#ifdef SMOKE
// t1 = sums of depth, t2 = how much there is in all
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.half_size)) return;
	float4 c = light[px]; float all_ = t2[px].r; float3 to = sun(); float4 sc = c4(P.o1.y);
	if (!(all_ > 1e-4) || !(c.a > 0.002) || !(sc.w > 0) || !any(sc.rgb > 0) || dot(to, to) < 0.5) return;
	float wide, d = smoke_depth(t1[px], all_, wide); float3 v = ray_dir((full(px) + 0.5) / P.size), e = eye(); to = normalize(to); if (!(d < 1)) return;
	// what outshines anything the sun could light is fire, not smoke: it keeps its light
	float hot = smoothstep(1.2, 3, lum(c.rgb) / c.a / max(lum(rec2020(sc.rgb * sc.w)) / PI + lum(sky_light(e, float3(0, 1, 0))), 1e-4)); if (hot >= 1) return;
	uint s = px.x * 3163 + px.y * 6841 + P.o2.z * 21893; pcg(s); s ^= px.y << 16; pcg(s); float start = even(px, P.o2.z), seen = 0; uint inst;
	for (uint i = 0; i < 4; ++i)
	{
		float at = max(d * (1 + min(wide, 0.5) * ((i + start) * 0.5 - 1)), 0); seen += trace_ray(e + v * at, to, 0.02, P.sun_range, 1, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, inst) < 0;
	}
	light[px] = float4(c.rgb * lerp(1, seen / 4, P.smoke_shadow * (1 - hot)), c.a);
}
#endif
#ifdef CARRY
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	bool kept = id.x >= GLOW_KEPT * 256; uint o = GLOW_AT + id.x * 32; float4 a = asfloat(store.Load4(o)); uint4 b = store.Load4(o + 16); glow_t l = glow_of(a, b); if (lum(l.c) <= 0) return; if (any(moved_now())) { l.pos += moved_now(); store.Store3(o, asuint(l.pos)); }
	float4 q = mulc(P.o1.w, float4(l.pos, 1)); float2 n = abs(q.xy) / max(q.w, 1e-4), wide = 2.0 * glow_cell() / P.size; uint age = P.o2.z - b.w;
	if (kept)      // in view again: found anew
	{
		if ((q.w > 0.05 && all(n < 1)) || age > (uint)P.glow_keep || distance(l.pos, eye()) > 1000) { store.Store4(o, 0); store.Store4(o + 16, 0); } return;
	}
	// the part of it that the camera has just turned away from moves over, so a slow turn and a fast one keep the same light
	if (age > 2) return; float2 part = saturate((n + wide * 0.5 - 1) / wide); float gone = q.w > 0.05 ? max(part.x, part.y) : 1; if (gone <= 0) return;
	o = glow_slot(l.pos, l.side); glow_t h = glow_of(asfloat(store.Load4(o)), store.Load4(o + 16)); uint when = b.w;
	glow_put(o, l.pos, min(h.c + l.c * gone, l.c), l.side, 0); store.Store(o + 28, when);
}
#endif
#ifdef CELLS_
// t0 = places, t1 = the picture before any effect, t2 = with them, t3 = the smoke's sums of depth
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint row = id.y, at = GLOW_AT + (row * 256 + id.x) * 32; if (id.x >= 256 || row >= GLOW_KEPT) return;
	uint size = glow_cell(); uint2 p0 = id.xy * size; if (any(p0 >= P.size)) { store.Store4(at, 0); store.Store4(at + 16, 0); return; }
	float mean = asfloat(store.Load(GLOW + 12)); float3 sum = 0; float l0 = 0, n = 0;
	for (uint i = 0; i < 64; ++i)
	{
		uint2 q = p0 + (uint2(i & 7, i >> 3) * 2 + 1) * size / 16; if (any(q >= P.size)) continue;
		float3 a = t1[q].rgb, b = t2[q].rgb, d = max(b - a, 0); if (bad(d)) continue;
		n += 1; l0 += lum(a); sum += d;
	}
	n = max(n, 1); sum /= n; l0 /= n; float l = lum(sum); float4 sc = c4(P.o1.y); mean = max(mean, lum(max(rec2020(sc.rgb * sc.w), 0)) * 0.01);      // in the dark of space a faint sprite isn't a fire
	{ float3 v = normalize(ray_dir((min(p0 + size / 2, P.size - 1) + 0.5) / P.size)), to = sun(); if (any(sc.rgb > 0) && dot(to, to) > 0.5) sum *= 1 - smoothstep(0.9, 0.97, dot(v, normalize(to))); }      // the sun's own glare is no lamp in front of you
	sum *= mean > 0 ? smoothstep(0.5, 2, l / mean) : 0;
	float3 pos = 0; float side = 0;
	if (lum(sum) > 0)
	{
		uint2 c = min(p0 + size / 2, P.size - 1); float3 v = ray_dir((c + 0.5) / P.size), e = eye(); float d = 1;
		if (P.step)
		{
			// the middle of the smoke and fire here: mean of their depth, from the sums
			float4 m = 0; for (uint k = 0; k < 16; ++k) m += t3[min((p0 + (uint2(k & 3, k >> 2) * 2 + 1) * size / 8) / 2, P.half_size - 1)];
			if (m.x < -1e-4 && m.y > 0) { float z = saturate(m.y / -m.x), nn = c4(P.o0.w).x, f = c4(P.o0.w).y; d = nn / (z * (f - nn) + nn); }
		}
		if (d >= 1) for (int r = 0; r <= 2 && d >= 1; ++r) for (int k = 0; k < (r ? 8 : 1); ++k)      // sparks, beams, flames of engines: just before what lies behind or beside them
		{
			int2 q = (int2)c + int2(round(float2(cos(k * 0.785), sin(k * 0.785)) * r * size)); if (any(q < 0) || any(q >= (int2)P.size)) continue;
			float4 g = t0[q]; if (g.w < 1e20) d = min(d, max(distance(g.xyz, e) * 0.97 - 0.1, 0.1) / length(v));
		}
		if (d < 1) { pos = e + v * d; side = length(ray_dir(float2((c.x + 0.5 + size) / P.size.x, (c.y + 0.5) / P.size.y)) - v) * d; }
	}
	if (!(side > 0)) sum = 0;
	glow_put(at, pos, min(sum, most_light() * 10), min(side, 200), l0);
}
#endif
#ifdef ROWS
[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	float run = 0, l = 0; for (uint i = 0; i < 256; ++i) { uint o = GLOW_AT + (id.x * 256 + i) * 32; uint4 b = store.Load4(o + 16); if (b.x | b.y) { glow_t g = glow_of(0, b); run += lum(g.c) * g.side * g.side; } l += asfloat(b.z); store.Store(o + 12, asuint(run)); }
	store.Store(GLOW + 64 + id.x * 8, asuint(run)); store.Store(GLOW + 68 + id.x * 8, asuint(l));
}
#endif
#ifdef SUM
[numthreads(1, 1, 1)]
void main()
{
	float run = 0, l = 0; for (uint r = 0; r < GLOW_NEXT; ++r) { uint2 v = store.Load2(GLOW + 64 + r * 8); run += asfloat(v.x); if (r < GLOW_KEPT) l += asfloat(v.y); store.Store(GLOW + 64 + r * 8, asuint(run)); }
	uint2 cells = (P.size + glow_cell() - 1) / glow_cell(); store.Store4(GLOW, uint4(asuint(run), 0, 0, asuint(l / (cells.x * cells.y))));
}
#endif
