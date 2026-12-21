// Colour helpers shared by all passes: transfer functions and primaries.
#ifndef COMMON_HLSLI
#define COMMON_HLSLI

static const float3x3 REC709_2_REC2020 = {
	0.6274040, 0.3292820, 0.0433136,
	0.0690970, 0.9195400, 0.0113612,
	0.0163916, 0.0880132, 0.8955950 };
static const float3x3 REC2020_2_REC709 = {
	 1.6604910, -0.5876411, -0.0728499,
	-0.1245505,  1.1328999, -0.0083494,
	-0.0181508, -0.1005789,  1.1187297 };

float3 srgb_to_linear(float3 c)
{
	return c <= 0.04045 ? c / 12.92 : pow((c + 0.055) / 1.055, 2.4);
}

// SMPTE ST 2084 (PQ). In: nits (0..10000). Out: 0..1 signal.
float3 pq_encode(float3 nits)
{
	const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
	float3 y = pow(saturate(nits / 10000.0), m1);
	return pow((c1 + c2 * y) / (1.0 + c3 * y), m2);
}
float3 pq_decode(float3 e)
{
	const float m1 = 0.1593017578125, m2 = 78.84375, c1 = 0.8359375, c2 = 18.8515625, c3 = 18.6875;
	float3 p = pow(saturate(e), 1.0 / m2);
	return 10000.0 * pow(max(p - c1, 0) / (c2 - c3 * p), 1.0 / m1);
}

#endif
