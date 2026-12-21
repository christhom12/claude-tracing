// Bends characters and creatures into this frame's pose with the game's own bone rows, so they cast shadows as they stand.
#include "common.hlsli"
[[vk::binding(18, 0)]] RWByteAddressBuffer mats;
[[vk::binding(20, 0)]] RWByteAddressBuffer rows;
struct push { uint2 src, joints, weights, dst; uint n, stride, jstride, wstride, jfmt, wfmt, pfmt, draw; };
[[vk::push_constant]] push C;
float4 fetch(uint64_t a, uint fmt)     // 0 RGBA16F, 1 RGBA32F, 2 four bytes as whole numbers, 3 four bytes 0..1, 4 RGB32F, 5 four 16-bit whole numbers, 6 four 16-bit 0..1
{
	if (fmt == 1) return vk::RawBufferLoad<float4>(a);
	if (fmt == 4) return float4(vk::RawBufferLoad<float3>(a), 1);
	if (fmt == 2 || fmt == 3) { uint v = vk::RawBufferLoad<uint>(a); float4 f = float4(v & 255, v >> 8 & 255, v >> 16 & 255, v >> 24); return fmt == 3 ? f / 255 : f; }
	uint2 v = vk::RawBufferLoad<uint2>(a); uint4 u = uint4(v.x & 0xFFFF, v.x >> 16, v.y & 0xFFFF, v.y >> 16);
	return fmt == 0 ? f16tof32(u) : fmt == 5 ? float4(u) : float4(u) / 65535;
}
[numthreads(64, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint i = id.x; if (i >= C.n) return;
	float4 p = float4(fetch(u64(C.src) + i * C.stride, C.pfmt).xyz, 1);
	float4 w = fetch(u64(C.weights) + i * C.wstride, C.wfmt); int4 j = abs(int4(fetch(u64(C.joints) + i * C.jstride, C.jfmt)));
	uint first = mats.Load(C.draw * 96 + 80);
	float3 r = 0;
	for (uint k = 0; k < 4; ++k)
	{
		if (k && w[k] <= 0.001) continue;
		uint a = (first + j[k] * 3) * 16;
		r += w[k] * float3(dot(asfloat(rows.Load4(a)), p), dot(asfloat(rows.Load4(a + 16)), p), dot(asfloat(rows.Load4(a + 32)), p));
	}
	vk::RawBufferStore<float3>(u64(C.dst) + i * 12, r);
}
