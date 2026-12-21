// FC6 RTGI Phase 1: debug ray tracing against Far Cry 6's own TLAS (inline ray queries, SM 6.5).
//
// Entry points:
//   trace - one thread per pixel. Rebuilds the pixel's world position from FC6's depth buffer and
//           camera block, traces rays against FC6's TLAS and writes a debug colour.
//   probe - copies the start of FC6's TLAS instance buffer (given only as a GPU address) into a
//           buffer the CPU can read, so the add-on can log instance positions, masks and flags.
//
// Matrices are FC6's: column-vector convention, rows stored contiguously -> row_major + mul(M, v).

cbuffer Constants : register(b0)
{
	row_major float4x4 g_inv_view;   // camera -> world
	row_major float4x4 g_inv_proj;   // jittered projection inverse
	row_major float4x4 g_view_proj;  // jittered view-projection (world -> clip), for screen-space tracing
	float4 g_cam_pos;                // xyz = camera position in world space
	float4 g_size;                   // width, height, 1/width, 1/height
	uint4  g_mode;                   // x = view mode | instance mask << 8, y = space (0 absolute, 1 camera-relative), z = frame, w = probe dword count
	float4 g_params;                 // x = output scale, y = AO radius (m), z = max ray length (m), w = near plane (m)
	uint4  g_extra;                  // x = instance probe stride, y/z = G-buffer sample grid size
	row_major float4x4 g_prev_view_proj;   // last frame's jittered view-projection
	float4 g_jit;                    // NDC jitter: xy = this frame, zw = last frame
	uint4  g_motion;                 // x = instances now, y = instances last frame, z = parity, w = bit 0: last frame valid
	uint4  g_masks;                  // mask buffer: x = full-res row pitch, y = R8 mask offset, z = RG8 offset, w = half-res row pitch
	uint4  g_masks2;                 // x = valid bits: 1 stencil, 2 TAA R8 mask, 4 half-res RG8
};
ByteAddressBuffer g_maskbuf : register(t7);   // FC6's stencil | TAA R8 mask | half-res RG8 (copied by the add-on)
uint mask_byte(uint off) { return (g_maskbuf.Load(off & ~3u) >> ((off & 3u) * 8)) & 0xffu; }

RaytracingAccelerationStructure g_tlas : register(t0);
Texture2D<float> g_depth : register(t1);
ByteAddressBuffer g_instances : register(t2);
Texture2D<float4> g_gb[4] : register(t3);   // copies of FC6's G-buffer targets (RGBA8, RGBA8, RGBA8, RG8)
RWTexture2D<float4> g_out : register(u0);
RWByteAddressBuffer g_probe_out : register(u1);
RWByteAddressBuffer g_motion_buf : register(u2);   // instance snapshots, match tables, stats (see MOTION LAYOUT)
RWTexture2D<float4> g_mv : register(u3);           // xy = motion in pixels (previous - current, jitter removed), z = class, w = object motion (px)

static const uint MODE_MATCH = 1, MODE_INSTANCE = 2, MODE_AO = 3, MODE_DISTANCE = 4, MODE_HYBRID_AO = 5, MODE_GBUFFER = 6,
	MODE_MOTION = 7, MODE_MOTION_CLASS = 8, MODE_MASKS = 9;

uint view_mode() { return g_mode.x & 0xff; }
uint ray_mask() { return (g_mode.x >> 8) & 0xff; }

uint hash(uint x)
{
	x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16;
	return x;
}
float rnd(inout uint s) { s = hash(s); return (s & 0xffffff) / 16777216.0; }

float3 view_pos(int2 px, float d)
{
	float2 uv = (float2(px) + 0.5) * g_size.zw;
	float4 v = mul(g_inv_proj, float4(uv.x * 2 - 1, 1 - uv.y * 2, d, 1));
	return v.xyz / v.w;
}
float3 world_pos(int2 px, float d) { return mul(g_inv_view, float4(view_pos(px, d), 1)).xyz; }

// Shifts world positions into the space the TLAS is assumed to use.
float3 to_tlas(float3 p) { return g_mode.y ? p - g_cam_pos.xyz : p; }

