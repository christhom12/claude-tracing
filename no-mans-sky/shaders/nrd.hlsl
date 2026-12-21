// Around the denoisers.
//   PREP    the noisy results as whole light, never below zero: what rays found plus the game's own surroundings where they met nothing
//   GUIDE   distance, normal with roughness and motion the way NRD wants them
//   PATCH   the camera of this frame and the last one into NRD's constants (src/nrd_run.hpp says why)
//   RRIN    what DLSS Ray Reconstruction wants: one light without the surface's colour, and the surface
//   UNPACK  NRD's results back
#include "gi.hlsli"
#include "NRD.hlsli"
[[vk::binding(11, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float4> outp;
[[vk::binding(12, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float4> out2;
[[vk::binding(10, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float> viewz;
[[vk::binding(23, 0)]] RWByteAddressBuffer cam_old;
[[vk::binding(24, 0)]] RWByteAddressBuffer blocks;
#ifdef RRIN
[[vk::binding(35, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float4> g1[2];      // diffuse share, mirrored share
[[vk::binding(36, 0)]] [[vk::image_format("unknown")]] RWTexture2D<float2> g2[2];      // motion, motion of what is mirrored; in pixels
#endif
struct push_t { uint n, stride, kind, pad; };
[[vk::push_constant]] push_t C;
static const float3 HD = float3(3, 0.1, 20);       // REBLUR's own defaults
struct camera { float3 right, up, fwd, eye; };
camera cam_of(RWByteAddressBuffer b)
{
	camera c; c.right = asfloat(b.Load3(P.o0.y)); c.up = asfloat(b.Load3(P.o0.y + 16)); c.fwd = asfloat(b.Load3(P.o0.y + 32)); c.eye = asfloat(b.Load3(P.o0.z)) - asfloat(b.Load3(P.o3.w));
	float4 v = asfloat(b.Load4(P.o0.x + 48)); if (v.z * v.w < 0 || (v.w == 0 && v.z < 0)) c.fwd = -c.fwd; return c;
}
#ifdef PATCH
float4 l4(uint o) { return asfloat(blocks.Load4(o)); }
void s4(uint o, float4 v) { blocks.Store4(o, asuint(v)); }
void turn(uint o, camera c) { float4 v = l4(o); s4(o, float4(c.right * v.x + c.up * v.y + c.fwd * v.z, v.w)); }
// matrix = matrix * (turned by the camera, moved by -t)
void join(uint o, camera c, float3 t)
{
	float4 m[4] = { l4(o), l4(o + 16), l4(o + 32), l4(o + 48) }; for (uint j = 0; j < 3; ++j) s4(o + j * 16, m[0] * c.right[j] + m[1] * c.up[j] + m[2] * c.fwd[j]);
	s4(o + 48, m[3] - m[0] * dot(c.right, t) - m[1] * dot(c.up, t) - m[2] * dot(c.fwd, t));
}
[numthreads(1, 1, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint o = id.x * C.stride; camera a = cam_of(cam), b = cam_of(cam_old); if (!(dot(b.fwd, b.fwd) > 0.5)) b = a; float3 t = b.eye + moved_now() - a.eye;
	if (C.kind == 1)      // RELAX_SHARED_CONSTANTS, NRD 4.18
	{
		join(o, a, 0); join(o + 64, b, t); join(o + 128, b, t);
		turn(o + 272, a); turn(o + 288, a); turn(o + 304, a); turn(o + 320, b); turn(o + 336, b); turn(o + 352, b); s4(o + 368, float4(t, 0));
	}
	else                  // REBLUR_SHARED_CONSTANTS
	{
		join(o, a, 0); s4(o + 128, float4(a.right, 0)); s4(o + 144, float4(a.up, 0)); s4(o + 160, float4(a.fwd, 0)); join(o + 192, b, t); join(o + 256, b, t);
		s4(o + 464, float4(t, l4(o + 464).w)); turn(o + 496, a); turn(o + 512, b);
	}
}
#else
[numthreads(8, 8, 1)]
void main(uint3 id : SV_DispatchThreadID)
{
	uint2 px = id.xy; if (any(px >= P.size)) return; float4 g = t0[px]; bool sky = g.w > 1e20; float z = sky ? 1e6 : dot(g.xyz - eye(), cam_of(cam).fwd);
#ifdef GUIDE
	float2 jit = 0; float4 dj = c4(P.o2.x); if (cam.Load(P.o2.y) != 0) jit = float2(dj.z, -dj.w) - float2(dj.x, -dj.y);
	viewz[px] = z; outp[px] = NRD_FrontEnd_PackNormalAndRoughness(sky ? float3(0, 0, 1) : unpacked(g.w), sky ? 1 : material[px].y, 0); out2[px] = float4(t2[px].xy + jit, 0, 0);
#endif
#ifdef PREP
	if (sky) { outp[px] = 0; out2[px] = 0; return; }
	float4 l = picture[px], r = t3[px];
	// one ray far brighter than all around it says little: held down to what its neighbours know, else it stands in the picture as a speck
	{ float tl = 0, tr = 0; for (int y = -1; y <= 1; ++y) for (int x = -1; x <= 1; ++x) if (x | y) { int2 q = clamp((int2)px + int2(x, y) * 2, 0, (int2)P.size - 1); tl = max(tl, lum(picture[q].rgb)); tr = max(tr, lum(abs(t3[q].rgb))); }
	float a = lum(l.rgb), b_ = lum(abs(r.rgb)); tl = tl * 1.5 + 0.02; tr = tr * 1.5 + 0.02; if (a > tl) l.rgb *= tl / a; if (b_ > tr) r.rgb *= tr / b_; }
	float4 m = material[px]; float3 n = unpacked(g.w), v = normalize(eye() - g.xyz); path b = load_path(P.gi_mode == 3 ? 1 : 0, px);
	float3 d = P.gi_mode ? l.rgb * P.gi_strength + sky_light(g.xyz, n) * (1 - saturate(l.a) * (P.ao_mode ? 1 : m.x) * P.gi_sky) : 0, e = env_of(env_spec, env_spec_near, reflect(-v, n), g.xyz, m.y * 6) * facing(n), c = max(e + (P.refl_on && m.y <= P.refl_rough ? r.rgb : 0), 0);
	float td = P.gi_mode && b.W > 0 ? distance(b.xs, g.xyz) : reach_at(P.gi_range, z), ts = r.a > 0 ? r.a : P.refl_range;
	if (bad(d)) d = 0; if (bad(c)) c = e;
	if (P.step == 1) { outp[px] = RELAX_FrontEnd_PackRadianceAndHitDist(d, td, true); out2[px] = RELAX_FrontEnd_PackRadianceAndHitDist(c, ts, true); }
	else if (P.step == 2) { outp[px] = REBLUR_FrontEnd_PackRadianceAndNormHitDist(d, REBLUR_FrontEnd_GetNormHitDist(td, z, HD, 1), true); out2[px] = REBLUR_FrontEnd_PackRadianceAndNormHitDist(c, REBLUR_FrontEnd_GetNormHitDist(ts, z, HD, m.y), true); }
	else { outp[px] = float4(d, td); out2[px] = float4(c, ts); }
#endif
#ifdef RRIN
	float4 m = material[px]; float3 n = sky ? float3(0, 0, 1) : unpacked(g.w); float2 at = was_at(px), here = px + 0.5, mirror = at; share w = share_of(rec2020(albedo[px].rgb), m, n, g.xyz, bare(px)); float3 all_ = w.d + w.s + 0.001, c = (t1[px].rgb * w.d + t3[px].rgb * w.s) / all_;
	if (!sky && m.y < 0.4) { float3 x = g.xyz + normalize(g.xyz - eye()) * t3[px].a; float4 q = mulc(P.o1.z, float4(x, 1)); if (q.w > 0.05) mirror = float2(q.x / q.w * 0.5 + 0.5, 0.5 - q.y / q.w * 0.5) * P.size; }
	outp[px] = float4(sky || bad(c) ? 0 : c, 1); viewz[px] = min(z, 60000); out2[px] = float4(n, sky ? 1 : m.y); g1[0][px] = float4(sky ? 0 : w.d / all_, 1); g1[1][px] = float4(sky ? 0 : w.s / all_, 1); g2[0][px] = at - here; g2[1][px] = mirror - here;
#endif
#ifdef UNPACK
	float4 d = t1[px], s = t3[px]; if (P.step == 2) { d = REBLUR_BackEnd_UnpackRadianceAndNormHitDist(d); s = REBLUR_BackEnd_UnpackRadianceAndNormHitDist(s); } else { d = RELAX_BackEnd_UnpackRadiance(d); s = RELAX_BackEnd_UnpackRadiance(s); }
	outp[px] = d; out2[px] = s;
#endif
}
#endif
