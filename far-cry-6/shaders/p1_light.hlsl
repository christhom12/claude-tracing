// FC6 RTGI: puts the ray-traced diffuse light into the upscaler's colour input, after rr_prep (which wrote FC6's
// image without it and kept the weights):
//   colour = FC6's image x occlusion + (albedo x strength x fade) x GI
// Occlusion only belongs on indirect light, and FC6's image has direct and indirect light mixed. The traced GI tells
// how much indirect light a surface gets: in sunlight that is a small part of the pixel, so it is barely darkened;
// in shade it is most of it. With GI off there is nothing to tell by, and the whole pixel is darkened.
#include "NRD.hlsli"

cbuffer LightConstants : register(b0)
{
	uint2 g_size;
	uint g_mode;          // the GI comes from: 0 the GI pass itself, 1 RELAX, 2 REBLUR, 3 no GI
	uint g_has_ao;
	float g_ao_strength;
	float g_gi_strength;
};
Texture2D<float4> g_weight : register(t0);
RWTexture2D<float4> g_gi : register(u0);
RWTexture2D<float> g_ao : register(u1);
RWTexture2D<float4> g_color : register(u2);

float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

[numthreads(8, 8, 1)]
void light_apply(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (any(id.xy >= g_size)) return;
	const float4 w = g_weight.Load(int3(px, 0));
	if (!any(w > 0)) return;
	float3 add = 0;
	if (g_mode != 3)
	{
		const float4 o = g_gi[px];
		const float3 r = g_mode == 2 ? REBLUR_BackEnd_UnpackRadianceAndNormHitDist(o).rgb : g_mode == 1 ? RELAX_BackEnd_UnpackRadiance(o).rgb : o.rgb;
		add = w.rgb * max(r, 0);
		if (!all(add < 65000)) add = 0;   // NaN too
	}
	float4 c = g_color[px];
	if (g_has_ao)
	{
		// (2 x: FC6's own ambient light is part of it too)
		const float part = g_mode == 3 ? 1 : saturate(2 * lum(add) / max(g_gi_strength, 1e-3) / max(lum(c.rgb), 1e-6));
		c.rgb *= 1 - saturate((1 - saturate(g_ao[px])) * g_ao_strength * w.a * part);
	}
	g_color[px] = float4(c.rgb + add, c.a);
}
