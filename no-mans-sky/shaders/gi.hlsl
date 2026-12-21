// Bounce light and reflections. P.gi_mode: 1 one bounce and the denoiser alone, 2 ReSTIR GI, 3 ReSTIR PT Enhanced (after Lin, Kettunen, Wyman 2026).
//   STORE    the picture goes into the light store, and the store moves on by a frame
//   INITIAL  a ray per pixel                                   SHIFT    ReSTIR PT: each path is moved to its partners
//   TEMPORAL joined with last frame's                          COMBINE  ReSTIR PT: weighed against the partners' paths
//   SPATIAL  ReSTIR GI: joined with the neighbours'            DUP      ReSTIR PT: where one sample has spread too far
//   SHINE    fire, sparks, beams, engines: one ray to one of them
//   REFLECT  reflections       GATHER / SMOOTH  denoiser       ADD      into the picture, in place of the game's own share
#include "gi.hlsli"
#include "glow.hlsli"
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float4> light;
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;
[[vk::binding(12, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> out2;

// Found by a ray that is wide enough there: a neighbour would have found it too, so it may be connected to. Else the ray is repeated with the same random numbers.
bool connects(float3 p, float3 n, path r)
{
	if (r.kind != 1) return true;
	float3 v = r.xs - p, w = eye() - p; float d2 = dot(w, w), c = max(dot(n, w) / sqrt(max(d2, 1e-8)), 0.2); return dot(v, v) * PI >= 0.02 / 100 * 4 * PI * d2 / c;
}
// how much the directions are spread when the light is connected to from b instead of a
float spread(path r, float3 a, float3 b)
{
	float3 u = a - r.xs, v = b - r.xs; float d0 = max(dot(u, u), 1e-8), d1 = max(dot(v, v), 1e-8); float3 m = unpack_n(r.nx); float c0 = dot(m, u) / sqrt(d0), c1 = dot(m, v) / sqrt(d1);
	return c0 * c1 <= 0 ? 0 : min(d0 / d1 * abs(c1) / max(abs(c0), 0.04), 1e4);
}
float3 shift_path(inout path r, float3 p, float3 n, place b, bool known, inout uint s, out float j, out float len)
{
	j = 0; len = 0;
	if (connects(p, n, r))
	{
		float3 F = light_of(b.n, b.p, r); if (lum(F) <= 0 || !connects(b.p, b.n, r)) return 0;
		j = spread(r, p, b.p); if (j <= 0) return 0;
		if (!known && blocked(b.o, r.xs, b.far_)) { j = 0; return 0; }
		return F;
	}
	hit_t h = meet(b.o, dir_of(b, r.u), reach_at(P.gi_range, b.far_), 1, 1, s); if (h.sky || lum(h.L) <= 0) return 0;
	path x = r; x.xs = h.p; x.L = h.L; x.nx = packed(h.n); if (connects(b.p, b.n, x)) return 0;      // the way back would be another one
	r = x; j = 1; len = h.t; return light_of(b.n, b.p, x);
}
uint pack_light(float3 c) { int e = clamp((int)ceil(log2(max(max(c.r, max(c.g, c.b)), 1e-30) * 1.002)), -126, 127); uint3 m = (uint3)(saturate(c * exp2((float)-e)) * 255 + 0.5); return m.r | m.g << 8 | m.b << 16 | (uint)(e + 127) << 24; }
float3 unpack_light(uint v) { return v ? float3(v & 255, v >> 8 & 255, v >> 16 & 255) / 255 * exp2((float)((int)(v >> 24) - 127)) : 0; }
// Partners are mutual: what one finds the other needs too. Every frame other ones
int2 partner(int2 g, uint k)
{
	uint s = P.o2.z * 3 + k; pcg(s); int2 o = int2(pcg(s) & 63, pcg(s) & 63); uint reach = k == 0 ? 7 : k == 1 ? 15 : 31; int2 m = int2(pcg(s) & reach, pcg(s) & reach); if (!any(m)) m.x = 1;
	return ((g + o) ^ m) - o;
}

[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID, uint3 gid : SV_GroupID, uint gi : SV_GroupIndex)
{
	uint2 px = id.xy;
#ifdef RESOLVE
	uint o = (gid.y * 128 + gid.x) * 64 + gi; if (o >= CELLS) return; o *= 32;
	uint key = store.Load(o); if (!key) return;
	uint4 a = store.Load4(o + 4); uint3 h = store.Load3(o + 20);
	if (a.w)
	{
		float3 c = a.xyz / 1024.0 / a.w, old = float3(f16tof32(h.x & 0xFFFF), f16tof32(h.x >> 16), f16tof32(h.y & 0xFFFF)); float n = f16tof32(h.y >> 16); if (light_holds() < 0.8) n *= light_holds() * light_holds();
		n = min(n + min(a.w, 8), 64); c = lerp(old, c, n <= a.w ? 1 : min(a.w, 8) / n);
		store.Store4(o + 4, 0); store.Store3(o + 20, uint3(f32tof16(c.r) | f32tof16(c.g) << 16, f32tof16(c.b) | f32tof16(n) << 16, P.o2.z));
	}
	else if (light_holds() < 0.8) store.Store(o + 24, h.y & 0xFFFF);      // out of view: lit again when a ray gets there
	else if (P.o2.z - h.z > (uint)c4(MOVED).w) { store.Store4(o, 0); store.Store4(o + 16, 0); }
	return;
#else
	if (any(px >= P.size)) return;
	float4 g = t0[px];
#ifdef STORE
	// one pixel in sixteen, every frame others
	uint s = P.o2.z * 7919; pcg(s); uint2 pick = uint2(pcg(s), pcg(s)) & 3; px = px * 4 + pick; if (any(px >= P.size)) return; g = t0[px];
	if (g.w < 1e20 && light_holds() >= 0.8) store_add(g.xyz, unpacked(g.w), picture[px].rgb);
#endif
#ifdef INITIAL
	path r = (path)0; r.M = 1; float far_hit = 0;
	if (g.w < 1e20)
	{
		place a = place_at(g, px); uint s = seed_of(px, 1); r.u = pcg(s); float3 d = dir_of(a, r.u);
		hit_t h = meet(a.o, d, reach_at(P.gi_range, a.far_), 1, 1, s);
		if (!h.sky)
		{
			h.L *= min(1, most_light() / max(lum(h.L), 1e-6));
			r.xs = h.p; r.nx = packed(h.n); r.L = h.L; r.kind = 1; r.id = pcg(s) | 1; r.W = PI / max(dot(a.n, d), 1e-3);
			float f = saturate(h.t / reach_at(P.ao_radius, a.far_)); far_hit = P.ao_mode ? f * f : 1;      // closer things are in the occlusion already
		}
	}
	save_path(0, px, r); outp[px] = float4(r.L, far_hit);
#endif
#ifdef TEMPORAL
	if (g.w > 1e20) { resB[0][px] = 0; resA[0][px] = 0; return; }
	place b = place_at(g, px); uint s = seed_of(px, 2); path c = load_path(0, px), h = (path)0; c.M = 1; float pc = lum(light_of(b.n, b.p, c)); int2 q = floor(was_at(px)); bool found = false; float3 pp = b.p, pn = b.n;
	for (int k = 0; k < 5 && !found; ++k)
	{
		static const int2 around[5] = { int2(0, 0), int2(1, 0), int2(-1, 0), int2(0, 1), int2(0, -1) };
		int2 w = q + around[k]; if (any(w < 0) || any(w >= (int2)P.size)) continue;
		float4 o = t1[w]; if (o.w > 1e20) continue; o.xyz += moved_now();
		float3 no = unpacked(o.w); uint how = same_spot(b.p, b.n, b.far_, o.xyz, no, length(t2[px].xy) > 0.0005, 0.006); if (!how) continue;
		found = true; h = load_path(1, w); h.xs += moved_now();
		if (how == 2) { float3 by = b.p - o.xyz; if (distance(h.xs, o.xyz) < 12) h.xs += by; o.xyz += by; }      // the ship flies on, and what its inside was lit from with it pp = o.xyz; pn = no; q = w;
	}
	float wh = 0, ph = 0; float cap = P.gi_cap;
	if (found)
	{
		if (P.gi_mode == 3) cap = lerp(cap, 1, pow(saturate(spread_of[q]), 0.1));
		h.M = min(h.M, cap); if (light_holds() < 0.8) h.M *= light_holds() * light_holds();
		float3 now; if (h.W > 0 && in_sight(h.xs, unpack_n(h.nx), now)) { float l0 = lum(h.L), l1 = lum(now), k = min(l0, l1) / max(max(l0, l1), 1e-6); if (k < 0.5 && l1 > l0) h.M *= saturate(4 * k) * k; h.L = now; }      // the light there may have changed
		if (h.W > 0)
		{
			float j = 1, len, old = lum(light_of(pn, pp, h)); float3 F;
			bool known = ((px.x ^ px.y ^ P.o2.z) & 1) && distance(pp, b.p) < 0.01 * b.far_ + 0.01;      // seen to arrive here last frame: looked at again every other frame
			if (P.gi_mode == 3) F = shift_path(h, pp, pn, b, known, s, j, len);
			else { F = light_of(b.n, b.p, h); j = spread(h, pp, b.p); if (lum(F) > 0 && !known && blocked(b.o, h.xs, b.far_)) F = 0; }
			ph = lum(F); if (ph > 0 && j > 0) { float there = h.M * old / j; wh = (there / (there + ph)) * ph * h.W * j; }
		}
	}
	float wc = 0;
	if (pc > 0) { float there = h.M * lum(light_of(pn, pp, c)) * (P.gi_mode == 3 && !connects(b.p, b.n, c) ? 1 : spread(c, b.p, pp)); wc = pc / (pc + there) * pc * c.W; if (wh > 0) { float most = 8 * ph * h.W; if (pc * c.W > most) wc *= most / (pc * c.W); } }
	float sum = wc + wh, M = 1 + h.M; path r = c; float pr = pc; if (wh > 0 && rnd(s) * sum < wh) { r = h; pr = ph; }
	r.W = pr > 0 ? sum / pr : 0; r.M = M; if (pr <= 0) r.id = 0; save_path(0, px, r);
#endif
#ifdef SPATIAL
	if (g.w > 1e20) { outp[px] = 0; resA[1][px] = 0; resB[1][px] = 0; return; }
	place b = place_at(g, px); uint s = seed_of(px, 3); path r = load_path(0, px), kept = r; float q_ = outp[px].a, pr = lum(light_of(b.n, b.p, r)), sum = pr * r.W * r.M, M = r.M; bool other = false;
	for (uint k = 0; k < P.gi_near; ++k)
	{
		float a = rnd(s) * 2 * PI, l = sqrt(rnd(s)) * P.gi_radius; int2 q = (int2)px + int2(cos(a) * l, sin(a) * l); if (any(q < 0) || any(q >= (int2)P.size) || all(q == (int2)px)) continue;
		float4 h = t0[q]; if (!alike(g, h)) continue;
		path c = load_path(0, q); M += c.M; if (c.W <= 0) continue;
		float j = spread(c, h.xyz, b.p); if (j <= 0.05 || j > 20) continue;
		float pc = lum(light_of(b.n, b.p, c)), w = pc * c.W * c.M * j; if (w <= 0) continue;
		sum += w; if (rnd(s) * sum < w) { r = c; pr = pc; other = true; }
	}
	r.W = pr > 0 ? sum / (pr * M) : 0;
	if (other && r.W > 0 && blocked(b.o, r.xs, b.far_)) r.W = 0;
	float3 c = light_of(b.n, b.p, r) * r.W; save_path(1, px, kept); outp[px] = float4(bad(c) ? 0 : c, q_);      // the history takes no light from neighbours: it would go round in blotches
#endif
#ifdef SHIFT
	path r = load_path(0, px); uint s = seed_of(px, 4);
	for (uint k = 0; k < P.gi_near && k < 3; ++k)
	{
		uint2 v = 0; int2 q = partner(px, k);
		if (g.w < 1e20 && r.W > 0 && all(q >= 0) && all(q < (int2)P.size)) { float4 h = t0[q]; if (alike(g, h)) { path x = r; float j, len; float3 F = shift_path(x, g.xyz, unpacked(g.w), place_at(h, q), false, s, j, len); if (lum(F) > 0 && j > 0) v = uint2(pack_light(F), f32tof16(min(j, 65000)) | f32tof16(min(len, 65000)) << 16); } }
		moved[k][px] = v;
	}
#endif
#ifdef COMBINE
	if (g.w > 1e20) { outp[px] = 0; resA[1][px] = 0; resB[1][px] = 0; resC[1][px] = 0; return; }
	float3 n = unpacked(g.w), p = g.xyz; uint s = seed_of(px, 5); path r = load_path(0, px); float3 Fs = r.W > 0 ? light_of(n, p, r) : 0; float ps = lum(Fs), q_ = outp[px].a, others = 0, m[3]; int2 q[3]; uint k;
	for (k = 0; k < 3; ++k) { q[k] = partner(px, k); m[k] = 0; if (k < P.gi_near && all(q[k] >= 0) && all(q[k] < (int2)P.size) && alike(g, t0[q[k]])) m[k] = resB[0][q[k]].a; others += m[k]; }
	float all_ = max(r.M + others, 1e-3), mc = r.M / all_, sum = 0, pb = ps; float3 col = 0; int from = -1; uint2 vb = 0;
	for (k = 0; k < 3; ++k)
	{
		if (m[k] <= 0) continue;
		uint2 mine = moved[k][px], v = moved[k][q[k]]; float jm = f16tof32(mine.y & 0xFFFF); mc += m[k] / all_ * (ps > 0 ? r.M * ps / (r.M * ps + others * lum(unpack_light(mine.x)) * jm) : 0);
		float3 c = unpack_light(v.x); float l = lum(c), j = f16tof32(v.y & 0xFFFF); if (l <= 0 || j <= 0) continue;
		path o = load_path(0, q[k]); float4 h = t0[q[k]]; float there = others * lum(light_of(unpacked(h.w), h.xyz, o)) / j, w = m[k] / all_ * there / max(there + r.M * l, 1e-12) * o.W * j;
		col += w * c; sum += w * l; if (rnd(s) * sum < w * l) { pb = l; from = k; vb = v; }
	}
	path b = r; if (ps > 0) { float w = mc * r.W; col += w * Fs; sum += w * ps; if (rnd(s) * sum < w * ps) { pb = ps; from = -1; } }
	if (from >= 0)
	{
		b = load_path(0, q[from]);
		if (vb.y >> 16) { place me = place_at(g, px); float3 d = dir_of(me, b.u); b.xs = me.o + d * f16tof32(vb.y >> 16); b.nx = packed(-d); b.L = unpack_light(vb.x) * PI / max(dot(n, d), 0.01); }      // its ray was repeated here
	}
	b.W = pb > 0 ? sum / pb : 0; b.M = r.M; if (pb <= 0) b.id = 0; save_path(1, px, b); outp[px] = float4(bad(col) ? 0 : max(col, 0), q_);
#endif
#ifdef DUP
	uint me = resC[1][px].y; float n = 0; if (me) for (int y = -4; y <= 4; ++y) for (int x = -4; x <= 4; ++x) { int2 q = (int2)px + int2(x, y) * 2; if (all(q >= 0) && all(q < (int2)P.size)) n += resC[1][q].y == me; }
	spread_of[px] = saturate((n - 1) / 80);
#endif
#ifdef SHINE
	if (g.w > 1e20) return; place a = place_at(g, px); uint s = seed_of(px, 7); float3 c = glow_light(a.p, a.n, a.o, s) * P.glow_strength; float big = max(c.r, max(c.g, c.b)); big = big; if (big > most_light()) c *= most_light() / big;
	if (!bad(c)) { float4 v = outp[px]; outp[px] = float4(v.rgb + c, v.a); }
#endif
#ifdef REFLECT
	outp[px] = 0; if (g.w > 1e20) return;
	float4 m = material[px]; if (m.y > P.refl_rough) return;
	place a = place_at(g, px); uint s = seed_of(px, 6); float3 v = normalize(eye() - a.p); float al = max(m.y * m.y, 1e-3); float3x3 f = frame_of(a.n); float3 vl = mul(f, v); if (vl.z <= 0) { vl.z = 0.01; vl = normalize(vl); }
	float3 vh = normalize(float3(al * vl.xy, vl.z)); float u1 = rnd(s) * P.refl_tail, u2 = rnd(s) * 2 * PI, z = (1 - u1) * (1 + vh.z) - vh.z, r = sqrt(saturate(1 - z * z));      // only normals that are in sight
	float3 ne = float3(r * cos(u2), r * sin(u2), z) + vh, hl = normalize(float3(al * ne.xy, max(0, ne.z))), d = normalize(mul(reflect(-vl, hl), f)); if (dot(d, a.n) <= 0) d = normalize(d - 2 * dot(d, a.n) * a.n); d = lift(d, a.f);
	hit_t h = meet(a.o, d, max(P.refl_range, a.far_ * P.lod_reach), 1, m.y, s);
	// where nothing is met the game's own surroundings stay as they are
	if (!h.sky) { float3 e = env_of(env_spec, env_spec_near, reflect(-v, a.n), a.p, m.y * 6) * facing(a.n); float3 c = h.L - e; float big = max(abs(c.r), max(abs(c.g), abs(c.b))); if (big > P.gi_clamp) c *= P.gi_clamp / big; outp[px] = float4(bad(c) ? 0 : c, h.t); }
#endif
#ifdef GATHER
	// t3 history (light, frames gathered), picture = this frame's result before joining
	float4 now = picture[px]; if (g.w > 1e20) { outp[px] = 0; out2[px] = 0; return; }
	float3 n = unpacked(g.w); float far_ = distance(g.xyz, eye()); bool mirror = P.step; float rough = mirror ? material[px].y : 1; float2 at = was_at(px);
	if (mirror && rough < 0.3 && now.a > 0) { float3 x = g.xyz + normalize(g.xyz - eye()) * now.a; float4 q = mulc(P.o1.z, float4(x, 1)); if (q.w > 0.05) at = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5) * P.size; }      // a mirrored thing moves with its place behind the mirror
	float4 m1 = 0, m2 = 0; float c = 0;
	for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x) { int2 q = clamp((int2)px + int2(x, y), 0, (int2)P.size - 1); if (!alike(g, t0[q])) continue; float4 v = picture[q]; m1 += v; m2 += v * v; c += 1; }
	m1 /= max(c, 1); float4 dev = sqrt(max(0, m2 / max(c, 1) - m1 * m1)); float4 old = 0; float w = 0, len = 0; at -= 0.5; int2 b = floor(at); float2 f = at - b;
	for (int k = 0; k < 4; ++k)
	{
		int2 o = int2(k & 1, k >> 1), q = b + o; if (any(q < 0) || any(q >= (int2)P.size)) continue;
		float4 h = t1[q]; if (h.w > 1e20) continue; h.xyz += moved_now(); if (!same_spot(g.xyz, n, far_, h.xyz, unpacked(h.w), length(t2[px].xy) > 0.0005, 0.004)) continue;
		float ww = (o.x ? f.x : 1 - f.x) * (o.y ? f.y : 1 - f.y) + 1e-4; old += t3[q] * ww; len += out2[q].x * ww; w += ww;
	}
	if (w > 0.01 && light_holds() > 0.5) { old /= w; len /= w; } else len = 0;
	len = min(len + 1, mirror ? lerp(4, P.history, saturate(rough * 2.5)) : P.history);
	if (len > 1) old = clamp(old, m1 - dev * 3 - 0.002, m1 + dev * 3 + 0.002);
	outp[px] = len > 1 ? lerp(old, now, 1 / len) : now; light[px] = len;
#endif
#ifdef SMOOTH
	float4 v = picture[px]; if (g.w > 1e20) { outp[px] = v; return; }
	float3 n = unpacked(g.w); float far_ = distance(g.xyz, eye()), plane = P.blur_plane * (0.002 * far_ + 0.003), rough; static const float kern[3] = { 0.375, 0.25, 0.0625 };
	bool mirror = P.gi_flags & 8; rough = mirror ? material[px].y : 1; if (mirror && P.step * 2 > 1 + rough * 40) { outp[px] = v; return; }
	float l0 = lum(v.rgb), len = light[px].x; float4 sum = v * kern[0] * kern[0]; float ws = kern[0] * kern[0], sharp = mirror ? lerp(256, P.blur_normal, saturate(rough * 2)) : P.blur_normal;
	for (int y = -2; y <= 2; ++y) for (int x = -2; x <= 2; ++x)
	{
		if (!(x | y)) continue; int2 q = (int2)px + int2(x, y) * (int)P.step; if (any(q < 0) || any(q >= (int2)P.size)) continue;
		float4 h = t0[q]; if (h.w > 1e20) continue; float4 u = picture[q]; if (mirror && abs(material[q].y - rough) > 0.1) continue;
		float l1 = lum(u.rgb), k = kern[abs(x)] * kern[abs(y)] * exp(-abs(dot(n, h.xyz - g.xyz)) / plane) * pow(saturate(dot(n, unpacked(h.w))), sharp) * exp(-abs(l1 - l0) / (0.02 + max(abs(l0), abs(l1))) * 3 * saturate(len / 12));
		sum += u * k; ws += k;
	}
	outp[px] = sum / ws;
#endif
#ifdef ADD
	outp[px] = float4(light[px].rgb, 1);
	if (g.w > 1e20) { if (P.debug_view > 6) light[px] = 0; return; }
	float4 gi_ = t1[px], rf = t3[px], alb = albedo[px], m = material[px]; float3 base = rec2020(alb.rgb), n = unpacked(g.w), c = light[px].rgb; uint flags = (uint)(t2[px].z * 1023); if (flags & 256) return;      // shines by itself
	share w = share_of(base, m, n, g.xyz, bare(px)); float3 sky = sky_light(g.xyz, n), e = env_of(env_spec, env_spec_near, reflect(-normalize(eye() - g.xyz), n), g.xyz, m.y * 6) * facing(n), add;
	if (P.gi_flags & 16) add = max(gi_.rgb * (w.d + w.s + 0.001) - sky * w.d - e * w.s, -sky * m.x * 0.9 * w.d - e * w.s);      // Ray Reconstruction: both lights in one
	else add = max(gi_.rgb - sky, -sky * m.x * 0.9) * w.d + (rf.rgb - e) * w.s;
	if (!bad(add)) c = max(c + add, c * 0.08); outp[px] = float4(c, 1);      // next frame's rays look here
	uint zero = 0;
	if (P.debug_view == 7) c = gi_.rgb; else if (P.debug_view == 8) c = rf.rgb; else if (P.debug_view == 9) { float3 x; c = store_read(g.xyz, n, x, zero) ? x : float3(0.3, 0, 0.3); }
	light[px] = float4(c, 1);
#endif
#endif
}
