// FC6 RTGI: the "ReSTIR PT Enhanced" option for the GI, our own implementation of
//   D. Lin, M. Kettunen, C. Wyman: ReSTIR PT Enhanced: Algorithmic Advances for Faster and More Robust ReSTIR Path
//   Tracing. Proc. ACM Comput. Graph. Interact. Tech. 9(1), 2026.
// on top of p1_gi.hlsl (candidates, light lookups, entities, weapon). gi_initial (built with GI_PT) draws the
// candidates: the pixel's own ray, bright surfaces, fire. They share one reservoir.
//
//   pt_temporal   last frame's path is moved to this pixel and back (hybrid shift), weights by generalised balance
//                 heuristic; the history's cap falls where one sample has spread (duplication map); a pixel that was
//                 covered last frame looks where the surface beside what covered it was (dual motion vectors)
//   pt_shift      each pixel moves its path to N partners. Partners are mutual (reuse textures), so a partner's
//                 result is what this pixel needs too: half the rays of ordinary spatial reuse
//   pt_combine    pairwise MIS over own path and partners'. Colour = the sum of all weighted paths, not only the
//                 chosen one's (less colour noise). The chosen one is next frame's history
//   pt_dup        share of the 17x17 neighbourhood that holds the same sample
//
// Moving a path from one pixel to another (shift_path): connect to the same light point where the footprint of the ray that
// found it is large enough (it would have been found from next door too), otherwise repeat the same random numbers there
// (a new ray). Bright surfaces and fire are always connected to.
//
// Differences to the paper, because of what FC6 shows us: a path's light comes from last frame's picture or the world
// cache, which hold every further bounce, so its second vertex always ends it; first hits are taken as diffuse (the glossy
// part is FC6's reflections + refl_trace); the direct light of the sun and of lamps stays FC6's. A hit's normal is only known
// on screen and on moving things; elsewhere the change of angle at the far end is left out when connecting.
#define GI_PT
#include "p1_gi.hlsl"

RWTexture2D<uint2> g_shift[3] : register(u24);   // pt_shift: x = light of this pixel's path at the partner (3 x 8 bits, exponent), y = Jacobian | ray length if repeated (halves)
RWTexture2D<float> g_dup : register(u27);        // pt_dup
ByteAddressBuffer g_reuse : register(t9);        // reuse textures, one after the other: offset to the partner, 2 x int8 in 16 bits

static const uint NONE = 0xffffffff;
static const uint REUSE_N[3] = { 254, 230, 210 };
static const uint REUSE_AT[3] = { 0, 254 * 254 * 2, (254 * 254 + 230 * 230) * 2 };

struct path { float3 xs, L; float W, M; uint id, nx, u, kind; };
struct place { surface s; float3 p, n; float dist0; int2 px; bool ready; };   // where a path starts

path load_path(uint set, int2 g)
{
	const float4 a = g_resA[set][g], b = g_resB[set][g]; const uint4 c = g_resC[set][g];
	path r; r.xs = a.xyz; r.W = a.w; r.L = b.rgb; r.M = b.a; r.id = c.x; r.nx = c.y; r.u = c.z; r.kind = c.w;
	return r;
}
float3 unpack_n(uint v) { return oct_decode(float2(v & 65535, v >> 16) / 65535.0); }
place place_at(int2 g, float4 geo)
{
	place a;
	const int2 px = grid_px(g);
	const float3 pic = world_pos(float2(px) + 0.5, geo.z);
	a.n = oct_decode(geo.xy); a.dist0 = length(pic - g_cam_pos.xyz);
	a.px = px; a.ready = shows_ent(px) || held_px(px);
	if (a.ready) a.s = surface_at(px, pic, a.n, a.dist0);
	else { a.s.o = a.s.p = pic; a.s.ng = a.n; a.s.ent = a.s.held = false; }
	a.p = a.s.p;
	return a;
}
// FC6's world: where its rays start takes five more looks at the depth. Only for those that trace one.
void settle(inout place a)
{
	if (a.ready) return;
	a.ready = true; a.s.ng = flat_normal(a.px, a.p, a.n); a.s.o = seat(a.px, a.p + a.s.ng * (0.02 + 0.002 * a.dist0), a.s.ng, a.dist0);
}
// What reaches the surface along a path, its albedo left out
float3 light_of(float3 n, float3 p, float3 xs, float3 L) { return abs(L) * (geom(n, p, xs, L) / PI); }

