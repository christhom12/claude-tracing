// For tests/test_aces.cpp only. w of each input says what to do with it:
// 0 = ACES output transform of rgb (scene light), 1 = PQ encode of rgb (nits), 2 = PQ decode of rgb.
#include "common.hlsli"
#include "aces.hlsli"

StructuredBuffer<float4> tin : register(t0);
RWStructuredBuffer<float4> tout : register(u0);

[numthreads(64, 1, 1)]
void main(uint i : SV_DispatchThreadID)
{
	float4 v = tin[i];
	float3 r = v.w == 0 ? aces_output_nits2020(v.rgb) : v.w == 1 ? pq_encode(v.rgb) : pq_decode(v.rgb);
	tout[i] = float4(r, 0);
}
