// FC6 RTGI: the passes around NVIDIA's RELAX / REBLUR denoisers (NRD), used when the upscaler isn't Ray
// Reconstruction (RR denoises the GI by itself), and for ambient occlusion with any of them.
//   nrd_prep   our guides + GI -> NRD's inputs: view-space Z, packed normal + roughness, radiance + hit distance
//              (or the occlusion's hit distance)
// Only the GI's irradiance is denoised (no albedo in it), so texture detail is never filtered. p1_light.hlsl puts
// the results into the image.
#include "NRD.hlsli"

cbuffer NrdConstants : register(b0)
{
	row_major float4x4 g_inv_proj;
	uint g_mode;             // 1 RELAX, 2 REBLUR, 3 REBLUR for occlusion
	float g_range;           // NRD's denoising range; the sky is put beyond it
	uint2 g_size;
	float4 g_hd;             // REBLUR's hit distance parameters A, B, C
};
Texture2D<float> g_depth : register(t0);      // nrd_prep: reversed Z
Texture2D<float4> g_tex : register(t1);       // nrd_prep: world normal, roughness
Texture2D<float2> g_mv : register(t2);        // nrd_prep: motion
RWTexture2D<float4> g_gi : register(u0);      // nrd_prep: GI + hit distance, or .r = occlusion
RWTexture2D<float> g_viewz : register(u1);
RWTexture2D<float4> g_nr : register(u2);
RWTexture2D<float4> g_io : register(u3);      // nrd_prep: radiance + hit distance out
RWTexture2D<float2> g_mv_copy : register(u4); // REBLUR changes its motion input, the upscaler needs ours as it is

[numthreads(8, 8, 1)]
void nrd_prep(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (any(id.xy >= g_size)) return;
	g_mv_copy[px] = g_mv.Load(int3(px, 0));
	const float d = g_depth.Load(int3(px, 0));
	if (d <= 0)
	{
		g_viewz[px] = g_range * 10;
		g_nr[px] = NRD_FrontEnd_PackNormalAndRoughness(float3(0, 0, 1), 1, 0);
		g_io[px] = g_mode == 3 ? 1 : 0;
		return;
	}
	const float2 ndc = float2((px.x + 0.5) / g_size.x * 2 - 1, 1 - (px.y + 0.5) / g_size.y * 2);
	const float4 v = mul(g_inv_proj, float4(ndc, d, 1));
	const float z = v.z / v.w;
	const float4 n = g_tex.Load(int3(px, 0));
	const float4 gi = g_gi[px];
	g_viewz[px] = z;
	g_nr[px] = NRD_FrontEnd_PackNormalAndRoughness(n.xyz, n.w, 0);
	g_io[px] = g_mode == 3 ? gi.rrrr : g_mode == 2 ? REBLUR_FrontEnd_PackRadianceAndNormHitDist(gi.rgb, REBLUR_FrontEnd_GetNormHitDist(gi.a, z, g_hd.xyz, 1), true)
		: RELAX_FrontEnd_PackRadianceAndHitDist(gi.rgb, gi.a, true);
}

