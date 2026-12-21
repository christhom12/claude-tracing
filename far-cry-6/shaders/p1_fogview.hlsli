// FC6's fog and haze between the camera and any place in view, as p1_fog.hlsl keeps it: rgb = light the fog adds on the way
// (in the picture's units), a = optical depth (what is behind gets through as exp(-a)). x, y: the picture; z: distance along the view axis,
// FOG_Z0 * FOG_R^slice, so near air is fine and the far haze reaches 20 km.
static const uint3 FOG_N = uint3(128, 72, 48);
static const float FOG_Z0 = 1, FOG_LOG = 14.287712 / 47;   // log2(20 km) / (slices - 1)
#ifndef FOG_WRITE
Texture3D<float4> g_fog : register(FOG_REG);
SamplerState g_fogs : register(s0);
float4 fog_look(float2 uv, float z)
{
	const float s = log2(max(z, FOG_Z0)) / FOG_LOG;
	return g_fog.SampleLevel(g_fogs, float3(uv, (min(s, FOG_N.z - 1.0) + 0.5) / FOG_N.z), 0) * min(z / FOG_Z0, 1);
}
#endif
