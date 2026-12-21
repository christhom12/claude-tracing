// The game keeps its numbers small: every 2 km or so it puts the middle of the world back where the camera is, and everything gets new places.
// Its own last view-projection is already told in the new places, so the eye it belongs to says by how much the world moved.
#include "common.hlsli"
[[vk::binding(23, 0)]] RWByteAddressBuffer cam_old;
[numthreads(1, 1, 1)]
void main()
{
	float4 a = c4(P.o1.z), b = c4(P.o1.z + 16), c = c4(P.o1.z + 32), t = c4(P.o1.z + 48);      // the eye is where x, y and w are all 0
	float3 x = float3(a.x, b.x, c.x), y = float3(a.y, b.y, c.y), w = float3(a.w, b.w, c.w); float d = dot(x, cross(y, w));
	float3 was = -(t.x * cross(y, w) + t.y * cross(w, x) + t.w * cross(x, y)) / d, now = eye(), old = asfloat(cam_old.Load3(P.o0.z)), s = was - old;
	if (!(abs(d) > 1e-12) || !all(isfinite(s)) || !any(old) || distance(now, old) < 300 || dot(s, s) < 300.0 * 300 || dot(s, s) > 1e10) s = 0;
	bool moved = any(s); float v = moved ? distance(now, was) : distance(now, old); v = min(v, 300); float fast = lerp(asfloat(cam.Load(MOVED + 32)), v, 0.05); if (!isfinite(fast)) fast = 0;
	float3 all_ = asfloat(cam.Load3(MOVED + 16)) + s; if (!all(isfinite(all_)) || dot(all_, all_) > 1e10) all_ = 0;
	// the faster you fly, the sooner the light store forgets: else places far behind would fill it
	cam.Store4(MOVED, uint4(asuint(s), asuint(clamp(1200 / max(fast, 1e-3), 60, 7200)))); cam.Store4(MOVED + 16, uint4(asuint(all_), 0));
	// a flash, a storm, an eclipse: how much of the old light still holds
	float4 l0 = asfloat(cam_old.Load4(P.o1.y)), l1 = c4(P.o1.y); float s0 = dot(max(l0.rgb, 0), 1) * max(l0.w, 0), s1 = dot(max(l1.rgb, 0), 1) * max(l1.w, 0), k = max(s0, s1) > 0 && isfinite(s0) ? min(s0, s1) / max(s0, s1) : 1;
	float3 d0 = asfloat(cam_old.Load3(P.o1.x)), d1 = c4(P.o1.x).xyz; if (any(d0) && any(d1)) k *= saturate(dot(normalize(d0), normalize(d1)) * 20 - 19); k = any(d0) ? k : 1;
	uint k0 = cam.Load(MOVED + 44); cam.Store2(MOVED + 40, asuint(float2(min(k, k0 ? asfloat(k0) : 1), max(k, 1e-6))));      // two frames long: the last picture still has the old light in it
	cam.Store4(MOVED + 48, uint4(asuint(any(old) ? old + s : now), 0));
	cam.Store2(MOVED + 32, uint2(asuint(fast), moved ? 0 : min(cam.Load(MOVED + 36) + 1, 1000))); cam.Store4(MOVED + 64 + (P.step & 63) * 16, uint4(asuint(s), 0));
}
