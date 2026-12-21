// Plants, rocks and other things the game draws in crowds: it picks them on the card (which ones, where, how detailed), so only the card knows them.
//   ADD:  walks the game's own lists of the last frame and notes every thing it finds in a table
//   EMIT: turns the table into instances. What the game no longer draws stays, as long as its place in the game's data is unchanged
#include "common.hlsli"
[[vk::binding(19, 0)]] RWByteAddressBuffer vkinst;
[[vk::binding(21, 0)]] RWByteAddressBuffer indirection;    // the game's: which thing is the n-th instance
[[vk::binding(22, 0)]] RWByteAddressBuffer things;         // the game's: 176 bytes per thing, its matrix first
[[vk::binding(23, 0)]] RWByteAddressBuffer table;          // key, when last drawn, where
[[vk::binding(24, 0)]] RWByteAddressBuffer newest;         // per thing: when last drawn in any form
[[vk::binding(25, 0)]] RWByteAddressBuffer jobs;           // 4096 words: record of each mesh; then per draw: arguments, list, mesh, main view
[[vk::binding(26, 0)]] RWByteAddressBuffer args;           // the game's indirect arguments
struct push { uint n_jobs, frame, base, cap; uint keep, hidden; float range; uint o_vp; uint o_eye, o_offset, things_at, drop; };
[[vk::push_constant]] push C;
static const uint TABLE = 262144, ROW = 64;      // a row: key, when last drawn, what its place in the game's data looked like, free; then where it stands, 3 x 4 numbers

uint place(uint thing) { uint3 p = things.Load3(C.things_at + thing * 176 + 64); uint h = p.x * 73856093u ^ p.y * 19349663u ^ p.z * 83492791u; return h ^ h >> 15 | 1; }
void count(uint at) { uint d; stats.InterlockedAdd(at, 1, d); }