// Is the light point connected to, or found again by a ray? Equation 5 of the paper for a diffuse first hit.
bool connects(float3 p, float3 n, float3 xs, uint nx, uint kind)
{
	if (!(kind & 1) || (kind & 2)) return true;   // aimed at, not found by a ray | sky: the same direction
	// The paper divides by the angles at both ends, so short hops at a flat angle count as long ones. On bumpy ground the hop is
	// then 100 x shorter next door and its weight 100 x larger: without the angles only hops of a few cm at arm's length remain.
	const float3 v = xs - p; const float r2 = max(dot(v, v), 1e-8);
	const float3 w = g_cam_pos.xyz - p; const float d2 = dot(w, w), c0 = max(dot(n, w) / sqrt(max(d2, 1e-8)), 0.2);
	return r2 * PI >= 0.02 / 100 * 4 * PI * d2 / c0;
}

// Moves a path that starts at (p, n) to the place b. Returns its light there (0 = it can't go there), j = how much the
// directions were spread by it, x = where its light comes from there; len = length of the ray if one was repeated.
float3 shift_path(path a, float3 p, float3 n, place b, bool known, inout uint seed, out float j, out float3 x, out uint nx, out float len)
{
	x = a.xs; nx = a.nx; j = 0; len = 0;
	if (connects(p, n, a.xs, a.nx, a.kind))
	{
		const float3 F = light_of(b.n, b.p, a.xs, a.L);
		if (lum(F) <= 0 || !connects(b.p, b.n, a.xs, a.nx, a.kind)) return 0;
		j = 1;
		if (!is_fx(a.L) && !(a.kind & 2))
		{
			const float3 v0 = p - a.xs, v1 = b.p - a.xs; const float d0 = max(dot(v0, v0), 1e-8), d1 = max(dot(v1, v1), 1e-8);
			j = d0 / d1;
			if (nx != NONE)
			{
				const float3 m = unpack_n(nx); const float c0 = dot(m, v0) / sqrt(d0), c1 = dot(m, v1) / sqrt(d1);
				if (c0 * c1 <= 0) { j = 0; return 0; }
				j *= abs(c1) / max(abs(c0), 0.04);   // seen from the side, its weight next door would be up to 100 x: light that feeds on itself
			}
		}
		if (known) return F;
		settle(b);
		if (blocked(b.s, a.xs, b.dist0, is_fx(a.L), seed)) return 0;
		return F;
	}
	settle(b);
	const float3 d = cosine_dir(b.n, float2(a.u & 65535, a.u >> 16) / 65535.0, b.s);
	float3 L; float tr; bool card; uint k2;
	first_hit(b.s, d, b.dist0, false, seed, x, L, tr, card, nx, k2);
	len = tr;
	if (lum(L) <= 0 || connects(b.p, b.n, x, nx, 1 | k2)) return 0;   // the way back would be another one
	j = 1;   // the same two numbers: the same angle to the normal, the same density
	return light_of(b.n, b.p, x, L);
}

// How much more densely paths that start at (p, n) have light at a path's end than those from (p2, n2): the other way of shift_path's j
float spread(path a, float3 p, float3 n, float3 p2, float3 n2)
{
	if (is_fx(a.L) || (a.kind & 2)) return 1;
	const float3 v0 = p - a.xs, v1 = p2 - a.xs; const float d0 = max(dot(v0, v0), 1e-8), d1 = max(dot(v1, v1), 1e-8);
	if (!connects(p, n, a.xs, a.nx, a.kind)) return 1;
	float j = d0 / d1;
	if (a.nx != NONE) { const float3 m = unpack_n(a.nx); const float c0 = dot(m, v0) / sqrt(d0), c1 = dot(m, v1) / sqrt(d1); j *= c0 * c1 > 0 ? abs(c1) / max(abs(c0), 0.04) : 0; }
	return min(j, 1e6);
}

