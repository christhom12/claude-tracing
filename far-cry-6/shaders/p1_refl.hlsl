// FC6 RTGI: clean-up of FC6's raw ray-traced reflections before they go to Ray Reconstruction (auto / raw mode).
// Runs at FC6's reflection size (half its render size, so it follows the render resolution), in FC6's command
// list, where the add-on used to copy the raw rays over FC6's denoised reflection.
//   * pixels FC6 didn't trace (foliage, very rough surfaces: raw = 0) keep FC6's denoised value, instead of
//     going black (dark speckles after RR)
//   * fireflies: a traced sample brighter than all of its traced neighbours and twice FC6's denoised value is
//     scaled down to that limit (bright speckles after RR)
//   * hybrid reflections (p1_gi.hlsl refl_trace): where our own ray's hit point was visible in last frame's
//     image, that colour replaces FC6's flat-shaded ray, converted to FC6's encoding: raw = sqrt(k * radiance),
//     k (FC6's exposure) measured here as the mean log2(raw^2 / radiance) over smooth pixels where both rays
//     hit something, and smoothed over frames in refl_trace. No neighbour mixing, no history.
//   * a little of FC6's denoised value is mixed in (settings: reflection noise filter), which lowers the noise
//     RR has to remove, at the cost of some sharpness on mirror-like surfaces

cbuffer refl_cb : register(b0)
{
	uint2 g_size;
	float g_smooth;   // 0 = raw rays only, 1 = FC6's denoised reflection only
	uint g_flags;     // bit 0: hybrid reflections available this frame
	uint2 g_hsize;    // their size
	uint2 g_pad;
};

Texture2D<float3> g_raw : register(t0);     // FC6's raw rays (our copy, made right after its DispatchRays)
Texture2D<float3> g_den : register(t1);     // FC6's denoised reflection (our copy)
RWTexture2D<float3> g_out : register(u0);   // FC6's denoised reflection buffer, read by its lighting pass
RWTexture2D<float4> g_rhit : register(u1);  // hybrid reflection hits (rgb radiance, a = hit distance, 0 = none)
RWByteAddressBuffer g_rcal : register(u2);  // exposure measurement (see p1_gi.hlsl)
RWTexture2D<float> g_rmask : register(u3);  // where FC6 traced: refl_trace only traces there next frame

float lum(float3 c) { return dot(c, float3(0.2126, 0.7152, 0.0722)); }

[numthreads(8, 8, 1)]
void refl_clean(uint2 p : SV_DispatchThreadID)
{
	if (any(p >= g_size)) return;
	const float3 den = g_den[p];
	float3 c = g_raw[p];
	const float lc = lum(c);
	const uint2 at = g_hsize.x > g_size.x ? p * 2 : p;   // the hits can have twice FC6's size (reflection resolution)
	const bool hyb = (g_flags & 1) && all(at < g_hsize);
	if (hyb) g_rmask[p] = lc > 0 ? 1 : 0;
	if (!(lc > 0))   // not traced (or NaN)
	{
		g_out[p] = den;
		if (hyb) g_rhit[at] = float4(-1, -1, -1, g_rhit[at].a);   // our ray isn't what FC6 shows here: rr_prep adds no detail to it
		return;
	}

	if (hyb)
	{
		const float4 h = g_rhit[at];
		if (h.a == 0 && h.r < 0) { g_out[p] = den; return; }   // a moving object with no on-screen hit: FC6's denoised value
		const float lh = lum(h.rgb);
		if (h.a != 0 && lh > 1e-6 && all(h.rgb >= 0))
		{
			if (h.a > 0 && ((p.x | p.y) & 1) == 0)
			{
				const float r = clamp(log2(lum(c * c) / lh), -24.0, 24.0);
				g_rcal.InterlockedAdd(0, (uint)(int)round(r * 64));
				g_rcal.InterlockedAdd(4, 1);
			}
			if (g_rcal.Load(12)) { g_out[p] = sqrt(exp2(asfloat(g_rcal.Load(8))) * h.rgb); return; }
		}
	}

	float mx = 0, n = 0;
	[unroll] for (int y = -1; y <= 1; ++y)
		[unroll] for (int x = -1; x <= 1; ++x)
		{
			if (x == 0 && y == 0) continue;
			const int2 q = clamp(int2(p) + int2(x, y), int2(0, 0), int2(g_size) - 1);
			const float l = lum(g_raw[q]);
			if (l > 0) { mx = max(mx, l); n += 1; }
		}
	const float lim = max(n > 0 ? mx : lc, 2.0 * lum(den));
	if (lc > lim) c *= lim / lc;
	g_out[p] = lerp(c, den, g_smooth);
}
