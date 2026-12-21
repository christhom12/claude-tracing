// Occlusion and sun shadows: rays against the full-detail scene, started from each pixel's place in the world.
// t0 linear depth, t1 normal. Writes where each pixel is in the world, and the two noisy results.
#include "common.hlsli"
[[vk::binding(10, 0)]] [[vk::image_format("rgba32f")]] RWTexture2D<float4> geo;
[[vk::binding(11, 0)]] [[vk::image_format("rgba16f")]] RWTexture2D<float4> outp;   // occlusion, sun, half width of the shadow's soft edge in metres
// how far along d the scene's ground lies, if the first thing there is ground and it faces the eye about as the picture does; -1 if not
float ground_at(float3 o, float3 d, float R, float3 view, float3 n, float near_, out float3 f, out bool known)
{
	f = n; known = false;
	RayDesc r; r.Origin = o; r.Direction = d; r.TMin = 0; r.TMax = R;
	RayQuery<RAY_FLAG_NONE> q; q.TraceRayInline(scene, RAY_FLAG_NONE, near_ == 0 ? 0x10 : 0xFF, r);      // 0x10: ground alone
	while (q.Proceed()) if (!P.alpha_on || solid(q.CandidateInstanceID(), q.CandidatePrimitiveIndex(), q.CandidateTriangleBarycentrics())) q.CommitNonOpaqueTriangleHit();
	if (q.CommittedStatus() != COMMITTED_TRIANGLE_HIT) return -1;
	if (recs.Load(q.CommittedInstanceID() * 128 + 52) != 0xFF) { known = q.CommittedRayT() < near_; return -1; }      // something else lies right here, over the ground: a stone, a floor, moss. It stays where it is
	f = face_of(q.CommittedInstanceID(), q.CommittedPrimitiveIndex(), q.CommittedObjectToWorld3x4(), view); return near_ == 0 || dot(f, n) > 0.5 ? q.CommittedRayT() : -1;      // between the eye and what the picture shows there can be no ground, however it faces: whatever lies in a dip (stones, moss, a floor) would be buried
}
// Check of the scene itself: does a ray from the eye meet the surface that the game drew there? What stands in front of it without being in the picture
// is counted per object: the processor takes it out of the scene (an old place of a ship, its hull while you sit in it)
void check(float3 e, float3 view, float dist, bool sky)
{
	uint inst; float t = trace_ray(e, view, 0.01, dist * 4 + 10, 1, RAY_FLAG_NONE, inst); uint d;
	if (t >= 0 && inst < 32768) { if (t < dist * 0.93 - 0.05) recs.InterlockedAdd(MARKS + inst * 4, 1, d); else if (abs(t - dist) < 0.02 * dist + 0.05) recs.InterlockedAdd(MARKS + inst * 4, 65536, d); }
	if (sky) return; uint k = t < 0 ? 4 : abs(t - dist) < 0.01 * dist + 0.02 ? 1 : t < dist ? 2 : 3;
	stats.InterlockedAdd(0, 1); stats.InterlockedAdd(k * 4, 1);
}
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.size)) return;
	float2 uv = (px + 0.5) / P.size;
	float depth = t0[px].x;
	bool look = all((px & 15) == ((P.o2.z * uint2(5, 11)) & 15));
	if (depth <= 0 || depth >= 0.9999) { if (look && depth >= 0.9999) check(eye(), normalize(ray_dir(uv)), 3000, true); geo[px] = float4(0, 0, 0, SKY); outp[px] = float4(1, 1, 0, 0); return; }
	float3 d = ray_dir(uv), rel = d * depth, e = eye(), wp = e + rel; float dist = length(rel); float3 view = rel / dist;
	float3 n = oct(t1[px].xy), face = n;
	// the surface itself, without the bumps of its maps: from the depth beside this pixel
	{
		float3 x[4]; float w[4]; static const int2 by[4] = { int2(-1, 0), int2(1, 0), int2(0, -1), int2(0, 1) };
		for (uint i = 0; i < 4; ++i) { int2 q = clamp((int2)px + by[i], 0, (int2)P.size - 1); float z = t0[q].x; x[i] = (ray_dir((q + 0.5) / P.size) * z - rel) * (i & 1 ? 1 : -1); w[i] = z > 0 && z < 0.9999 && any(q != (int2)px) ? dot(x[i], x[i]) : 1e30; }
		float3 f = cross(w[0] < w[1] ? x[0] : x[1], w[2] < w[3] ? x[2] : x[3]); float l = length(f); if (l > 0 && min(w[0], w[1]) < 1e30 && min(w[2], w[3]) < 1e30) { f /= l; if (dot(f, view) > 0) f = -f; if (dot(f, n) > 0.35) face = f; }
	}
	// The game raises and lowers the ground near the eye on the card (tessellation). Rays start on the ground the scene has, along the same line of sight,
	// so the picture still lines up; else a dip would start them under the scene's ground and leave it black.
	bool ground = false;
	if ((P.o4.w & 1) && P.snap > 0)
	{
		// how far the scene's ground may lie along the line of sight: farther the flatter the line meets it. The world's up as the game tells it
		float3 up = float3(c4(P.o3.z).z, c4(P.o3.z + 16).z, c4(P.o3.z + 32).z); float lean = abs(dot(n, view)); if (P.o3.z && dot(up, up) > 0.5) lean = min(lean, abs(dot(normalize(up), view)));
		float R = min(P.snap / max(lean, 0.04) + dist * P.snap_far, dist * 0.5);
		float3 fa, fb; float eps = 0.01 + dist * 0.002; bool known, no; float a = ground_at(wp - view * eps, view, R + eps, view, n, eps * 2, fa, known), b = ground_at(wp, -view, R, view, n, 0, fb, no);
		bool hit = a >= 0; a -= eps;      // behind the spot (a bump) and in front of it (a dip)
		if (hit && (b < 0 || a <= b)) { wp += view * a; face = fa; ground = true; } else if (b >= 0) { wp -= view * b; face = fb; ground = true; }
		rel = wp - e; dist = length(rel);
	}
	geo[px] = float4(wp, asfloat(packed(n)));
	uint s = px.x * 1973 + px.y * 9277 + P.o2.z * 26699; pcg(s); s ^= px.y << 16; pcg(s);

	// the start is lifted off the surface by about a pixel's width, so it neither hits itself nor skips small things
	float bias = P.bias * (0.004 + dist * 0.0012);
	float3 o = wp + face * bias - view * bias;
	uint inst; float ao = 1, sh = 1, soft = 0;
	float fade = saturate((dist - P.fade_start) / max(1, P.fade_start * 0.25));
	if (P.ao_rays && fade < 1)
	{
		float3x3 f = frame_of(n); float sum = 0, reach = reach_at(P.ao_radius, dist);
		for (uint i = 0; i < P.ao_rays; ++i)
		{
			float u = rnd(s), v = rnd(s) * 6.2831853, r = sqrt(u);
			float3 l = normalize(mul(float3(r * cos(v), r * sin(v), sqrt(1 - u)), f)); l = lift(l, face);
			float t = trace_ray(o, l, 0, reach, 1, RAY_FLAG_NONE, inst);
			// what is far away counts less and nothing at the end of the reach: no edge where the effect would stop
			if (t >= 0) { float x = t / reach; sum += 1 - x * x; }
		}
		ao = lerp(1 - sum / P.ao_rays, 1, fade);
	}
	float3 to_sun = sun();
	if (P.sun_rays && any(c4(P.o1.y).xyz * c4(P.o1.y).w > 0) && dot(to_sun, to_sun) > 0.5)
	{
		to_sun = normalize(to_sun); float3x3 f = frame_of(to_sun); float lit = 0;
		// The light still reaches this spot by its smooth normal while its flat triangle already turns away: the triangles right beside it don't count then, else whole triangles go black
		float low = dot(to_sun, face), skip = dot(to_sun, n) > 0 ? saturate((0.15 - low) / 0.15) * (ground ? min(0.3 + 0.02 * dist, 4) : 0.05 + 0.002 * dist) : 0;
		for (uint i = 0; i < P.sun_rays; ++i)
		{
			float r = sqrt(rnd(s)) * P.sun_angle, v = rnd(s) * 6.2831853;
			float t = trace_ray(o, normalize(to_sun + f[0] * (r * cos(v)) + f[1] * (r * sin(v))), skip, P.sun_range, 3, RAY_FLAG_ACCEPT_FIRST_HIT_AND_END_SEARCH, inst);
			lit += t < 0; soft = max(soft, t * P.sun_angle);
		}
		sh = lit / P.sun_rays;
	}
	outp[px] = float4(ao, sh, soft, 0);

	if (look) check(e, view, dist, false);
}