bool trace_closest(float3 o, float3 d, float tmin, float tmax, out float t, out uint inst)
{
	RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
	RayDesc r; r.Origin = o; r.Direction = d; r.TMin = tmin; r.TMax = tmax;
	q.TraceRayInline(g_tlas, RAY_FLAG_NONE, ray_mask(), r);
	q.Proceed();
	t = 0; inst = 0;
	if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT)
	{
		t = q.CommittedRayT();
		inst = q.CommittedInstanceIndex();
		return true;
	}
	return false;
}

bool trace_any(float3 o, float3 d, float tmax)
{
	RayQuery<RAY_FLAG_FORCE_OPAQUE | RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH | RAY_FLAG_SKIP_CLOSEST_HIT_SHADER> q;
	RayDesc r; r.Origin = o; r.Direction = d; r.TMin = 0.0; r.TMax = tmax;
	q.TraceRayInline(g_tlas, RAY_FLAG_NONE, ray_mask(), r);
	q.Proceed();
	return q.CommittedStatus() == COMMITTED_TRIANGLE_HIT;
}

// ---- Screen-space trace: the fallback for everything FC6 leaves out of its BVH ----------------------
// Marches the ray across the depth buffer, which holds everything on screen: characters, vegetation,
// fences, alpha-tested cards. NDC depth is affine in screen space, so the ray's depth is a plain lerp.
float lin_depth(float d) { return g_params.w / max(d, 1e-7); }   // reversed-Z, infinite far: d ~= near / z

bool trace_screen(float3 p, float3 l, float len, float jitter)
{
	float3 pe = p + l * len;
	float4 c0 = mul(g_view_proj, float4(p, 1));
	float4 c1 = mul(g_view_proj, float4(pe, 1));
	if (c0.w <= g_params.w)
		return false;
	if (c1.w < g_params.w)                      // clip the ray at the near plane
	{
		const float t = (c0.w - g_params.w) / (c0.w - c1.w) * 0.99;
		pe = p + l * len * t;
		c1 = mul(g_view_proj, float4(pe, 1));
	}
	const float3 n0 = c0.xyz / c0.w, n1 = c1.xyz / c1.w;
	const float2 s0 = float2(n0.x * 0.5 + 0.5, 0.5 - n0.y * 0.5) * g_size.xy;
	const float2 s1 = float2(n1.x * 0.5 + 0.5, 0.5 - n1.y * 0.5) * g_size.xy;
	const float pixels = length(s1 - s0);
	if (pixels < 1.5)
		return false;
	const int steps = 16;
	[loop] for (int i = 0; i < steps; ++i)
	{
		const float t = (i + jitter) / steps;
		const float2 sp = lerp(s0, s1, t);
		if (any(sp < 0) || any(sp >= g_size.xy))
			return false;                       // left the screen: the BVH has to answer
		if (t * pixels < 1.5)
			continue;                           // skip the start pixel (self-hit)
		const float dr = lerp(n0.z, n1.z, t);   // ray depth
		const float ds = g_depth.Load(int3(sp, 0));
		if (ds > dr)                            // scene surface is in front of the ray point
		{
			const float zs = lin_depth(ds), zr = lin_depth(dr);
			if (zs > 0.35 && zr - zs < 0.25 + 0.03 * zs)   // thick enough to be a real occluder; ignore the weapon
				return true;
		}
	}
	return false;
}