float pt_temporal_px(int2 g)
{
	if (off_grid(g)) return 0;
	const float4 geo = g_geo[0][g];
	if (geo.w == 0) { g_resA[0][g] = 0; g_resB[0][g] = 0; g_resC[0][g] = 0; return 0; }
	const int2 px = grid_px(g);
	const place b = place_at(g, geo);
	const float3 pic = world_pos(float2(px) + 0.5, geo.z);
	uint seed = hash(g.x * 7 + g.y * 131071u) ^ hash(g_info.x + 12345u);

	path s; { const float4 a = g_tmpA[g], c = g_tmpB[g]; const uint4 k = g_resC[0][g]; s.xs = a.xyz; s.W = a.w; s.L = c.rgb; s.M = c.a; s.id = k.x; s.nx = k.y; s.u = k.z; s.kind = k.w; }
	const float jump = s.M; s.M = 1;
	float ps = lum(light_of(b.n, b.p, s.xs, s.L));

	int2 q = -1; bool found = false, elsewhere = false;
	if (g_info.z & 1)
	{
		const float4 pc = mul(g_prev_view_proj, float4(moved(px) ? pic + g_entmv[px].xyz : pic, 1));
		const float3 ndc = pc.xyz / max(pc.w, 1e-4);
		const float2 uv = float2(ndc.x * 0.5 + 0.5, 0.5 - ndc.y * 0.5);
		if (pc.w > 1e-4 && all(uv >= 0) && all(uv < 1))
		{
			q = min(int2(uv * g_grid.xy), int2(g_grid.xy) - 1);
			const float4 g2 = g_geo[1][q];
			found = g2.w > 0 && dot(b.n, oct_decode(g2.xy)) > 0.5 && abs(ndc.z / g2.z - 1) < 0.05;
			if (!found && g2.w > 0 && g2.z > ndc.z * 1.05)
			{
				// something nearer covered it. Where is that now? The surface beside it has moved by as much.
				int2 at = q;
				if (g2.w < 1.5)
				{
					const float4 w = mul(g_prev_inv, float4((q.x + 0.5) / g_grid.x * 2 - 1, 1 - (q.y + 0.5) / g_grid.y * 2, g2.z, 1));
					const float4 now = mul(g_view_proj, float4(w.xyz / w.w, 1));
					if (now.w > 1e-4) at = int2(float2(now.x / now.w * 0.5 + 0.5, 0.5 - now.y / now.w * 0.5) * g_grid.xy);
				}
				q = g + (q - at);
				if (all(q >= 0) && !off_grid(q)) { const float4 g3 = g_geo[1][q]; found = g3.w > 0 && dot(b.n, oct_decode(g3.xy)) > 0.7 && abs(ndc.z / g3.z - 1) < 0.1; elsewhere = found; }
			}
		}
	}
	path p = (path)0; float3 pp = b.p, pn = b.n; float was = 0;   // last frame's path, where it started, how bright it was there
	if (found)
	{
		p = load_path(1, q); p.L *= expo_step();
		const float4 g2 = g_geo[1][q];
		pn = oct_decode(g2.xy);
		if (g2.w < 1.5 && !b.s.held)
		{
			const float4 w = mul(g_prev_inv, float4((q.x + 0.5) / g_grid.x * 2 - 1, 1 - (q.y + 0.5) / g_grid.y * 2, g2.z, 1));
			pp = w.xyz / w.w;
		}
		if (is_fx(p.L)) p.L = fx_now(p.xs, p.L, pp);
		const float cap = g_pt.y > 0 ? lerp(g_params.z, min(g_params.z, 1), pow(g_dup[q], 0.1)) : g_params.z;
		p.M = min(p.M, lerp(cap, min(cap, 0.2), max(jump, quake())));
		float3 Ln;   // the light may have gone or come since: take what is there now
		if (p.W > 0 && !is_fx(p.L) && prev_radiance(p.xs, Ln))
		{
			Ln = through(pp, p.xs, Ln);
			const float a = lum(p.L), c = lum(Ln), k = min(a, c) / max(max(a, c), 1e-9);
			if (k < 0.5)
			{
				// Gone dark: M stays (if it depended on which sample a pixel holds, those that hold another one would count too
				// much). Lit up: this path was chosen for a dim light, so rarely, and its W is as large as that chance was small.
				// Times the new light it would be a blotch that is passed on for seconds; fresh samples find the new light.
				if (c > a) p.M *= saturate(4 * k) * k;
				p.L = Ln;
			}
		}
		was = p.W > 0 ? lum(light_of(pn, pp, p.xs, p.L)) : 0;
	}
	float wp = 0, pnow = 0;
	if (p.M > 0 && was > 0)
	{
		float j, len; float3 x; uint nx;
		// The same point of the standing world as last frame, whose light was seen to arrive: looked at again every second frame
		const bool known = ((g.x ^ g.y ^ g_info.x) & 1) && !elsewhere && !b.s.ent && !is_fx(p.L) && length(pp - b.p) < 0.002 * b.dist0;
		const float3 F = shift_path(p, pp, pn, b, known, seed, j, x, nx, len);
		pnow = lum(F);
		if (pnow > 0 && j > 0)
		{
			const float there = p.M * was / j;
			wp = there / (there + pnow) * pnow * p.W * j;
			if (len > 0) { p.L = F * PI / max(geom(b.n, b.p, x, p.L), 1e-4); p.xs = x; p.nx = nx; }
		}
		// It doesn't arrive here any more: M stays, its light counts as 0 (dropping it would make the rest too bright)
	}
	float wc = 0;
	if (ps > 0)
	{
		// how likely last frame's pixel was to have this path too
		float there = 0;
		// the same point of the surface, unless it was covered: then another one, which may not see that light
		surface o; o.o = seat(px, pp + pn * (0.02 + 0.002 * b.dist0), pn, b.dist0); o.ng = pn; o.p = pp; o.ent = o.held = false; o.leaf = b.s.leaf;
		if (p.M > 0 && !(elsewhere && (b.s.ent || blocked(o, s.xs, b.dist0, is_fx(s.L), seed))))
		{
			there = p.M * lum(light_of(pn, pp, s.xs, s.L)) * spread(s, b.p, b.n, pp, pn);
		}
		wc = ps / (ps + there) * ps * s.W;
		// a path far brighter than what this pixel has known (a gap in the leaves): no more than 8 x
		if (wp > 0) { const float most = lerp(8, 10000, jump) * pnow * p.W; if (ps * s.W > most) wc *= most / (ps * s.W); }
	}
	const float M = 1 + p.M, sum = wc + wp;
	if (wp > 0 && rnd(seed) * sum < wp) { s = p; ps = pnow; }
	g_resA[0][g] = float4(s.xs, ps > 0 ? sum / ps : 0);
	g_resB[0][g] = float4(s.L, M);
	g_resC[0][g] = uint4(ps > 0 ? s.id : 0, s.nx, s.u, s.kind);
	return ps > 0 ? sum : 0;
}
[numthreads(8, 8, 1)]
void pt_temporal(uint3 id : SV_DispatchThreadID, uint gi : SV_GroupIndex)
{
	const int2 g = int2(id.xy);
	const float k = calm(gi, pt_temporal_px(g));
	if (k < 1) g_resA[0][g].w *= k;
}

