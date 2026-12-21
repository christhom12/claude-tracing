// FC6 RTGI: around NVIDIA's neural rendering model (src/nr.hpp). The model wants a display-like picture; FC6's is linear light.
//   nr_meter    how bright the picture is (geometric mean), smoothed over time: what the model sees stays well exposed, day and
//               night, and one bright frame (lightning) doesn't change it
//   nr_encode   picture -> what the model sees: exposed, highlights rolled off by one factor per pixel (no hue shift), sRGB
//   nr_compose  the model's answer against what it saw = a change of brightness and of colour, put on the untouched picture.
//               The linear picture itself never goes through the model, so HDR highlights keep their range.
//   nr_undo     takes the change out of last frame's picture again: our rays read their light from it, and an edited picture
//               would light the scene, be edited again, and so on
cbuffer C : register(b0)
{
	uint2 g_size;        // the picture
	uint2 g_model;       // what the model works at
	float g_strength, g_colour, g_most, g_white;   // how much of the change, of its colour; how much brighter at most; trim of the exposure
	uint g_view;         // 1 = show the change, 2 = show what the model sees, 4 = there is a particle mask
	float g_blend;       // nr_meter: how much of the new measurement
};
Texture2D<float4> g_in : register(t0);
Texture2D<float4> g_seen : register(t1);
Texture2D<float4> g_answer : register(t2);
Texture2D<float> g_mask : register(t3);
RWTexture2D<float4> g_out : register(u0);
RWByteAddressBuffer g_meter : register(u1);   // [0] exposure for the model, [4] 1 = valid
SamplerState g_lin : register(s0);

float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
float3 clean(float3 c) { return all(c == c) ? clamp(c, 0, 60000) : 0; }
float3 to_srgb(float3 c) { return select(c <= 0.0031308, c * 12.92, 1.055 * pow(max(c, 1e-6), 1 / 2.4) - 0.055); }
float3 to_lin(float3 c) { c = saturate(c); return select(c <= 0.04045, c / 12.92, pow((c + 0.055) / 1.055, 2.4)); }
float exposure() { return (g_meter.Load(4) ? asfloat(g_meter.Load(0)) : 1) * g_white; }

groupshared float gs[64];
[numthreads(64, 1, 1)]
void nr_meter(uint i : SV_GroupIndex)
{
	float s = 0;
	[loop] for (uint j = 0; j < 36; ++j) s += log2(clamp(lum(clean(g_in.Load(int3((float2(i, j) + 0.5) / float2(64, 36) * g_size, 0)).rgb)), 1e-5, 1e4));
	gs[i] = s / 36;
	GroupMemoryBarrierWithGroupSync();
	if (i) return;
	float m = 0;
	[loop] for (uint k = 0; k < 64; ++k) m += gs[k] / 64;
	// to a mid grey, nights a little darker than days
	const float e = log2(0.18) * 0.85 - m * 0.85, was = log2(max(asfloat(g_meter.Load(0)), 1e-9));
	g_meter.Store2(0, uint2(asuint(exp2(g_meter.Load(4) ? lerp(was, e, g_blend) : e)), 1));
}

[numthreads(8, 8, 1)]
void nr_encode(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= g_model)) return;
	float3 c;
	if (all(g_model == g_size)) c = clean(g_in.Load(int3(id.xy, 0)).rgb);
	else
	{
		c = 0;
		[unroll] for (uint k = 0; k < 4; ++k) c += clean(g_in.SampleLevel(g_lin, (id.xy + 0.25 + 0.5 * float2(k & 1, k >> 1)) / g_model, 0).rgb) / 4;
	}
	c *= exposure();
	const float m = max(c.r, max(c.g, c.b)), k = 0.6;
	if (m > k) c *= (k + (1 - k) * (1 - exp((k - m) / (1 - k)))) / m;
	g_out[id.xy] = float4(to_srgb(c), 1);
}

[numthreads(8, 8, 1)]
void nr_compose(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= g_size)) return;
	const float4 was = g_in.Load(int3(id.xy, 0));
	const float2 uv = (id.xy + 0.5) / g_size;
	const bool same = all(g_model == g_size);
	const float3 p = to_lin(same ? g_seen.Load(int3(id.xy, 0)).rgb : g_seen.SampleLevel(g_lin, uv, 0).rgb);
	float3 a = same ? g_answer.Load(int3(id.xy, 0)).rgb : g_answer.SampleLevel(g_lin, uv, 0).rgb;
	a = all(a == a) ? to_lin(a) : p;
	const float lp = lum(p), la = lum(a), w = saturate(g_strength <= 1 ? g_strength : 1);
	// (0.002: in near black, the ratio of two tiny numbers isn't information)
	const float r = clamp((la + 0.002) / (lp + 0.002), 1 / max(g_most, 1), max(g_most, 1));
	const float3 c = clean(was.rgb);
	float3 o = c * r;
	o += (a / (la + 0.002) - p / (lp + 0.002)) * lum(o) * g_colour;
	float k = g_strength;
	if (g_view & 4) k *= 1 - 0.5 * saturate(g_mask.Load(int3(id.xy, 0)));   // rain, sparks: no motion, so the model sees them jump
	o = clean(lerp(c, max(o, 0), k));
	if ((g_view & 3) == 1) o = clean((0.18 + (a - p) * 4) / max(exposure(), 1e-9));
	if ((g_view & 3) == 2) o = p / max(exposure(), 1e-9);
	g_out[id.xy] = float4(o, was.a);
}

[numthreads(8, 8, 1)]
void nr_undo(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= g_size)) return;
	float a = 1e-9, b = 1e-9;   // over 3 x 3 pixels: the upscaler has moved the jitter out of the picture
	[loop] for (int k = 0; k < 9; ++k)
	{
		const int3 q = int3(clamp(int2(id.xy) + int2(k % 3, k / 3) - 1, 0, int2(g_size) - 1), 0);
		a += lum(clean(g_in.Load(q).rgb)); b += lum(clean(g_seen.Load(q).rgb));
	}
	const float4 v = g_out[id.xy];
	g_out[id.xy] = float4(v.rgb * clamp(a / b, 0.125, 8), v.a);
}