[numthreads(64, 1, 1)]
void main(uint3 g : SV_GroupID, uint gi : SV_GroupIndex)
{
#ifdef ADD
	uint n_jobs = C.n_jobs, frame = C.frame; if (n_jobs == ~0u) { frame = jobs.Load(0); n_jobs = jobs.Load(4); }      // inside the game's list: what the processor wrote just before sending it
	if (g.x >= n_jobs) return;
	uint4 j = jobs.Load4(16384 + g.x * 16); uint n = min(args.Load(j.x + 4), 65536), first = args.Load(j.x + 16), stamp = frame * 2 + j.w;
	if (g.y == 0 && gi == 0 && n) { uint d; stats.InterlockedAdd(36, 1, d); stats.InterlockedAdd(40, n, d); }
	// The whole matrix is taken now, with the offset the plants' own shader uses: a frame later the game may have moved its data
	float3 off = cam.Load(CROWD_OFF + 12) ? c4(CROWD_OFF).xyz : c4(C.o_offset).xyz;
	for (uint k = g.y * 64 + gi; k < n; k += 1024)
	{
		uint thing = indirection.Load(j.y + (first + k) * 4) >> 12, key = thing << 12 | j.z, dummy, old;
		uint h = key * 2654435761u; h = (h ^ h >> 15) & (TABLE - 1);
		uint o = C.things_at + thing * 176; float4 c0 = asfloat(things.Load4(o)), c1 = asfloat(things.Load4(o + 16)), c2 = asfloat(things.Load4(o + 32)); float3 p = asfloat(things.Load3(o + 64)) + off;
		if (!all(isfinite(p))) continue;
		float3 y = c1.xyz + c0.xyz * c0.w + c2.xyz * c1.w;       // leaning with the wind, as in the game's shader
		newest.InterlockedMax(thing * 4, stamp, dummy); bool in_ = false;
		for (uint t = 0; t < 24 && !in_; ++t)
		{
			uint at = ((h + t) & (TABLE - 1)) * ROW; table.InterlockedCompareExchange(at, 0, key, old);
			if (old && old != key) continue;
			table.InterlockedMax(at + 4, stamp, dummy); table.Store(at + 8, place(thing)); in_ = true;
			table.Store4(at + 16, asuint(float4(c0.x, y.x, c2.x, p.x))); table.Store4(at + 32, asuint(float4(c0.y, y.y, c2.y, p.y))); table.Store4(at + 48, asuint(float4(c0.z, y.z, c2.z, p.z)));
		}
		if (!in_) count(44);
	}
#else
	uint at = (g.x * 64 + gi) * ROW; uint3 e = table.Load3(at);
	if (!e.x) return;
	uint thing = e.x >> 12, rec = jobs.Load((e.x & 4095) * 4), age = C.frame - (e.y >> 1);
	float4 t0_ = asfloat(table.Load4(at + 16)), t1_ = asfloat(table.Load4(at + 32)), t2_ = asfloat(table.Load4(at + 48));
	float3 s = moved_now(); if (any(s)) { t0_.w += s.x; t1_.w += s.y; t2_.w += s.z; table.Store(at + 28, asuint(t0_.w)); table.Store(at + 44, asuint(t1_.w)); table.Store(at + 60, asuint(t2_.w)); }
	if (age > 1)      // no longer drawn: does its place in the game's data still hold the same thing?
	{
		uint at_ = place(thing);
		if (e.z != at_ && cam.Load(MOVED + 36) < 4) { e.z = at_; table.Store(at + 8, at_); }      // not another thing: the world moved
		if (e.z != at_) { count(48); table.Store4(at, 0); return; }
	}
	if (rec == 0xFFFFFFFF || age > C.keep || newest.Load(thing * 4) != e.y) { count(52); table.Store4(at, 0); return; }
	if (rec == 0xFFFFFFFE) return;                        // its mesh isn't ready yet
	float3 p = float3(t0_.w, t1_.w, t2_.w), to = p - c4(C.o_eye).xyz; if (dot(to, to) > C.range * C.range) { count(56); return; }
	if (age > C.hidden)
	{
		float4 q = mulc(C.o_vp, float4(p, 1)); if (q.w > 0.5 && all(abs(q.xy) < q.w * 0.85)) { table.Store4(at, 0); return; }      // in view and not drawn for long: gone
	}
	uint b = rec * 128; float4 l0 = asfloat(recs.Load4(b)), l1 = asfloat(recs.Load4(b + 16)), l2 = asfloat(recs.Load4(b + 32));
	float3x4 m; float4 rows_[3] = { t0_, t1_, t2_ };
	for (uint r = 0; r < 3; ++r) { m[r] = rows_[r].x * l0 + rows_[r].y * l1 + rows_[r].z * l2; m[r].w += p[r]; }
	if (!all(isfinite(m[0])) || !all(isfinite(m[1])) || !all(isfinite(m[2])) || !any(m[0].xyz)) return;
	if (tiny(recs.Load(b + 100), m[0], m[1], m[2], c4(C.o_eye).xyz, asfloat(C.drop))) { uint d; stats.InterlockedAdd(28, 1, d); return; }
	uint i; stats.InterlockedAdd(24, 1, i); if (i >= C.cap) return;
	uint v = (C.base + i) * 64; bool cut = recs.Load(b + 96) && recs.Load(b + 80) < 4096;
	vkinst.Store4(v, asuint(m[0])); vkinst.Store4(v + 16, asuint(m[1])); vkinst.Store4(v + 32, asuint(m[2]));
	uint om = recs.Load(b + 124), lim = asfloat(recs.Load(b + 92)) > 0.1 ? 2u : 1u;      // a micromap made for this limit (shaders/inst.hlsl)
	vkinst.Store4(v + 48, uint4(rec | 0xEFu << 24, (1u | (cut ? (om == lim ? 0u : om ? 8u | 0x20u : 8u) : om ? 4u | 0x20u : 4u)) << 24, recs.Load2(b + 56)));
#endif
}