// ---- partners ----------------------------------------------------------------------------------------------
// Each frame the reuse textures are mirrored, turned and moved at random, the same for every pixel.
int2 partner(int2 g, uint k)
{
	const int n = (int)REUSE_N[k];
	const uint h = hash(g_info.x * 3 + k + 1);
	int2 t = h & 1 ? g.yx : g;
	const int2 m = int2(h & 2 ? -1 : 1, h & 4 ? -1 : 1);
	t = t * m + int2((h >> 4) % n, (h >> 16) % n);
	t = ((t % n) + n) % n;
	const uint a = REUSE_AT[k] + (t.y * n + t.x) * 2, v = g_reuse.Load(a & ~3u) >> ((a & 2) * 8);
	int2 d = int2((int)(v << 24) >> 24, (int)(v << 16) >> 24) * m;
	return g + (h & 1 ? d.yx : d);
}
bool alike(float4 a, float4 b)   // the same answer both ways
{
	return a.w > 0 && b.w == a.w && dot(oct_decode(a.xy), oct_decode(b.xy)) > 0.7 && abs(a.z - b.z) < 0.1 * max(a.z, b.z);
}

uint pack_light(float3 c)
{
	const int e = clamp((int)ceil(log2(max(c.r, max(c.g, c.b)) * 1.002)), -126, 127);
	const uint3 m = (uint3)(saturate(c * exp2(-e)) * 255 + 0.5);
	return m.r | m.g << 8 | m.b << 16 | (uint)(e + 127) << 24;
}
float3 colour_of(uint v) { return v ? float3(v & 255, (v >> 8) & 255, (v >> 16) & 255) / 255 * exp2((int)(v >> 24) - 127) : 0; }
float bright_of(uint2 v) { return lum(colour_of(v.x)); }