// Geometric normal from neighbouring depth samples (closer neighbour on each axis). flat = both
// neighbours on each axis agree, i.e. no depth edge: the normal is trustworthy.
float3 geo_normal(int2 px, float d, float3 pw, out bool flat)
{
	const float dl = g_depth.Load(int3(px - int2(1, 0), 0)), dr = g_depth.Load(int3(px + int2(1, 0), 0));
	const float du = g_depth.Load(int3(px - int2(0, 1), 0)), dn = g_depth.Load(int3(px + int2(0, 1), 0));
	const float3 px_r = world_pos(px + int2(1, 0), dr), px_l = world_pos(px - int2(1, 0), dl);
	const float3 px_d = world_pos(px + int2(0, 1), dn), px_u = world_pos(px - int2(0, 1), du);
	const float3 ddx = (abs(dr - d) < abs(dl - d)) ? px_r - pw : pw - px_l;
	const float3 ddy = (abs(dn - d) < abs(du - d)) ? px_d - pw : pw - px_u;
	float3 n = normalize(cross(ddy, ddx));
	if (dot(n, g_cam_pos.xyz - pw) < 0) n = -n;
	// second-order check: the far neighbours must lie on the same plane (within 1% of the distance)
	const float tol = 0.01 * length(pw - g_cam_pos.xyz) + 0.01;
	flat = abs(dot(px_r - pw, n)) < tol && abs(dot(px_l - pw, n)) < tol && abs(dot(px_d - pw, n)) < tol && abs(dot(px_u - pw, n)) < tol
		&& dl > 0 && dr > 0 && du > 0 && dn > 0;
	return n;
}

float3 hue(uint h) { return float3((h & 0xff), (h >> 8) & 0xff, (h >> 16) & 0xff) / 255.0 * 0.8 + 0.2; }

