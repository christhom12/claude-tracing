// FC6 RTGI: FC6's own fog, haze and clouds, read where FC6 uses them, for our rays (p1_fogview.hlsli).
//
//   fog_copy   right before FC6's pass that lays the fog over the picture (cs 5e3cb37d), with its descriptor heap still bound.
//              What that pass would do to a surface anywhere in view (volumetric fog near, then the air's haze over
//              kilometres), worked out for a grid of 128 x 72 directions and 48 distances.
//   sky_copy   right before FC6 turns its sky cube (64 x 64, with the clouds in it) into light probes (cs 9f37d4da): the
//              cube as an octahedral map, for rays to parts of the sky the picture doesn't show.
// Both write a buffer (no descriptor heap of ours is bound here), which is then copied into textures.
#define FOG_WRITE
#include "p1_fogview.hlsli"
struct cb_block { float4 v[64]; };
ConstantBuffer<cb_block> g_fc6[15] : register(b0, space1);
struct expo { float v[6]; };
struct sky_params { float v[68]; };
StructuredBuffer<expo> g_expo : register(t0, space1);
Texture3D<float4> g_scatter : register(t1, space1);     // the sky's light by sun height, height, angle to the sun
Texture3D<float4> g_air_sun : register(t2, space1);     // haze: scattered sunlight, scattered moonlight, what gets through
Texture3D<float4> g_air_moon : register(t3, space1);
Texture3D<float4> g_air_through : register(t4, space1);
Texture3D<float4> g_vol_light : register(t5, space1);   // volumetric fog: light, what gets through
Texture3D<float> g_vol_through : register(t6, space1);
StructuredBuffer<sky_params> g_sky : register(t7, space1);
TextureCube<float4> g_cube : register(t1, space2);
SamplerState g_lin : register(s0);
RWByteAddressBuffer g_out : register(u0);
static const uint SKY_AT = 128 * 72 * 48 * 8, EXPO_AT = SKY_AT + 64 * 64 * 8;

uint2 pack(float4 v) { v = clamp(v, 0, 65000); return uint2(f32tof16(v.x) | f32tof16(v.y) << 16, f32tof16(v.z) | f32tof16(v.w) << 16); }
float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }
// FC6's phase function for haze: two lobes mixed
float mie(float c, float3 g)
{
	c = clamp(c, -0.99, 0.99);
	const float2 g2 = g.xy * g.xy;
	const float2 p = pow(abs(g2 + 1 - 2 * g.xy * c), -1.5) * (1 - g2) / (g2 + 2);
	return (c * c + 1) * 0.119366 * lerp(p.x, p.y, g.z);
}
float3 air(float4 s, float c, float3 g) { return max(s.rgb * s.a / max(s.r, 1e-4) * mie(c, g) + s.rgb * ((c * c + 1) * 0.0596831), 0); }

[numthreads(8, 8, 4)]   // 16 x 9 x 12 groups
void fog_copy(uint3 id : SV_DispatchThreadID)
{
	const float2 uv = (id.xy + 0.5) / FOG_N.xy;
	const float z = FOG_Z0 * exp2(id.z * FOG_LOG), e = g_expo[0].v[0];
	const float3 v = (g_fc6[4].v[4].xyz * uv.x + g_fc6[4].v[6].xyz - g_fc6[4].v[5].xyz * uv.y) * z;
	float3 S = 0, T = 1;
	if (g_fc6[5].v[1].x != 0)
	{
		const float4 c20 = g_fc6[2].v[20];
		const float far = dot(v, g_fc6[0].v[23].xyz) + g_fc6[0].v[23].w;
		const float w = far < c20.y ? far * 0.90625 * c20.z : saturate((far - c20.y) * g_fc6[2].v[21].y) * 0.0625 + 0.90625;
		const float3 d = normalize(v), f = normalize(float3(v.xy, max(v.z, 194.824))), g = g_fc6[2].v[19].xyz;
		const float4 sun = g_air_sun.SampleLevel(g_lin, float3(uv, w), 0) * 0.01, moon = g_air_moon.SampleLevel(g_lin, float3(uv, w), 0) * 0.01;
		T = g_air_through.SampleLevel(g_lin, float3(uv, w), 0).rgb;
		const float3 a = c20.x * (air(moon, dot(f, g_fc6[2].v[10].yzw), g) * g_fc6[2].v[11].xyz + air(sun, dot(f, g_fc6[2].v[12].xyz), g) * g_fc6[2].v[13].xyz);
		const float sh[9] = { 0.886227, d.y * 1.023328, d.z * 1.023328, d.x * 1.023328, d.x * d.y * 0.858086, d.y * d.z * 0.858086, d.z * d.z * 0.743125 - 0.247708, d.x * d.z * 0.858086, (d.x * d.x - d.y * d.y) * 0.429043 };
		float3 amb = 0;
		[unroll] for (uint i = 0; i < 9; ++i) amb += sh[i] * float3(g_sky[0].v[i], g_sky[0].v[9 + i], g_sky[0].v[18 + i]);
		const float k = g_fc6[1].v[15].z, up = pow(asin(saturate(d.z)) * 0.63662, g_fc6[2].v[9].w);
		S = lerp(a, max(amb, 0) * (1 - T), saturate(k * k)) * e * lerp(g_fc6[2].v[8].xyz, g_fc6[2].v[9].xyz, up);
	}
	const float4 c0 = g_fc6[3].v[0]; const uint n = asuint(g_fc6[3].v[2].z);
	const float3 at = float3(uv, log(max((z - c0.w) / c0.z, 1e-6)) * c0.y * (n >> 1) / max(n - 1.0, 1));
	const float t = saturate(g_vol_through.SampleLevel(g_lin, at, 0));
	S = g_expo[0].v[3] * e * g_vol_light.SampleLevel(g_lin, at, 0).rgb + t * S; T *= t;
	float4 o = float4(S, -log(max(lum(T), 1e-6)));
	if (!all(o == o)) o = 0;
	g_out.Store2(((id.z * FOG_N.y + id.y) * FOG_N.x + id.x) * 8, pack(o));
	if (all(id == 0)) g_out.Store(EXPO_AT, asuint(e == e ? e : 0));
}

[numthreads(8, 8, 1)]
void sky_copy(uint3 id : SV_DispatchThreadID)
{
	const float2 f = (id.xy + 0.5) / 32.0 - 1;
	float3 d = float3(f, 1 - abs(f.x) - abs(f.y));
	if (d.z < 0) d.xy = (1 - abs(d.yx)) * float2(d.x >= 0 ? 1 : -1, d.y >= 0 ? 1 : -1);
	const float4 c = g_cube.SampleLevel(g_lin, d.xzy, 0) * asfloat(g_out.Load(EXPO_AT));
	g_out.Store2(SKY_AT + (id.y * 64 + id.x) * 8, pack(all(c == c) ? c : 0));
}