[numthreads(8, 8, 1)]
void pt_shift(uint3 id : SV_DispatchThreadID)
{
	const int2 g = int2(id.xy);
	if (off_grid(g)) return;
	const float4 geo = g_geo[0][g];
	const path s = load_path(0, g);
	uint seed = hash(g.x * 31 + g.y * 8191u) ^ hash(g_info.x + 999u);
	float3 p = 0;
	if (geo.w > 0 && s.W > 0) p = true_pos(grid_px(g), world_pos(float2(grid_px(g)) + 0.5, geo.z));
	for (uint k = 0; k < (uint)g_pt.x; ++k)
	{
		uint2 o = 0;
		const int2 q = partner(g, k);
		if (geo.w > 0 && s.W > 0 && all(q >= 0) && !off_grid(q) && any(q != g))
		{
			const float4 g2 = g_geo[0][q];
			if (alike(geo, g2))
			{
				float j, len; float3 x; uint nx;
				const float3 F = shift_path(s, p, oct_decode(geo.xy), place_at(q, g2), false, seed, j, x, nx, len);
				const float l = lum(F);
				if (l > 0 && j > 0)
				{
					o = uint2(pack_light(F), f32tof16(min(j, 65000)) | f32tof16(min(len, 65000)) << 16);
				}
			}
		}
		g_shift[k][g] = o;
	}
}
[numthreads(8, 8, 1)]
void pt_combine(uint3 id : SV_DispatchThreadID)
{
	const int2 g = int2(id.xy);
	if (off_grid(g)) return;
	const float4 geo = g_geo[0][g];
	g_geo[1][g] = geo;
	if (geo.w == 0) { g_tmpA[g] = 0; g_resA[1][g] = 0; g_resB[1][g] = 0; g_resC[1][g] = 0; return; }
	const int2 px = grid_px(g);
	const float3 n = oct_decode(geo.xy), p = true_pos(px, world_pos(float2(px) + 0.5, geo.z));
	uint seed = hash(g.x * 17 + g.y * 65539u) ^ hash(g_info.x + 4321u);
	path s = load_path(0, g);
	const float3 Fs = s.W > 0 ? light_of(n, p, s.xs, s.L) : 0;
	float ps = lum(Fs);

	int2 q[3]; float m[3]; float others = 0; uint N = (uint)g_pt.x, k;
	[unroll] for (k = 0; k < 3; ++k)
	{
		q[k] = partner(g, k); m[k] = 0;
		if (k < N && all(q[k] >= 0) && !off_grid(q[k]) && any(q[k] != g) && alike(geo, g_geo[0][q[k]])) m[k] = g_resB[0][q[k]].a;
		others += m[k];
	}
	const float all_ = s.M + others;
	float mc = s.M / all_, sum = 0, pbest = ps; float3 col = 0;
	path best = s; int from = -1; uint2 vb = 0;
	[loop] for (k = 0; k < N; ++k)
	{
		if (m[k] <= 0) continue;
		const uint2 mine = g_shift[k][g];
		mc += m[k] / all_ * (ps > 0 ? s.M * ps / (s.M * ps + others * bright_of(mine) * f16tof32(mine.y)) : 0);
		const uint2 v = g_shift[k][q[k]];
		const float3 cv = colour_of(v.x); const float l = lum(cv), j = f16tof32(v.y);
		if (l <= 0 || j <= 0) continue;
		const float4 oa = g_resA[0][q[k]]; const float3 oL = g_resB[0][q[k]].rgb;
		const float there = others * lum(light_of(oct_decode(g_geo[0][q[k]].xy), true_pos(grid_px(q[k]), world_pos(float2(grid_px(q[k])) + 0.5, g_geo[0][q[k]].z)), oa.xyz, oL)) / j;
		const float w = m[k] / all_ * there / (there + s.M * l) * oa.w * j;
		col += w * cv;
		sum += w * l;
		if (rnd(seed) * sum < w * l) { pbest = l; from = k; vb = v; }
	}
	if (ps > 0)
	{
		const float w = mc * s.W;
		col += w * Fs; sum += w * ps;
		if (rnd(seed) * sum < w * ps) { best = s; pbest = ps; from = -1; }
	}
	if (from >= 0) best = load_path(0, q[from]);
	if (from >= 0 && (vb.y >> 16))   // its ray was repeated here: where it went
	{
		const float far = length(world_pos(float2(px) + 0.5, geo.z) - g_cam_pos.xyz);
		surface sf = surface_at(px, world_pos(float2(px) + 0.5, geo.z), n, far); if (!sf.ent) sf.o = seat(px, sf.o, sf.ng, far);
		const float3 d = cosine_dir(n, float2(best.u & 65535, best.u >> 16) / 65535.0, sf);
		best.xs = sf.o + d * f16tof32(vb.y >> 16); best.nx = NONE;
		best.L = colour_of(vb.x) * PI / max(geom(n, p, best.xs, 1), 0.01);
	}
	if (any(col != col) || any(col < 0)) col = 0;
	g_resA[1][g] = float4(best.xs, pbest > 0 ? sum / pbest : 0);
	g_resB[1][g] = float4(best.L, s.M);
	g_resC[1][g] = uint4(pbest > 0 ? best.id : 0, best.nx, best.u, best.kind);
	g_tmpA[g] = float4(col, min(length(best.xs - p), 1000));   // gi_upsample takes it from here
}