[numthreads(8, 8, 1)]
void trace(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (px.x >= (int)g_size.x || px.y >= (int)g_size.y)
		return;

	const float d = g_depth.Load(int3(px, 0));
	const bool sky = d <= 0.0;            // reversed-Z: far plane / sky = 0
	const float3 pw = world_pos(px, sky ? 1e-6 : d);
	const float3 dir = normalize(pw - g_cam_pos.xyz);
	const float td = length(pw - g_cam_pos.xyz);
	const float3 origin = to_tlas(g_cam_pos.xyz);
	float3 c = 0;

	if (view_mode() == MODE_MATCH || view_mode() == MODE_INSTANCE || view_mode() == MODE_DISTANCE)
	{
		float t; uint inst;
		const bool hit = trace_closest(origin, dir, 0.05, g_params.z, t, inst);
		const float shade = 0.35 + 0.65 / (1.0 + td * 0.01);

		if (view_mode() == MODE_MATCH)
		{
			// green  = TLAS hit within 2% of the depth buffer (BVH lines up with the image)
			// red    = TLAS has geometry in front of the visible surface
			// yellow = TLAS surface behind the visible one (visible thing missing from the BVH, e.g. foliage)
			// blue   = visible surface, no TLAS hit at all
			// magenta= TLAS geometry where the image shows sky
			const float tol = max(0.1, 0.02 * td);
			if (sky)            c = hit ? float3(1, 0, 1) : float3(0.03, 0.03, 0.05);
			else if (!hit)      c = float3(0.1, 0.2, 1.0) * shade;
			else if (abs(t - td) < tol) c = float3(0.1, 1.0, 0.2) * shade;
			else if (t < td)    c = float3(1.0, 0.15, 0.1) * shade;
			else                c = float3(1.0, 0.85, 0.1) * shade;
		}
		else if (view_mode() == MODE_INSTANCE)
			c = hit ? hue(hash(inst + 1)) * (0.4 + 0.6 / (1.0 + t * 0.01)) : 0;
		else
			c = hit ? frac(t / 10.0).xxx * 0.8 + float3(0.2, 0, 0) * (t > 100) : float3(0, 0, 0.1);
	}
	else if (view_mode() == MODE_AO || view_mode() == MODE_HYBRID_AO)
	{
		if (!sky)
		{
			bool flat;
			const float3 n = geo_normal(px, d, pw, flat);

			const float3 up = abs(n.z) < 0.999 ? float3(0, 0, 1) : float3(1, 0, 0);
			const float3 tx = normalize(cross(up, n)), ty = cross(n, tx);
			uint s = hash(px.x + px.y * 8192 + g_mode.z * 0x9E3779B9);
			const float3 o = to_tlas(pw) + n * max(0.02, td * 0.002);
			const bool hybrid = view_mode() == MODE_HYBRID_AO;
			const float3 pws = pw + n * max(0.02, td * 0.002);
			float vis = 0, screen_only = 0;
			[loop] for (int i = 0; i < 8; ++i)
			{
				const float u1 = rnd(s), u2 = rnd(s);
				const float r = sqrt(u1), phi = 6.2831853 * u2;
				const float3 l = tx * (r * cos(phi)) + ty * (r * sin(phi)) + n * sqrt(1 - u1);
				const bool bvh = trace_any(o, l, g_params.y);
				const bool scr = hybrid && trace_screen(pws, l, g_params.y, rnd(s));
				vis += (bvh || scr) ? 0.0 : 1.0;
				screen_only += (scr && !bvh) ? 1.0 : 0.0;
			}
			vis /= 8.0; screen_only /= 8.0;
			// red tint = occlusion only the screen-space fallback found (missing from the BVH)
			c = hybrid ? float3(vis + screen_only * 0.8, vis * (1 - screen_only * 0.6), vis * (1 - screen_only * 0.6)) : vis.xxx;
		}
	}

	else if (view_mode() == MODE_GBUFFER)
	{
		// 2x2 tiles at half resolution: top-left RT0, top-right RT1, bottom-left RT2, bottom-right RT3 (rg)
		const int2 half_size = int2(g_size.xy) / 2;
		const int q = (px.x >= half_size.x ? 1 : 0) + (px.y >= half_size.y ? 2 : 0);
		const int2 src = (px - int2(q & 1, q >> 1) * half_size) * 2;
		float4 v = 0;
		[branch] switch (q)
		{
		case 0: v = g_gb[0].Load(int3(src, 0)); break;
		case 1: v = g_gb[1].Load(int3(src, 0)); break;
		case 2: v = g_gb[2].Load(int3(src, 0)); break;
		default: v = float4(g_gb[3].Load(int3(src, 0)).rg, 0, 1); break;
		}
		c = v.rgb;
		// a thin line of the alpha channel under each tile's top edge
		if ((px.y % half_size.y) < 24) c = v.aaa;
	}

	else if (view_mode() == MODE_MOTION)
	{
		// hue = direction, brightness = speed (log scale, 1 px -> dim, 32 px -> full)
		const float4 v = g_mv[px];
		const float len = length(v.xy);
		const float a = atan2(v.y, v.x) / 6.2831853 + 0.5;
		const float3 h = saturate(abs(frac(a + float3(0, 2.0 / 3, 1.0 / 3)) * 6 - 3) - 1);
		c = v.z >= 5.5 ? float3(0.6, 0, 0.6) : lerp(0.04.xxx, h, saturate(log2(1 + len) / 5));
	}
	else if (view_mode() == MODE_MOTION_CLASS)
	{
		// grey = sky, blue = camera motion only (no BVH hit at this depth), green = BVH object, not moving,
		// white/cyan = BVH object moving (brighter = faster), red = BVH object with no match in the last frame
		// (new this frame: treated as not moving), orange = character (G-buffer class 2: own motion unknown),
		// magenta = no valid last frame
		const float4 v = g_mv[px];
		const uint k = (uint)(v.z + 0.5);
		const float m = saturate(v.w / 4);
		c = k == 0 ? float3(0.05, 0.05, 0.05) : k == 1 ? float3(0.1, 0.2, 0.8) : k == 2 ? float3(0.1, 0.55, 0.15) :
			k == 3 ? float3(0.5, 1, 1) * (0.45 + 0.55 * m) : k == 4 ? float3(1, 0.1, 0.05) : k == 5 ? float3(1, 0.5, 0.0) : float3(0.6, 0, 0.6);
	}

	else if (view_mode() == MODE_MASKS)
	{
		// 2x2 tiles at half resolution: top-left FC6's stencil (colour = value: bits 0-1 red, 2-3 green,
		// 4-7 blue; black = 0), top-right the TAA's R8 mask, bottom-left/right the half-res RG8 red/green.
		// Magenta = not captured.
		const int2 half_size = int2(g_size.xy) / 2;
		const int q = (px.x >= half_size.x ? 1 : 0) + (px.y >= half_size.y ? 2 : 0);
		const uint2 src = uint2(px - int2(q & 1, q >> 1) * half_size) * 2;
		const uint need = q == 0 ? 1u : q == 1 ? 2u : 4u;
		if ((g_masks2.x & need) == 0) c = float3(0.6, 0, 0.6);
		else if (q == 0)
		{
			const uint v = mask_byte(src.y * g_masks.x + src.x);
			c = float3((v & 3) / 3.0, ((v >> 2) & 3) / 3.0, ((v >> 4) & 15) / 15.0);
		}
		else if (q == 1) c = (mask_byte(g_masks.y + src.y * g_masks.x + src.x) / 255.0).xxx;
		else
		{
			const uint2 h = src / 2;
			const uint v = mask_byte(g_masks.z + h.y * g_masks.w + h.x * 2 + (q == 3 ? 1 : 0));
			c = (v / 255.0).xxx;
		}
	}

	g_out[px] = float4(c * g_params.x, 1);
}

