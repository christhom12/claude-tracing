// The detail map: the surfaces FC6 draws, at full detail, kept in the world (FC6's ray tracing scene has coarser stand-ins, and no
// grass). A hash of cells of 2.5 cm, each with a small piece of plane: a point and the flat normal there. Written from every
// frame's depth (detail_put, a quarter of the pixels near the camera), read by short rays from any side, on screen or not.
// Blocks of 20 cm know which of their 8 layers along x, y and z hold any, so rays cross empty air in few steps. Moving things aren't in it: the entity scene has them.
// Grass and leaves (FC6's stencil marks them) are too thin for pieces of plane, and their normals point up, not out: each of their cells is
// a ball of LEAF radius where the blade was seen; along a blade they make a stalk. They sway: where the camera looks, old ones go.
// Lives behind the radiance cache in the same buffer. Needs before the include: DETAIL_BUF, DETAIL_FRAME; after it: detail_air, detail_dist.
static const uint DETAIL_AT = (1u << 20) * 32, DETAIL_SLOTS = 1u << 22;   // x 8 bytes
// Behind it, for grass and leaves only: bricks of 4x4x4 cells, a bit per cell that holds some. No key: two in one place only cost a look too many.
static const uint BRICK_AT = (1u << 20) * 64, BRICKS = 1u << 20;
static const float DCELL = 0.025, DETAIL_FAR = 14, LEAF_FAR = 20, LEAF = 0.011;
static bool d_leaf_hit = false;   // the last ray ended on grass or a leaf
float detail_air(float3 p);   // how far behind this point the picture ends: above 0 it looks through it, below 0 something hides it; -1e9: not in the picture
float detail_dist(float3 p);  // from the camera
uint d_mix(uint x) { x ^= x >> 16; x *= 0x7feb352d; x ^= x >> 15; x *= 0x846ca68b; x ^= x >> 16; return x; }
uint2 d_key(int3 c, uint big)   // place in the table; 20 bits to tell others apart
{
	const uint h = d_mix((uint)c.x * 73856093u ^ d_mix((uint)c.y * 19349663u ^ d_mix((uint)c.z * 83492791u + big)));
	return uint2(h & (DETAIL_SLOTS - 1), d_mix(h ^ ((uint)c.x + (uint)c.y * 7919u + (uint)c.z * 104729u)) >> 12);
}
uint d_now() { return (DETAIL_FRAME >> 3) & 4095; }
uint d_age(uint v) { return (d_now() - v) & 4095; }            // in 8 frames
bool d_load(int3 c, uint big, out uint2 v, out uint at)
{
	const uint2 k = d_key(c, big); at = DETAIL_AT + k.x * 8;
	v = DETAIL_BUF.Load2(at);
	return v.y != 0 && (v.x >> 12) == k.y && d_age(v.x) < 2000;
}
uint d_brick(int3 k) { return BRICK_AT + (d_mix((uint)k.x * 73856093u ^ d_mix((uint)k.y * 19349663u ^ d_mix((uint)k.z * 83492791u + 5))) & (BRICKS - 1)) * 8; }
uint d_bit(int3 c) { return (c.x & 3) | (c.y & 3) << 2 | (c.z & 3) << 4; }
float2 d_oct(float3 n) { n /= abs(n.x) + abs(n.y) + abs(n.z); const float2 e = n.z >= 0 ? n.xy : (1 - abs(n.yx)) * select(n.xy >= 0, 1.0, -1.0); return e * 0.5 + 0.5; }
float3 d_unoct(float2 e) { e = e * 2 - 1; float3 n = float3(e, 1 - abs(e.x) - abs(e.y)); const float t = saturate(-n.z); n.xy += select(n.xy >= 0, -t, t); return normalize(n); }
// The block around a cell knows the layers it lies in
void d_mark(int3 c, uint big, bool leaf, out uint2 v, out uint at)
{
	const int3 b = c >> 3; const uint3 in_b = (uint3)(c & 7); const uint bits = 1u << in_b.x | 256u << in_b.y | 65536u << in_b.z | (leaf ? 1u << 24 : 0);   // bit 24: there are leaves
	if (!d_load(b, big, v, at))
	{
		DETAIL_BUF.Store2(at, uint2(d_key(b, big).y << 12 | d_now(), bits));
		[unroll] for (int i = 0; i < 8; ++i) DETAIL_BUF.Store2(d_brick(b * 2 + int3(i & 1, i >> 1 & 1, i >> 2)), uint2(0, 0));
		return;
	}   // (bits lost to another pixel's store come back next time)
	if ((v.y & bits) != bits) { uint was; DETAIL_BUF.InterlockedOr(at + 4, bits, was); }
	const uint br = d_brick(c >> 2), bit = d_bit(c); uint old;
	if (leaf && !(DETAIL_BUF.Load(br + (bit >> 5) * 4) >> (bit & 31) & 1)) DETAIL_BUF.InterlockedOr(br + (bit >> 5) * 4, 1u << (bit & 31), old);
	if (d_age(v.x) > 8) DETAIL_BUF.Store(at, d_key(b, big).y << 12 | d_now());
}
bool d_in(uint bits, int3 c) { const uint3 l = (uint3)(c & 7); return (bits >> l.x) & (bits >> (8 + l.y)) & (bits >> (16 + l.z)) & 1; }
void detail_put(float3 p, float3 n, bool leaf)
{
	const int3 c = int3(floor(p / DCELL)); uint2 v; uint at;
	d_mark(c, 1, leaf, v, at);
	// (what is there stays for a while: rewritten every frame it would shimmer)
	if (d_load(c, 0, v, at) && d_age(v.x) < (leaf ? 1u : 3u) && (v.y >> 31) == (leaf ? 1u : 0u) && (leaf || dot(d_unoct(float2(v.y >> 7 & 255, v.y >> 15 & 255) / 255.0), n) > 0.8)) return;
	const uint3 f = (uint3)clamp((p / DCELL - c) * 32, 0, 31); const uint2 o = (uint2)(d_oct(n) * 255 + 0.5);
	uint2 k = d_key(c, 0);
	DETAIL_BUF.Store2(at, uint2(k.y << 12 | d_now(), 1u | (f.x & 3) << 1 | o.x << 7 | o.y << 15 | (f.y >> 1 & 15) << 23 | (f.z >> 1 & 15) << 27 | (f.x >> 2 & 7) << 3 | (f.z & 1) << 6 | (leaf ? 0x80000000u : 0)));
}
// The surface piece of a cell along a ray: how far, or -1
// only: leaves and grass, nothing else
float d_piece(int3 c, float3 o, float3 d, float lo, float hi, bool only)
{
	uint2 v; uint at;
	if (!d_load(c, 0, v, at)) return -1;
	const uint y = v.y; const bool leaf = y >> 31;
	if (only && !leaf) return -1;
	const float3 f = float3(y >> 1 & 31, (y >> 23 & 15) * 2 + 0.5, (y >> 27 & 15) * 2 + (y >> 6 & 1)) + 0.5;
	const float3 n = d_unoct(float2(y >> 7 & 255, y >> 15 & 255) / 255.0), p = (c + f / 32) * DCELL;
	if (leaf)
	{
		const float m = dot(p - o, d); const float3 off = o + d * m - p;
		if (dot(off, off) > LEAF * LEAF || m < max(lo, 0.04) || m > hi) return -1;
		// A blade sways through many cells: one the picture doesn't show there any more is taken out, else a lawn fills up until no light gets through
		const float air = detail_air(p), age = d_age(v.x);
		if (air > -1e8 && (air > 0.06 + 0.01 * detail_dist(p) || (age > 4 && air > -0.03) || age > 60))
		{
			uint was; DETAIL_BUF.Store(at + 4, 0); const uint bit = d_bit(c); DETAIL_BUF.InterlockedAnd(d_brick(c >> 2) + (bit >> 5) * 4, ~(1u << (bit & 31)), was);
			return -1;
		}
		d_leaf_hit = true; return m;
	}
	const float k = dot(d, n); if (abs(k) < 0.03) return -1;
	const float t = dot(p - o, n) / k;
	if (t < lo || t > hi || (k > 0 && t < 0.04)) return -1;   // (from behind: the underside of a leaf, but not the ground we stand on)
	const float3 h = abs(o + d * t - (c + 0.5) * DCELL);
	if (max(h.x, max(h.y, h.z)) > DCELL * 0.65) return -1;
	// Gone, or older than the picture's: FC6 swaps its terrain for a coarser or finer one, and what is left of the last one hangs over it
	const float3 x = o + d * t; const float air = detail_air(x), far = detail_dist(x);
	if (air > 0.06 + 0.01 * far || (d_age(v.x) > 12 && air > 0.012 + 0.004 * far)) return -1;
	d_leaf_hit = false; return t;
}
// The first surface piece along a ray; tmax if there is none
float detail_ray(float3 o, float3 d, float tmin, float tmax)
{
	const float3 inv = 1 / select(abs(d) < 1e-6, 1e-6, d), s = sign(inv); const int3 st = int3(s);
	const float B = DCELL * 8;
	int3 b = int3(floor((o + d * tmin) / B)); float3 tb = ((b + max(s, 0)) * B - o) * inv; float t = tmin;
	[loop] for (uint i = 0; i < 64 && t < tmax; ++i)
	{
		const float out_b = min(min(tb.x, min(tb.y, tb.z)), tmax);
		uint2 v; uint at;
		if (d_load(b, 1, v, at))
		{
			int3 c = clamp(int3(floor((o + d * (t + 1e-5)) / DCELL)), b * 8, b * 8 + 7); float3 tc = ((c + max(s, 0)) * DCELL - o) * inv; float u = t;
			[loop] for (uint j = 0; j < 26 && u < out_b; ++j)
			{
				if (d_in(v.y, c)) { const float h = d_piece(c, o, d, tmin, tmax, false); if (h >= 0) return h; }
				u = min(tc.x, min(tc.y, tc.z));
				if (tc.x <= u) { c.x += st.x; tc.x += abs(inv.x) * DCELL; } else if (tc.y <= u) { c.y += st.y; tc.y += abs(inv.y) * DCELL; } else { c.z += st.z; tc.z += abs(inv.z) * DCELL; }
			}
		}
		t = out_b;
		if (tb.x <= t) { b.x += st.x; tb.x += abs(inv.x) * B; } else if (tb.y <= t) { b.y += st.y; tb.y += abs(inv.y) * B; } else { b.z += st.z; tb.z += abs(inv.z) * B; }
	}
	return tmax;
}

