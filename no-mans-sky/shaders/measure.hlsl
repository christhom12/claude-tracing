// How large a mesh is: the corners of the box around it, kept behind the records (bounds_at in common.hlsli). Run once when the mesh is loaded.
#include "common.hlsli"
struct push { uint2 at, list; uint n, stride, form, slot; };      // n: indices; form: 1 whole floats, 2 / 4: 16 / 32 bits per index, neither: in order
[[vk::push_constant]] push C;
uint up(float f) { uint u = asuint(f); return u >> 31 ? ~u : u | 0x80000000u; }      // the same order as the numbers
[numthreads(64, 1, 1)]
void main(uint3 g : SV_GroupID, uint gi : SV_GroupIndex)
{
	uint o = BOUNDS + C.slot * 32, d; float3 lo = 1e30, hi = -1e30;
	for (uint i = g.x * 64 + gi; i < C.n; i += 4096 * 64)
	{
		uint64_t at = u64(C.at) + (uint64_t)idx(u64(C.list), C.form & 2 ? 1 : C.form & 4 ? 0 : 8, i) * C.stride; float3 p;
		if (C.form & 1) p = vk::RawBufferLoad<float3>(at); else { uint2 h = vk::RawBufferLoad<uint2>(at, 4); p = float3(f16tof32(h.x & 0xFFFF), f16tof32(h.x >> 16), f16tof32(h.y & 0xFFFF)); }
		if (all(isfinite(p))) { lo = min(lo, p); hi = max(hi, p); }
	}
	lo = WaveActiveMin(lo); hi = WaveActiveMax(hi); if (!WaveIsFirstLane() || lo.x > hi.x) return;
	for (uint k = 0; k < 3; ++k) { recs.InterlockedMax(o + k * 4, ~up(lo[k]), d); recs.InterlockedMax(o + 12 + k * 4, up(hi[k]), d); }
}