// G-buffer sampler: a grid of pixels -> true normal from depth + raw G-buffer values (96 bytes each).
[numthreads(64, 1, 1)]
void gbuf_sample(uint3 id : SV_DispatchThreadID)
{
	const uint i = id.x, gw = g_extra.y, gh = g_extra.z;
	if (i >= gw * gh)
		return;
	const int2 px = int2((float2(i % gw, i / gw) + 0.5) * g_size.xy / float2(gw, gh));
	const float d = g_depth.Load(int3(px, 0));
	float3 nw = 0, nv = 0;
	bool flat = false;
	if (d > 0)
	{
		const float3 pw = world_pos(px, d);
		nw = geo_normal(px, d, pw, flat);
		nv = mul(nw, (float3x3)g_inv_view);   // world -> view: transpose of the camera rotation
	}
	const uint o = i * 96;
	g_probe_out.Store4(o, asuint(float4(nw, nv.x)));
	g_probe_out.Store4(o + 16, asuint(float4(nv.yz, d, flat ? 1.0 : 0.0)));
	g_probe_out.Store4(o + 32, asuint(g_gb[0].Load(int3(px, 0))));
	g_probe_out.Store4(o + 48, asuint(g_gb[1].Load(int3(px, 0))));
	g_probe_out.Store4(o + 64, asuint(g_gb[2].Load(int3(px, 0))));
	g_probe_out.Store4(o + 80, asuint(float4(g_gb[3].Load(int3(px, 0)).rg, 0, 0)));
}

[numthreads(64, 1, 1)]
void probe(uint3 id : SV_DispatchThreadID)
{
	const uint i = id.x;   // one thread per 16 bytes; instance (i / 4) * stride, chunk i % 4
	if (i * 4 < g_mode.w)
		g_probe_out.Store4(i * 16, g_instances.Load4(((i / 4) * max(g_extra.x, 1) * 4 + (i % 4)) * 16));
}

// ---------------------------------------------------------------------------------------------------
// Motion vectors. FC6 has no velocity buffer (its TAA reprojects with depth + camera), so we make one:
//   mv_clear  - empty this frame's match tables and the stats
//   mv_snap   - one thread per TLAS instance: copy it, file it in this frame's tables, and find the same
//               instance in last frame's snapshot: a bit-identical transform with the same BLAS means it
//               did not move (FC6 gives every instance ID 0, and the list reorders as the world streams,
//               so position alone pairs up identical neighbours); otherwise the nearest same-BLAS
//               instance within 3 m is taken as the same object, moved
//   motion    - one thread per pixel: find the BVH instance at the depth-buffer point, move that point
//               with last frame's transform, project with last frame's camera, remove both jitters
// MOTION LAYOUT (g_motion_buf): snapshots 2 x 2 MB, hash tables (A = BLAS+ID, B = BLAS+exact transform) 2 x 2 x 256 KB,
// match (instance -> last frame's index) 128 KB, stats 256 B.
// ---------------------------------------------------------------------------------------------------
static const uint SNAP_MAX = 32768, HASH_MASK = 65535, PROBES = 48, NONE = 0xffffffff;
static const uint MATCH_BASE = 0x500000, STATS_BASE = 0x520000, CLAIM_BASE = 0x521000;   // claim: last frame's instance already taken
uint snap_base(uint par) { return par * 0x200000; }
uint hashA_base(uint par) { return 0x400000 + par * 0x80000; }
uint hashB_base(uint par) { return hashA_base(par) + 0x40000; }
uint cur_par() { return g_motion.z & 1; }
uint prev_par() { return (g_motion.z & 1) ^ 1; }
bool prev_valid() { return (g_motion.w & 1) != 0; }
void stat_add(uint i, uint v) { g_motion_buf.InterlockedAdd(STATS_BASE + i * 4, v); }

