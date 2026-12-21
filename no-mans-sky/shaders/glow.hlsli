// Glowing effects as lights, behind the light store: a list with a running sum, so each can be drawn by how strong it is.
//   0 strength in all, 12 brightness of the picture without them; 64... per row: running sum, brightness
//   rows of 256 lights, 32 bytes each, the last four rows for those out of view, by their place in the world: place, running sum in the row | light as three halves and the side of its square, brightness, frame it was last seen
static const uint GLOW = CELLS * 32, GLOW_AT = GLOW + 4096, GLOW_KEPT = 200, GLOW_NEXT = 204;
struct glow_t { float3 pos, c; float side; };
uint glow_cell() { return 16 * max(1u, (P.size.x + 3839) / 3840); }
uint glow_slot(float3 p, float side) { float z = exp2(ceil(log2(max(side, 0.01)))); int3 c = (int3)floor((p - c4(P.o3.w).xyz - moved_all()) / z); uint h = (uint)c.x * 73856093u ^ (uint)c.y * 19349663u ^ (uint)c.z * 83492791u; pcg(h); return GLOW_AT + (GLOW_KEPT * 256 + (pcg(h) & 1023)) * 32; }
glow_t glow_of(float4 a, uint4 b) { glow_t l; l.pos = a.xyz; l.c = float3(f16tof32(b.x & 0xFFFF), f16tof32(b.x >> 16), f16tof32(b.y & 0xFFFF)); l.side = f16tof32(b.y >> 16); return l; }
void glow_put(uint at, float3 pos, float3 c, float side, float l) { store.Store4(at, uint4(asuint(pos), 0)); store.Store4(at + 16, uint4(f32tof16(c.r) | f32tof16(c.g) << 16, f32tof16(c.b) | f32tof16(side) << 16, asuint(l), P.o2.z)); }
// one of them, drawn by strength; w = 1 / chance
bool glow_pick(float total, inout uint s, out glow_t l, out float w)
{
	float u = rnd(s) * total; uint a = 0, b = GLOW_NEXT - 1; while (a < b) { uint m = (a + b) / 2; if (asfloat(store.Load(GLOW + 64 + m * 8)) > u) b = m; else a = m + 1; }
	uint row = a; if (row) u -= asfloat(store.Load(GLOW + 64 + (row - 1) * 8));
	a = 0; b = 255; while (a < b) { uint m = (a + b) / 2; if (asfloat(store.Load(GLOW_AT + (row * 256 + m) * 32 + 12)) > u) b = m; else a = m + 1; }
	uint o = GLOW_AT + (row * 256 + a) * 32; l = glow_of(asfloat(store.Load4(o)), store.Load4(o + 16)); float p = lum(l.c) * l.side * l.side; w = p > 0 ? total / p : 0; return p > 0;
}
// light that a spot of the world gets from them, divided by its colour. One ray
float3 glow_light(float3 p, float3 n, float3 o, inout uint s)
{
	float total = asfloat(store.Load(GLOW)); if (!(total > 0)) return 0;
	float sum = 0, best = 0; glow_t pick = (glow_t)0; const uint N = 8;
	for (uint i = 0; i < N; ++i)
	{
		glow_t l; float w; if (!glow_pick(total, s, l, w)) continue;
		float3 d = l.pos - p; float r2 = dot(d, d), a = l.side * l.side, t = lum(l.c) * a / (r2 + a) * saturate(dot(n, d) / sqrt(max(r2, 1e-8)) + 0.05), m = t * w; sum += m; if (m > 0 && rnd(s) * sum < m) { pick = l; best = t; }
	}
	if (best <= 0) return 0;
	float z = rnd(s) * 2 - 1, f = rnd(s) * 6.2831853, r = sqrt(1 - z * z); float3 to = pick.pos + float3(r * cos(f), r * sin(f), z) * pick.side * 0.5 - o; float d = length(to); uint inst;
	// its own burner, engine or muzzle doesn't count, nor your body right beside you
	bool carried = distance(pick.pos, eye()) < max(P.lamp_carry, 2.5);      // jetpack, engines, your own beams: what they come out of doesn't block them
	if (trace_ray(o, to / max(d, 1e-4), 0, d - min(max(carried ? P.lamp_carry_clear : 0.3, pick.side * 0.5), d * 0.5), carried ? 1 : 3, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, inst) >= 0) return 0;
	float3 dir = pick.pos - p; float r2 = dot(dir, dir), a = pick.side * pick.side; return pick.c * a / (r2 + a) * saturate(dot(n, dir) / sqrt(max(r2, 1e-8)) + 0.05) / PI * (sum / N / best);
}