// The same for grass and leaves only. One loop, empty bricks in one step: rays of a group stay together, and only cells that hold a blade are read.
float detail_leaf(float3 o, float3 d, float tmin, float tmax)
{
	const float3 inv = 1 / select(abs(d) < 1e-6, 1e-6, d), up = max(sign(inv), 0);
	float t = tmin; int3 bk = 0x7fffffff; uint2 m = 0;
	[loop] for (uint i = 0; i < 72 && t < tmax; ++i)
	{
		const int3 c = int3(floor((o + d * (t + 1e-4)) / DCELL)), k = c >> 2;
		if (any(k != bk)) { bk = k; m = DETAIL_BUF.Load2(d_brick(k)); }
		const bool none = !(m.x | m.y); const uint bit = d_bit(c);
		if (!none && ((bit < 32 ? m.x : m.y) >> (bit & 31) & 1)) { const float h = d_piece(c, o, d, tmin, tmax, true); if (h >= 0) return h; }
		const float3 e = ((none ? float3((k + up) * 4) : float3(c + up)) * DCELL - o) * inv;
		t = max(min(e.x, min(e.y, e.z)), t + 1e-4);
	}
	return tmax;
}

// Is there anything above a surface within reach? From the layers the blocks around know of. False: no short ray can hit a piece.
// bits: what those blocks hold, from a (the lowest) on, for detail_short.
bool detail_near(float3 p, float3 n, float reach, out int3 a, out uint bits[8])
{
	bool any_ = false;
	const float B = DCELL * 8; a = int3(floor((p - reach) / B)); const int3 z = int3(floor((p + reach) / B));
	[unroll] for (int i = 0; i < 8; ++i)   // (reach is less than a block: two along each axis are enough)
	{
		const int3 b = int3(i & 1 ? z.x : a.x, i & 2 ? z.y : a.y, i & 4 ? z.z : a.z);
		bits[i] = 0;
		if ((i & 1 && z.x == a.x) || (i & 2 && z.y == a.y) || (i & 4 && z.z == a.z)) continue;
		uint2 v; uint at; if (!d_load(b, 1, v, at)) continue;
		bits[i] = v.y;
		const uint3 m = uint3(v.y & 255, v.y >> 8 & 255, v.y >> 16 & 255);
		const float3 lo = b * B + firstbitlow(m) * DCELL, hi = b * B + (firstbithigh(m) + 1) * DCELL;
		if (dot(select(n > 0, hi, lo) - p, n) > DCELL * 1.1) any_ = true;
	}
	return any_;
}
// detail_ray for a ray that stays within the reach given to detail_near
float detail_short(float3 o, float3 d, float tmin, float tmax, int3 a, uint bits[8])
{
	const float3 inv = 1 / select(abs(d) < 1e-6, 1e-6, d), s = sign(inv); const int3 st = int3(s);
	int3 c = int3(floor((o + d * tmin) / DCELL)); float3 tc = ((c + max(s, 0)) * DCELL - o) * inv; float u = tmin;
	[loop] for (uint j = 0; j < 20 && u < tmax; ++j)
	{
		const int3 k = clamp((c >> 3) - a, 0, 1);
		if (d_in(bits[k.x + k.y * 2 + k.z * 4], c)) { const float h = d_piece(c, o, d, tmin, tmax, false); if (h >= 0) return h; }
		u = min(tc.x, min(tc.y, tc.z));
		if (tc.x <= u) { c.x += st.x; tc.x += abs(inv.x) * DCELL; } else if (tc.y <= u) { c.y += st.y; tc.y += abs(inv.y) * DCELL; } else { c.z += st.z; tc.z += abs(inv.z) * DCELL; }
	}
	return tmax;
}