struct inst_t { float4 r0, r1, r2; uint id_mask, hg_flags; uint2 blas; };
inst_t inst_from(uint4 a, uint4 b, uint4 c, uint4 d)
{
	inst_t x; x.r0 = asfloat(a); x.r1 = asfloat(b); x.r2 = asfloat(c);
	x.id_mask = d.x; x.hg_flags = d.y; x.blas = d.zw;
	return x;
}
inst_t load_snap(uint par, uint i)
{
	const uint b = snap_base(par) + i * 64;
	return inst_from(g_motion_buf.Load4(b), g_motion_buf.Load4(b + 16), g_motion_buf.Load4(b + 32), g_motion_buf.Load4(b + 48));
}
uint keyA(inst_t x) { return hash(x.blas.x ^ hash(x.blas.y ^ hash(x.id_mask & 0xffffff))); }
uint keyB(inst_t x)
{
	uint h = keyA(x);
	h = hash(h ^ asuint(x.r0.x)); h = hash(h ^ asuint(x.r0.y)); h = hash(h ^ asuint(x.r0.z)); h = hash(h ^ asuint(x.r0.w));
	h = hash(h ^ asuint(x.r1.x)); h = hash(h ^ asuint(x.r1.y)); h = hash(h ^ asuint(x.r1.z)); h = hash(h ^ asuint(x.r1.w));
	h = hash(h ^ asuint(x.r2.x)); h = hash(h ^ asuint(x.r2.y)); h = hash(h ^ asuint(x.r2.z)); h = hash(h ^ asuint(x.r2.w));
	return h;
}
bool sameA(inst_t a, inst_t b) { return all(a.blas == b.blas) && ((a.id_mask ^ b.id_mask) & 0xffffff) == 0; }
bool same_xform(inst_t a, inst_t b) { return all(asuint(a.r0) == asuint(b.r0)) && all(asuint(a.r1) == asuint(b.r1)) && all(asuint(a.r2) == asuint(b.r2)); }
bool sameB(inst_t a, inst_t b) { return sameA(a, b) && same_xform(a, b); }
float tdist(inst_t a, inst_t b) { return length(float3(a.r0.w - b.r0.w, a.r1.w - b.r1.w, a.r2.w - b.r2.w)); }
bool moved(inst_t a, inst_t b)
{
	const float4 d = max(max(abs(a.r0 - b.r0), abs(a.r1 - b.r1)), abs(a.r2 - b.r2));
	return max(max(d.x, d.y), max(d.z, d.w)) > 1e-4;
}
float3 xform(inst_t x, float3 p) { return float3(dot(x.r0.xyz, p) + x.r0.w, dot(x.r1.xyz, p) + x.r1.w, dot(x.r2.xyz, p) + x.r2.w); }

void hash_insert(uint base, uint key, uint i)
{
	uint slot = key & HASH_MASK;
	[loop] for (uint p = 0; p < 64; ++p)
	{
		uint orig;
		g_motion_buf.InterlockedCompareExchange(base + slot * 4, 0, i + 1, orig);
		if (orig == 0) return;
		slot = (slot + 1) & HASH_MASK;
	}
}

// Nearest last-frame instance with the same key (A or B) within max_dist metres.
uint hash_find(bool use_a, inst_t c, float max_dist)
{
	const uint base = use_a ? hashA_base(prev_par()) : hashB_base(prev_par());
	uint slot = (use_a ? keyA(c) : keyB(c)) & HASH_MASK;
	uint best = NONE; float best_d = max_dist;
	[loop] for (uint p = 0; p < PROBES; ++p)
	{
		const uint e = g_motion_buf.Load(base + slot * 4);
		if (e == 0) break;
		const inst_t q = load_snap(prev_par(), e - 1);
		if ((use_a ? sameA(q, c) : sameB(q, c)) && (!use_a || g_motion_buf.Load(CLAIM_BASE + (e - 1) * 4) == 0))
		{
			const float d = tdist(q, c);
			if (d < best_d) { best_d = d; best = e - 1; }
		}
		slot = (slot + 1) & HASH_MASK;
	}
	return best;
}