// For every 2x2 pixels: how much of their surroundings (17x17, every second pixel each way) holds the same sample
// The looks of neighbours are the same ones: a group fetches its 16x16 once
groupshared uint gs_id[256];
[numthreads(8, 8, 1)]
void pt_dup(uint3 id : SV_DispatchThreadID, uint3 gid : SV_GroupID, uint gi : SV_GroupIndex)
{
	[unroll] for (uint k = 0; k < 4; ++k) { const uint i = gi * 4 + k; gs_id[i] = g_resC[1][int2(gid.xy) * 16 - 8 + int2(i & 15, i >> 4) * 2].x; }   // off the texture reads 0
	GroupMemoryBarrierWithGroupSync();
	const int2 g = int2(id.xy) * 2, c = int2(gi & 7, gi >> 3);
	if (off_grid(g)) return;
	const uint me = gs_id[(c.y + 4) * 16 + c.x + 4];
	float n = 0;
	if (me)
		[loop] for (int y = 0; y <= 8; ++y)
			[loop] for (int x = 0; x <= 8; ++x)
				n += gs_id[(c.y + y) * 16 + c.x + x] == me ? 1 : 0;
	const float d = saturate((n - 1) / 80);
	g_dup[g] = d; g_dup[g + int2(1, 0)] = d; g_dup[g + int2(0, 1)] = d; g_dup[g + int2(1, 1)] = d;
}
