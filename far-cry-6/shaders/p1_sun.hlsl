// FC6 RTGI: the sun, for the shadows FC6's own sun rays can't cast (the player, people, animals, vehicles, props).
//
//   sun_dir     runs right before FC6's sun shadow rays, with FC6's descriptor heap still bound: reads the sun's
//               direction and size from the constants those rays are about to use (CDXRShadowsResolveParameterProvider
//               in b1, through FC6's own table). Anything else in b1 (another ray pass) fails the checks: no sun.
//   sun_apply   after FC6 has put its sun shadows together (ray-traced, shadow maps, clouds: red channel of a
//               render-size RGBA8 mask, 1 = lit), before its lighting reads them: min(FC6's, sun_trace's).

struct cb_block { float4 v[24]; };
ConstantBuffer<cb_block> g_fc6[15] : register(b0, space1);
cbuffer Args : register(b0) { uint2 g_wh; uint2 g_unused; };   // render size
RWByteAddressBuffer g_stat : register(u0, space1);             // p1_gi.hlsl's g_estat
RWTexture2D<unorm float4> g_mask : register(u0);
RWTexture2D<unorm float4> g_sun : register(u1);

[numthreads(1, 1, 1)]
void sun_dir()
{
	const float4 size = g_fc6[1].v[1], dir = g_fc6[1].v[5];   // the rays' grid (w, h, 1/w, 1/h); the light's travel direction, its radius
	const uint channel = asuint(g_fc6[1].v[2].w);             // 0 = the sun, else a lamp's channel in the mask
	const bool ok = channel == 0 && abs(length(dir.xyz) - 1) < 0.01 && dir.w >= 0 && dir.w < 0.5 &&
		abs(size.x * size.z - 1) < 0.001 && abs(size.y * size.w - 1) < 0.001 && size.x <= g_wh.x && size.x * 4 >= g_wh.x && size.y <= g_wh.y;
	g_stat.Store4(32, asuint(float4(-dir.xyz, dir.w)));
	g_stat.Store(48, ok ? 1 : 0);
}

[numthreads(8, 8, 1)]
void sun_apply(uint3 id : SV_DispatchThreadID)
{
	if (any(id.xy >= g_wh)) return;
	const float4 s = g_sun[id.xy];   // r the sun; g, b, a FC6's lamps that have a channel of their own
	if (all(s >= 1)) return;
	float4 m = g_mask[id.xy];
	const bool darker = m.r > s.r + 0.1;
	m = min(m, s);
	g_mask[id.xy] = m;
	const uint c = WaveActiveCountBits(darker);
	if (WaveIsFirstLane() && c) g_stat.InterlockedAdd(52, c);
}
