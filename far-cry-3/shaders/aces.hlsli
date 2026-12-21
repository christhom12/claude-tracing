// ACES 1.x output transform for HDR: RRT sweeteners, single-stage tone scale (SSTS) and the Rec.2020 output,
// after the Academy's CTL (RRT.ctl, ACESlib.SSTS.ctl, ACESlib.OutputTransforms.ctl). The tone scale's
// points and coefficients are computed on the CPU (src/aces_params.hpp) for the chosen peak and passed in.
// In: linear scene light, Rec.709 primaries, 0.18 = mid grey. Out: linear Rec.2020 in nits.
#ifndef ACES_HLSLI
#define ACES_HLSLI

cbuffer AcesParams : register(b1)
{
	float4 ts_min;           // log10 x, log10 y, slope
	float4 ts_mid;
	float4 ts_max;
	float4 ts_lo0, ts_lo1;   // coefsLow[0..5]
	float4 ts_hi0, ts_hi1;   // coefsHigh[0..5]
	float4 ts_range;         // min nits, max nits
};

static const float3x3 SRGB_2_AP0 = {   // includes the D65 -> D60 adaptation
	0.4397010, 0.3829780, 0.1773350,
	0.0897923, 0.8134230, 0.0967616,
	0.0175440, 0.1115440, 0.8707040 };
static const float3x3 AP0_2_AP1 = {
	 1.4514393161, -0.2365107469, -0.2149285693,
	-0.0765537734,  1.1762296998, -0.0996759264,
	 0.0083161484, -0.0060324498,  0.9977163014 };
static const float3x3 AP1_2_XYZ = {
	 0.6624541811, 0.1340042065, 0.1561876870,
	 0.2722287168, 0.6740817658, 0.0536895174,
	-0.0055746495, 0.0040607335, 1.0103391003 };
static const float3 AP1_RGB2Y = float3(0.2722287168, 0.6740817658, 0.0536895174);
static const float3x3 D60_2_D65 = {
	 0.98722400, -0.00611327, 0.01595330,
	-0.00759836,  1.00186000, 0.00533002,
	 0.00307257, -0.00509595, 1.08168000 };
static const float3x3 XYZ_2_REC2020 = {
	 1.7166511880, -0.3556707838, -0.2533662814,
	-0.6666843518,  1.6164812366,  0.0157685458,
	 0.0176398574, -0.0427706133,  0.9421031212 };

float aces_rgb_2_saturation(float3 c)
{
	float mi = min(c.r, min(c.g, c.b)), ma = max(c.r, max(c.g, c.b));
	return (max(ma, 1e-10) - max(mi, 1e-10)) / max(ma, 1e-2);
}
float aces_rgb_2_yc(float3 c)
{
	float chroma = sqrt(max(c.b * (c.b - c.g) + c.g * (c.g - c.r) + c.r * (c.r - c.b), 0));
	return (c.b + c.g + c.r + 1.75 * chroma) / 3.0;
}
float aces_rgb_2_hue(float3 c)
{
	if (c.r == c.g && c.g == c.b) return 0;
	float h = degrees(atan2(sqrt(3.0) * (c.g - c.b), 2.0 * c.r - c.g - c.b));
	return h < 0 ? h + 360.0 : h;
}
float aces_sigmoid_shaper(float x)
{
	float t = max(1.0 - abs(x / 2.0), 0);
	return (1.0 + sign(x) * (1.0 - t * t)) / 2.0;
}
float aces_glow_fwd(float yc, float gain, float mid)
{
	if (yc <= 2.0 / 3.0 * mid) return gain;
	if (yc >= 2.0 * mid) return 0;
	return gain * (mid / yc - 0.5);
}
float aces_cubic_basis_shaper(float x, float w)
{
	const float4x4 M = {
		-1.0 / 6,  3.0 / 6, -3.0 / 6, 1.0 / 6,
		 3.0 / 6, -6.0 / 6,  3.0 / 6, 0,
		-3.0 / 6,  0,        3.0 / 6, 0,
		 1.0 / 6,  4.0 / 6,  1.0 / 6, 0 };
	if (x <= -w / 2 || x >= w / 2) return 0;
	float k = (x + w / 2) * 4.0 / w;
	int j = min((int)k, 3);
	float t = k - j;
	float4 mono = float4(t * t * t, t * t, t, 1);
	// Segment j uses column 3 - j of M.
	float4 col = j == 3 ? float4(M[0][0], M[1][0], M[2][0], M[3][0])
	           : j == 2 ? float4(M[0][1], M[1][1], M[2][1], M[3][1])
	           : j == 1 ? float4(M[0][2], M[1][2], M[2][2], M[3][2])
	           :          float4(M[0][3], M[1][3], M[2][3], M[3][3]);
	return dot(mono, col) * 1.5;
}

