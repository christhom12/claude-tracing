// Full-screen passes at the end of the frame.
//   ps_blit:       copies a picture of another format into the HDR back buffer (the game's own copies to it)
//   ps_sdr_to_hdr: the game's SDR picture, shown at paper white in the HDR signal (until the game's
//                  tonemap is replaced by ACES, which needs the recon of each game)
#include "common.hlsli"

cbuffer Present : register(b0)
{
	float paper_white;   // nits of SDR white
	float peak;          // nits
	uint out_mode;       // 0 HDR10 (PQ, Rec.2020), 1 scRGB (linear Rec.709, 1.0 = 80 nits)
	uint in_linear;      // the game wrote linear light (through an sRGB view)
	uint in_gamma;       // 0 sRGB curve, 1 gamma 2.2
	float3 pad;
};

Texture2D<float4> src : register(t0);
SamplerState samp : register(s0);

struct V { float4 pos : SV_Position; float2 uv : TEXCOORD0; };

V vs_main(uint id : SV_VertexID)
{
	V o;
	o.uv = float2((id << 1) & 2, id & 2);
	o.pos = float4(o.uv * float2(2, -2) + float2(-1, 1), 0, 1);
	return o;
}

float4 ps_blit(V i) : SV_Target
{
	return src.Sample(samp, i.uv);
}

float4 ps_sdr_to_hdr(V i) : SV_Target
{
	float4 c = src.Load(int3(i.pos.xy, 0));
	float3 lin = in_linear ? max(c.rgb, 0) : (in_gamma ? pow(saturate(c.rgb), 2.2) : srgb_to_linear(saturate(c.rgb)));
	float3 nits = lin * paper_white;
	if (out_mode == 1)
		return float4(nits / 80.0, 1);
	return float4(pq_encode(min(mul(REC709_2_REC2020, nits), peak)), 1);
}
