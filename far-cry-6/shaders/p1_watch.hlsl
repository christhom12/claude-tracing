// FC6 RTGI: a few numbers about what went into the upscaler and what came out, from 160x96 places of the picture (src/watch.hpp).
cbuffer watch_cb : register(b0) { uint2 g_size; };
Texture2D<float4> g_in : register(t0);
Texture2D<float4> g_out : register(t1);
Texture2D<float2> g_mv : register(t2);
Texture2D<float> g_uncovered : register(t3);
RWByteAddressBuffer g_sum : register(u0);
groupshared float4 gs_a[64], gs_b[64];
float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float2 grain(Texture2D<float4> t, int2 p)   // x: how much a pixel differs from the four around it, 0..1; y: stops
{
	const float c = lum(t.Load(int3(p, 0)).rgb), a = lum(t.Load(int3(p + int2(1, 0), 0)).rgb + t.Load(int3(p - int2(1, 0), 0)).rgb + t.Load(int3(p + int2(0, 1), 0)).rgb + t.Load(int3(p - int2(0, 1), 0)).rgb) / 4;
	const bool ok = c >= 0 && a >= 0 && c < 65000 && a < 65000;
	return ok ? float2(min(abs(c - a) / max(a, 1e-6), 1), clamp(log2(max(a, 1e-9)) + 24, 0, 48)) : float2(1, 0);
}
[numthreads(8, 8, 1)]
void watch(uint3 id : SV_DispatchThreadID, uint i : SV_GroupIndex)
{
	const int2 p = clamp(int2((float2(id.xy) + 0.5) / float2(160, 96) * g_size), 1, int2(g_size) - 2);
	const float2 a = grain(g_in, p), b = grain(g_out, p), m = g_mv.Load(int3(p, 0));
	gs_a[i] = float4(a.x, b.x, a.y, b.y);
	gs_b[i] = float4(g_uncovered.Load(int3(p, 0)) > 0.5 ? 1 : 0, min(length(m), 64), a.y <= 0 || b.y <= 0 ? 1 : 0, 0);
	GroupMemoryBarrierWithGroupSync();
	if (i) return;
	float4 s = 0, t = 0; [loop] for (uint k = 0; k < 64; ++k) { s += gs_a[k]; t += gs_b[k]; }
	g_sum.InterlockedAdd(0, (uint)(s.x * 4096)); g_sum.InterlockedAdd(4, (uint)(s.y * 4096));
	g_sum.InterlockedAdd(8, (uint)(s.z * 1024)); g_sum.InterlockedAdd(12, (uint)(s.w * 1024));
	g_sum.InterlockedAdd(16, (uint)t.x); g_sum.InterlockedAdd(20, (uint)(t.y * 1024)); g_sum.InterlockedAdd(24, (uint)t.z);
}
