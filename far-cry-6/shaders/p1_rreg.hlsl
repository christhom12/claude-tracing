// FC6 RTGI: our guides -> the inputs of AMD FSR Ray Regeneration (src/rreg.hpp), as its manual describes them:
// signed linear depth (view space), motion = previous UV - this UV plus the change of linear depth, octahedral normal in
// [0, 1] + roughness + material 0, square root of the diffuse albedo.
cbuffer RregConstants : register(b0)
{
	row_major float4x4 g_inv_proj;
	float4 g_prev_z;        // this frame's view-space point . this = last frame's view-space z
	float4 g_prev_row;      // the same for a world-space offset; w = 1: g_entmv is valid
	uint2 g_size;
};
Texture2D<float> g_depth : register(t0);
Texture2D<float4> g_nr : register(t1);
Texture2D<float2> g_mv : register(t2);      // pixels
Texture2D<float4> g_albedo : register(t3);
RWTexture2D<float4> g_entmv : register(u0); // moving things: last frame's world position minus this one's, a = 1
RWTexture2D<float> g_lin : register(u1);
RWTexture2D<float4> g_mv3 : register(u2);
RWTexture2D<float4> g_nrm : register(u3);
RWTexture2D<float4> g_alb : register(u4);

[numthreads(8, 8, 1)]
void rreg_prep(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (any(id.xy >= g_size)) return;
	const float d = g_depth.Load(int3(px, 0));
	const float2 ndc = float2((px.x + 0.5) / g_size.x * 2 - 1, 1 - (px.y + 0.5) / g_size.y * 2);
	const float4 v = mul(g_inv_proj, float4(ndc, max(d, 1e-7), 1));
	const float3 pv = v.xyz / v.w;
	const float2 uv = g_mv.Load(int3(px, 0)) / g_size;
	if (d <= 0) { g_lin[px] = sign(pv.z) * 1e6; g_mv3[px] = float4(uv, 0, 0); g_nrm[px] = float4(0.5, 0.5, 1, 0); g_alb[px] = 1; return; }
	const float4 em = g_prev_row.w > 0 ? g_entmv[px] : 0;
	const float pz = dot(g_prev_z, float4(pv, 1)) + (em.a > 0.5 ? dot(g_prev_row.xyz, em.xyz) : 0);
	g_lin[px] = pv.z;
	g_mv3[px] = float4(uv, pz - pv.z, 0);
	const float4 n4 = g_nr.Load(int3(px, 0));
	float3 n = n4.xyz / max(abs(n4.x) + abs(n4.y) + abs(n4.z), 1e-6);
	if (n.z < 0) n.xy = (1 - abs(n.yx)) * float2(n.x >= 0 ? 1 : -1, n.y >= 0 ? 1 : -1);
	g_nrm[px] = float4(n.xy * 0.5 + 0.5, n4.w, 0);
	g_alb[px] = float4(sqrt(saturate(g_albedo.Load(int3(px, 0)).rgb)), 1);
}