[numthreads(64, 1, 1)]
void mv_clear(uint3 id : SV_DispatchThreadID)
{
	if (id.x <= HASH_MASK)
	{
		g_motion_buf.Store(hashA_base(cur_par()) + id.x * 4, 0);
		g_motion_buf.Store(hashB_base(cur_par()) + id.x * 4, 0);
	}
	if (id.x < 64) g_motion_buf.Store(STATS_BASE + id.x * 4, 0);
	if (id.x < SNAP_MAX) g_motion_buf.Store(CLAIM_BASE + id.x * 4, 0);
}

[numthreads(64, 1, 1)]
void mv_snap(uint3 id : SV_DispatchThreadID)
{
	const uint i = id.x;
	if (i >= min(g_motion.x, SNAP_MAX)) return;
	const uint4 a = g_instances.Load4(i * 64), b = g_instances.Load4(i * 64 + 16), cc = g_instances.Load4(i * 64 + 32), d = g_instances.Load4(i * 64 + 48);
	const uint sb = snap_base(cur_par()) + i * 64;
	g_motion_buf.Store4(sb, a); g_motion_buf.Store4(sb + 16, b); g_motion_buf.Store4(sb + 32, cc); g_motion_buf.Store4(sb + 48, d);
	const inst_t c = inst_from(a, b, cc, d);
	hash_insert(hashA_base(cur_par()), keyA(c), i);
	hash_insert(hashB_base(cur_par()), keyB(c), i);

	// stats: 1 unmoved (same slot), 2 unmoved (found elsewhere in the list), 3 moved (nearest same mesh), 4 none
	uint j = NONE, cls = 4;
	if (prev_valid())
	{
		if (i < min(g_motion.y, SNAP_MAX) && sameB(load_snap(prev_par(), i), c)) { j = i; cls = 1; }
		if (j == NONE) { j = hash_find(false, c, 1e-3); if (j != NONE) cls = 2; }
		if (j != NONE) g_motion_buf.Store(CLAIM_BASE + j * 4, 1);
	}
	// bit 30: did not move (no object motion at all); unmatched ones get a second chance in mv_moved
	g_motion_buf.Store(MATCH_BASE + i * 4, j == NONE ? NONE : (j | 0x40000000));
	stat_add(0, 1);
	if (j != NONE) stat_add(cls, 1);
}

// Second pass: instances without an unmoved twin take the nearest same-mesh instance of last frame within
// 3 m that no unmoved instance claimed (so a moving car is not paired with a parked copy of itself).
[numthreads(64, 1, 1)]
void mv_moved(uint3 id : SV_DispatchThreadID)
{
	const uint i = id.x;
	if (i >= min(g_motion.x, SNAP_MAX) || g_motion_buf.Load(MATCH_BASE + i * 4) != NONE) return;
	uint j = NONE;
	if (prev_valid()) j = hash_find(true, load_snap(cur_par(), i), 3.0);
	g_motion_buf.Store(MATCH_BASE + i * 4, j);
	stat_add(j == NONE ? 4 : 3, 1);
	if (j != NONE) stat_add(5, 1);
}