// AP0 in, AP1 out (glow, red modifier, global desaturation).
float3 aces_rrt_sweeteners(float3 aces)
{
	float sat = aces_rgb_2_saturation(aces);
	float yc = aces_rgb_2_yc(aces);
	float s = aces_sigmoid_shaper((sat - 0.4) / 0.2);
	aces *= 1.0 + aces_glow_fwd(yc, 0.05 * s, 0.08);

	float hue = aces_rgb_2_hue(aces);
	float centered = hue > 180.0 ? hue - 360.0 : hue;   // centre on the red hue, 0
	float weight = aces_cubic_basis_shaper(centered, 135.0);
	aces.r += weight * sat * (0.03 - aces.r) * (1.0 - 0.82);

	aces = clamp(aces, 0, 65504.0);
	float3 ap1 = max(mul(AP0_2_AP1, aces), 0);
	return lerp(dot(ap1, AP1_RGB2Y).xxx, ap1, 0.96);
}

float aces_spline3(float c0, float c1, float c2, float t)
{
	float3 b = float3(0.5 * c0 - c1 + 0.5 * c2, c1 - c0, 0.5 * (c0 + c1));
	return dot(float3(t * t, t, 1), b);
}

float aces_ssts(float x)
{
	float lo[6] = { ts_lo0.x, ts_lo0.y, ts_lo0.z, ts_lo0.w, ts_lo1.x, ts_lo1.y };
	float hi[6] = { ts_hi0.x, ts_hi0.y, ts_hi0.z, ts_hi0.w, ts_hi1.x, ts_hi1.y };
	float lx = log10(max(x, 1e-10)), ly;
	if (lx <= ts_min.x)
		ly = lx * ts_min.z + (ts_min.y - ts_min.z * ts_min.x);
	else if (lx < ts_mid.x)
	{
		float k = 3.0 * (lx - ts_min.x) / (ts_mid.x - ts_min.x);
		int j = min((int)k, 2);
		ly = aces_spline3(lo[j], lo[j + 1], lo[j + 2], k - j);
	}
	else if (lx < ts_max.x)
	{
		float k = 3.0 * (lx - ts_mid.x) / (ts_max.x - ts_mid.x);
		int j = min((int)k, 2);
		ly = aces_spline3(hi[j], hi[j + 1], hi[j + 2], k - j);
	}
	else
		ly = lx * ts_max.z + (ts_max.y - ts_max.z * ts_max.x);
	return pow(10.0, ly);
}

float3 aces_output_nits2020(float3 rgb709)
{
	float3 pre = aces_rrt_sweeteners(mul(SRGB_2_AP0, rgb709));
	float3 post = float3(aces_ssts(pre.r), aces_ssts(pre.g), aces_ssts(pre.b));
	float ymin = ts_range.x, ymax = ts_range.y;
	float3 lin = (post - ymin) / (ymax - ymin);
	float3 rgb = mul(XYZ_2_REC2020, mul(D60_2_D65, mul(AP1_2_XYZ, lin)));
	return max(rgb * (ymax - ymin) + ymin, 0);
}

#endif
