// FC6 RTGI: FC6's own lamps (lanterns, string lights, street lamps, headlights), read where FC6 reads them.
//
//   lamps_copy   right before FC6 sorts its lamps into depth slices, with its descriptor heap still bound: takes its list
//                (LightingData: up to 128, places relative to the camera) through FC6's own tables.
//   lamps_expo   right before FC6's fog: the exposure its lit picture is multiplied with.
//
// FC6's lighting, for each lamp (decoded from its ~1,500 lighting shaders):
//   light = colour * min(cap, 1 / d^2) * (1 - d^4 / r^4)^2 * cone * box * N.L       (cap = 1 / size^2)
//   outgoing diffuse = albedo * light * exposure       (no division by pi)
// Only lamps with a channel (1..3) of the screen's shadow mask have a shadow; FC6 has three such channels. All others
// shine through everyone: p1_gi.hlsl's sun_trace finds what the player and entities should block, rr_prep takes it off.

struct lamp { float3 p; float cap; float3 col; float inv_r4; float4 q; float2 spot; int a; uint flags; float4 box[4]; };   // flags: & 7 type (3, 5 = cone), & 64 box, >> 10 & 3 shadow channel
struct cull { float4 sphere, cone; float a; int b; int2 c; };
struct cb_block { float4 v[64]; };
ConstantBuffer<cb_block> g_fc6[15] : register(b0, space1);
StructuredBuffer<cull> g_cull : register(t0, space1);
StructuredBuffer<lamp> g_fc6lamps : register(t1, space1);
struct expo { float v[6]; };
StructuredBuffer<expo> g_expo : register(t0, space2);
cbuffer Args : register(b0) { uint g_frame; uint3 g_unused; };
// [0] how many, [4] exposure (float), [8] frame, [12] total power (float), [16] exposure's frame, [20] with a shadow channel, [24] the exposure of the frame before;
// [64 ...] 128 bytes each: place relative to the camera, cap | colour, 1 / r^4 | direction, cone scale | cone offset, flags, radius, running sum of power | box planes
RWByteAddressBuffer g_lamps : register(u0);

[numthreads(1, 1, 1)]
void lamps_copy()
{
	const uint n = min(asuint(g_fc6[1].v[0].x), 128u);
	uint m = 0, shadowed = 0; float run = 0;
	for (uint i = 0; i < n; ++i)
	{
		const lamp l = g_fc6lamps[i];
		const float most = max(l.col.r, max(l.col.g, l.col.b)), ql = dot(l.q, l.q);
		if (!(most > 0) || !(most < 1e9) || !(l.inv_r4 > 0) || !(l.inv_r4 < 1e6) || !(l.cap > 0) || !all(abs(l.p) < 10000) || !(abs(ql - 1) < 0.05)) continue;
		const uint at = 64 + m * 128, type = l.flags & 7;
		const float4 q = l.q;
		// the rotation's forward axis, as FC6's lighting computes it
		const float3 dir = float3(2 * (q.x * q.y - q.z * q.w), 1 - 2 * (q.z * q.z + q.x * q.x), 2 * (q.x * q.w + q.z * q.y));
		const float r = pow(l.inv_r4, -0.25), power = dot(l.col, float3(0.2126, 0.7152, 0.0722)) / (r * r);
		const bool own = dot(l.p, l.p) < 1;                 // the flashlight, a muzzle flash: at the player's hands
		if (!own && !(l.flags & 64)) run += power;          // what the GI can pick
		g_lamps.Store4(at, uint4(asuint(l.p), asuint(l.cap)));
		g_lamps.Store4(at + 16, uint4(asuint(l.col), asuint(l.inv_r4)));
		g_lamps.Store4(at + 32, uint4(asuint(dir), asuint(l.spot.x)));
		g_lamps.Store4(at + 48, uint4(asuint(l.spot.y), l.flags | (own ? 0x80000000u : 0), asuint(r), asuint(run)));
		for (uint k = 0; k < 4; ++k) g_lamps.Store4(at + 64 + k * 16, asuint(l.box[k]));
		if ((l.flags >> 10) & 3) ++shadowed;
		++m;
	}
	g_lamps.Store(0, m); g_lamps.Store2(8, uint2(g_frame, asuint(run))); g_lamps.Store(20, shadowed);
}

[numthreads(1, 1, 1)]
void lamps_expo()
{
	const float e = g_expo[0].v[0];
	if (e > 0 && e < 1e9) 
	{
		const uint at = g_lamps.Load(16);
		if (at != g_frame) g_lamps.Store(24, g_frame - at < 4 ? g_lamps.Load(4) : asuint(e));
		g_lamps.Store(4, asuint(e)); g_lamps.Store(16, g_frame);
	}
}