[numthreads(8, 8, 1)]
void motion(uint3 id : SV_DispatchThreadID)
{
	const int2 px = int2(id.xy);
	if (px.x >= (int)g_size.x || px.y >= (int)g_size.y) return;
	const bool sample = (px.x & 3) == 0 && (px.y & 3) == 0;
	if (!prev_valid())
	{
		g_mv[px] = float4(0, 0, 6, 0);
		if (sample) stat_add(16, 1);
		return;
	}
	const float d = g_depth.Load(int3(px, 0));
	const bool sky = d <= 0.0;
	const float3 pw = world_pos(px, sky ? 1e-6 : d);
	float3 pprev = pw;
	uint cls = sky ? 0 : 1;
	// FC6's G-buffer RT1.a, top 2 bits = material class; 2 = characters (people, every NPC). They are in no BVH,
	// so their own motion is unknown: class 5, camera motion only, flagged for Ray Reconstruction.
	const bool character = !sky && (g_motion.w & 2) && (uint(g_gb[1].Load(int3(px, 0)).a * 255.0 + 0.5) >> 6) == 2;
	if (!sky)
	{
		const float3 dir = normalize(pw - g_cam_pos.xyz);
		const float td = length(pw - g_cam_pos.xyz);
		RayQuery<RAY_FLAG_FORCE_OPAQUE> q;
		RayDesc r; r.Origin = to_tlas(g_cam_pos.xyz); r.Direction = dir; r.TMin = 0.05; r.TMax = td * 1.02 + 0.5;
		q.TraceRayInline(g_tlas, RAY_FLAG_NONE, 0xff, r);
		q.Proceed();
		if (q.CommittedStatus() == COMMITTED_TRIANGLE_HIT && abs(q.CommittedRayT() - td) < max(0.1, 0.02 * td))
		{
			const uint i = q.CommittedInstanceIndex();
			const uint m = i < min(g_motion.x, SNAP_MAX) ? g_motion_buf.Load(MATCH_BASE + i * 4) : NONE;
			if (sample && character) stat_add(18, 1);   // a BVH surface at a character's depth (expected: none)
			if (m == NONE) cls = 4;
			else if (m & 0x40000000) cls = 2;      // unmoved: camera motion only, exactly
			else
			{
				// The point in the instance's own space, and how far last frame's transform puts it from where this
				// frame's does: (R_prev - R_now) p + (t_prev - t_now). Differences of transforms, not of absolute
				// world positions (~4 km from the origin in float32 = half-millimetre steps).
				const float3 po = mul(q.CommittedWorldToObject3x4(), float4(to_tlas(pw), 1));
				const inst_t a = load_snap(prev_par(), m & 0x3fffffff), b = load_snap(cur_par(), i);
				const float3 dp = float3(dot(a.r0.xyz - b.r0.xyz, po) + (a.r0.w - b.r0.w), dot(a.r1.xyz - b.r1.xyz, po) + (a.r1.w - b.r1.w),
					dot(a.r2.xyz - b.r2.xyz, po) + (a.r2.w - b.r2.w));
				pprev = pw + dp;
				cls = 2;
			}
		}
	}
	if (character) pprev = pw;   // whatever the BVH has there is not the character
	const float2 cur_ndc = float2((px.x + 0.5) * g_size.z * 2 - 1, 1 - (px.y + 0.5) * g_size.w * 2);
	const float4 pc = mul(g_prev_view_proj, float4(pprev, 1));
	const float4 ps = mul(g_prev_view_proj, float4(pw, 1));
	const float2 prev_ndc = pc.w > 1e-6 ? pc.xy / pc.w : cur_ndc + g_jit.zw - g_jit.xy;
	const float2 stat_ndc = ps.w > 1e-6 ? ps.xy / ps.w : prev_ndc;
	const float2 mv_ndc = (prev_ndc - g_jit.zw) - (cur_ndc - g_jit.xy);
	const float2 mv = float2(mv_ndc.x * 0.5 * g_size.x, -mv_ndc.y * 0.5 * g_size.y);
	const float obj = length((prev_ndc - stat_ndc) * 0.5 * g_size.xy);
	if (cls == 2 && obj > 0.05) cls = 3;
	if (character) cls = 5;
	g_mv[px] = float4(mv, cls, obj);
	if (sample)
	{
		stat_add(8, 1);
		stat_add(cls == 0 ? 9 : cls == 1 ? 10 : cls == 2 ? 11 : cls == 3 ? 12 : cls == 4 ? 13 : 14, 1);
		stat_add(15, (uint)min(length(mv) * 16, 65535.0));
		stat_add(17, (uint)min(obj * 16, 65535.0));
	}
}
