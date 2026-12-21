// Turns the list of objects into the instances the scene structure is built from. The matrices of objects drawn this frame come from the
// game's own constants, copied on the graphics card a moment before: nothing waits for the processor.
#include "common.hlsli"
[[vk::binding(18, 0)]] RWByteAddressBuffer mats;      // 96 bytes per draw: world matrix, material flags, first skin row
[[vk::binding(19, 0)]] RWByteAddressBuffer vkinst;    // VkAccelerationStructureInstanceKHR
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint i = id.x;
	if (i >= P.o2.w) return;
	uint b = i * 128, draw = recs.Load(b + 48), alpha = 0;
	uint pl = recs.Load(b + 120);
	if (pl)      // a planet or moon: 1-6 the game's list of them, 7 the one you are at. For rays only while you are above its air
	{
		float4 c = pl == 7 ? c4(P.o4.x) : P.o4.y ? c4(P.o4.y + (pl - 1) * 16) : 0; bool on = P.o4.x && c.w > 1 && all(isfinite(c));
		if (on && pl == 7 && P.o4.y) for (uint k = 0; k < 6; ++k) { float4 q = c4(P.o4.y + k * 16); if (q.w > 0 && distance(q.xyz, c.xyz) < 1 + c.w * 0.001) on = false; }      // listed already
		on = on && distance(eye(), c.xyz) - c.w > max(c.w * 0.08, 1500);
		float r = on ? c.w * 0.998 : 1; float4 p0 = float4(r, 0, 0, c.x), p1 = float4(0, r, 0, c.y), p2 = float4(0, 0, r, c.z); if (!on) { p0 = float4(1, 0, 0, 0); p1 = float4(0, 1, 0, 0); p2 = float4(0, 0, 1, 0); }
		recs.Store4(b, asuint(p0)); recs.Store4(b + 16, asuint(p1)); recs.Store4(b + 32, asuint(p2)); recs.Store(b + 96, 0);
		uint o = i * 64; vkinst.Store4(o, asuint(p0)); vkinst.Store4(o + 16, asuint(p1)); vkinst.Store4(o + 32, asuint(p2));
		vkinst.Store4(o + 48, uint4(i | (on ? 7u : 0u) << 24, 5u << 24, recs.Load2(b + 56))); if (on) stats.InterlockedAdd(32, 1);
		return;
	}
	float4 r0, r1, r2;
	if (draw != 0xFFFFFFFF)
	{
		uint m = draw * 96;
		float4 x = asfloat(mats.Load4(m)), y = asfloat(mats.Load4(m + 16)), z = asfloat(mats.Load4(m + 32)), t = asfloat(mats.Load4(m + 48));
		r0 = float4(x.x, y.x, z.x, t.x); r1 = float4(x.y, y.y, z.y, t.y); r2 = float4(x.z, y.z, z.z, t.z);
		recs.Store4(b, asuint(r0)); recs.Store4(b + 16, asuint(r1)); recs.Store4(b + 32, asuint(r2));
		uint f = mats.Load(m + 68);
		if ((f & 5) == 5) { alpha = 1; recs.Store(b + 92, asuint(f & 16 ? 0.35 : 0.0001)); }
		recs.Store(b + 96, alpha);
	}
	else
	{
		r0 = asfloat(recs.Load4(b)); r1 = asfloat(recs.Load4(b + 16)); r2 = asfloat(recs.Load4(b + 32)); alpha = recs.Load(b + 96);
		// the processor knows its place as of a few frames ago
		float3 s = 0; for (uint f = P.known + 1; f != P.step + 1 && P.step - f < 63; ++f) s += c4(MOVED + 64 + (f & 63) * 16).xyz; if (any(s)) { r0.w += s.x; r1.w += s.y; r2.w += s.z; recs.Store(b + 12, asuint(r0.w)); recs.Store(b + 28, asuint(r1.w)); recs.Store(b + 44, asuint(r2.w)); }
	}
	uint4 w = recs.Load4(b + 48);                     // draw, mask, address of the mesh's structure
	bool sane = all(isfinite(r0)) && all(isfinite(r1)) && all(isfinite(r2)) && any(r0.xyz != 0);
	if (w.y == 2 && sane)
	{
		// a character from the game's other passes: only if it isn't in the picture already (the same place), and only once
		uint2 ib = recs.Load2(b + 64); float3 at = float3(r0.w, r1.w, r2.w);
		for (uint k = 0; k < P.o2.z && sane; ++k)
		{
			uint4 q = recs.Load4(k * 128 + 48); if (k == i || q.x == 0xFFFFFFFF || !(recs.Load(k * 128 + 84) & 4)) continue;
			bool other = q.y == 2; if (other && (k > i || any(recs.Load2(k * 128 + 64) != ib))) continue;
			if (distance(asfloat(mats.Load3(q.x * 96 + 48)), at) < 0.02) sane = false;
		}
		if (sane) stats.InterlockedAdd(20, 1);
	}
	bool small = sane && w.y != 2 && tiny(recs.Load(b + 100), r0, r1, r2, eye(), draw != 0xFFFFFFFF ? P.lod_drop * 0.5 : P.lod_drop);
	if (small) { uint d; stats.InterlockedAdd(28, 1, d); sane = false; w.zw = 0; }      // no structure: it costs nothing to rays
	uint o = i * 64;
	vkinst.Store4(o, asuint(r0)); vkinst.Store4(o + 16, asuint(r1)); vkinst.Store4(o + 32, asuint(r2));
	// both sides; not opaque or opaque. A structure with a micromap (recs +124: made for the limit 1 0.0001, 2 0.35) uses it only for that limit
	uint om = recs.Load(b + 124), cut = asfloat(recs.Load(b + 92)) > 0.1 ? 2u : 1u;
	uint flags = 1u | (alpha && recs.Load(b + 80) < 4096 ? (om == cut ? 0u : om ? 8u | 0x20u : 8u) : om ? 4u | 0x20u : 4u);
	vkinst.Store4(o + 48, uint4(i | (sane ? w.y : 0) << 24, flags << 24, w.zw));
}
