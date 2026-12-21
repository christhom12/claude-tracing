// The game's lamps, the way its own lighting pass reads them (ps 0xA2708259 in 7.16): 32 bytes of place, aim and kind, 16 of colour.
#include "common.hlsli"
[[vk::binding(21, 0)]] RWByteAddressBuffer lamps;
[[vk::binding(22, 0)]] RWByteAddressBuffer lampcol;
struct lamp_t { float3 pos; float radius; float3 aim; float cone; uint falloff, groups; };
lamp_t lamp_of(uint i)
{
	float4 a = asfloat(lamps.Load4(i * 32)); uint4 b = lamps.Load4(i * 32 + 16); lamp_t l;
	l.pos = a.xyz; l.radius = a.w; l.aim = float3(f16tof32(b.x & 0xFFFF), f16tof32(b.x >> 16), f16tof32(b.y & 0xFFFF));
	l.cone = b.w >> 13 & 1 ? (b.w & 8191) * 0.000122085 : -2; l.falloff = b.w >> 14 & 3; l.groups = b.w >> 24; return l;
}
float3 rec2020(float3 c) { return float3(dot(c, float3(0.613195, 0.339515, 0.0473682)), dot(c, float3(0.070205, 0.916333, 0.0134492)), dot(c, float3(0.0206189, 0.109567, 0.869606))); }
float3 lamp_colour(uint i) { float4 c = asfloat(lampcol.Load4(i * 16)); return max(0, rec2020(c.rgb * c.w)); }
// How much air there is at a place: above a planet's air there is none. The game's own fog fades by the same heights
float air_at(float3 p)
{
	if (!P.o4.x) return 1; float4 c = c4(P.o4.x); if (!(c.w > 1) || !all(isfinite(c))) return 0;      // no planet anywhere near: open space
	float alt = distance(p, c.xyz) - c.w; float4 f = P.o4.z ? c4(P.o4.z) : 0;
	return f.y > 1 && f.x + f.y > 50 && all(isfinite(f)) ? 1 - saturate((alt - f.x) / f.y) : 1 - saturate(alt / (c.w * 0.08));
}
// how much of it arrives at a place, nothing in the way; to = from there to the lamp
float lamp_at(lamp_t l, float3 to)
{
	float d2 = dot(to, to); if (!(l.radius > 0) || d2 >= l.radius * l.radius) return 0;
	float q = d2 / (l.radius * l.radius); q *= q; q *= q; q = 1 - q * q;
	float r = rsqrt(d2 + 0.001), f = l.falloff == 0 ? 1 : l.falloff == 1 ? r : l.falloff == 2 ? r * sqrt(r) : r * r;
	return f * q * q * (l.cone <= -2 ? 1 : saturate((dot(l.aim, -normalize(to)) - l.cone) * 5));
}
// the brightest a lit surface may reasonably be: the mirror image of the sun on a white hull isn't light that the hull scatters
float most_light() { float4 s = c4(P.o1.y); float e = dot(max(rec2020(s.rgb * s.w), 0), float3(0.2627, 0.678, 0.0593)); return min(P.gi_clamp, max(e * 0.7, 3)); }
// The lamp's own housing doesn't count: the last bit of the way is left out. Your own body doesn't stand in the light you carry.
float lamp_seen(lamp_t l, float3 o, inout uint s)
{
	float z = rnd(s) * 2 - 1, a = rnd(s) * 6.2831853, r = sqrt(1 - z * z); float3 to = l.pos + float3(r * cos(a), r * sin(a), z) * P.lamp_size - o;
	// close to the eye: the torch, the multitool, the suit, the exocraft's or the ship's lights. What carries them doesn't block them
	bool carried = distance(l.pos, eye()) < max(P.lamp_carry, 2.5); float d = length(to), room = min(carried ? max(P.lamp_clear, P.lamp_carry_clear) : P.lamp_clear, d * 0.5); uint inst;
	return trace_ray(o, to / d, 0, d - room, carried ? 1 : 3, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, inst) < 0;
}
