// Grooves, bricks, plates: what parallax and normal maps only paint on. The game moves the texture by its relief before it writes the materials, so the normals
// in the picture show where the relief is, but nothing else knows about it. Here its height along a few lines in the surface is put together from those normals:
// what stands higher hides a part of the sky, and the sun when it is low. Measured in the world, so it stays the same while you move.
// t1 = place and normal of each pixel
struct relief_t { float open, sun; };
relief_t relief(int2 px)
{
	relief_t o; o.open = o.sun = 1; float4 g = t1[px]; if (P.relief <= 0 || g.w > 1e20) return o;
	float far_ = distance(g.xyz, eye()), reach = P.relief_reach; float3 n = unpacked(g.w), p = g.xyz; int2 last = (int2)P.size - 1;
	// the surface itself, without the painted relief: along each axis the neighbour that goes on straighter
	float4 l = t1[max(px - int2(1, 0), 0)], r = t1[min(px + int2(1, 0), last)], u = t1[max(px - int2(0, 1), 0)], d = t1[min(px + int2(0, 1), last)]; if (max(max(l.w, r.w), max(u.w, d.w)) > 1e20) return o;
	float3 tx = distance(l.xyz, p) < distance(r.xyz, p) ? p - l.xyz : r.xyz - p, ty = distance(u.xyz, p) < distance(d.xyz, p) ? p - u.xyz : d.xyz - p, ng = cross(tx, ty); float ll = length(ng); if (!(ll > 0)) return o; ng /= ll; if (dot(ng, eye() - p) < 0) ng = -ng;
	float seen = saturate(reach / max(length(tx), 1e-6) / 4 - 0.5); if (seen <= 0 || dot(n, ng) < 0.3) return o;
	float3 to = sun(); bool lit = dot(to, to) > 0.5; if (lit) to = normalize(to); float up = dot(to, ng); float3 w0 = to - ng * up; float flat_ = length(w0); lit = lit && up > 0.02 && flat_ > 0.05; w0 = flat_ > 0.05 ? w0 / flat_ : normalize(tx); float3 w1 = cross(ng, w0);
	float4 c0 = mulc(P.o1.w, float4(p, 1)); float2 uv0 = c0.xy / c0.w; float hide = 0; static const int K = 6;
	for (uint i = 0; i < 3; ++i)
	{
		float3 w = i == 0 ? w0 : i == 1 ? w0 * -0.5 + w1 * 0.866 : w0 * -0.5 - w1 * 0.866; float4 c = mulc(P.o1.w, float4(p + w * reach, 1)); float2 way = (c.xy / c.w - uv0) * float2(0.5, -0.5) * P.size;
		float s[2][K + 1], mean = 0, have = 0, own = -dot(n, w) / max(dot(n, ng), 0.2);
		for (uint j = 0; j < 2; ++j)
		{
			bool on = true; s[j][0] = own;
			for (int k = 1; k <= K; ++k)
			{
				int2 q = px + (int2)round(way * (j ? -1 : 1) * k / K); float4 h = t1[clamp(q, 0, last)]; on = on && h.w < 1e20 && abs(dot(h.xyz - p, ng)) < 0.002 * far_ + 0.02 * reach; float3 m = on ? unpacked(h.w) : 0;
				on = on && dot(m, ng) > 0.2; s[j][k] = on ? -dot(m, w) / dot(m, ng) : 1e9; if (on) { mean += s[j][k]; have += 1; }
			}
		}
		mean = (mean + own) / (have + 1);      // a bend of the whole surface is no groove
		float step_ = reach / K, tall[2];
		for (uint a = 0; a < 2; ++a)
		{
			float h = 0; tall[a] = 0; for (int k = 1; k <= K && s[a][k] < 1e8; ++k) { h += ((s[a][k] + s[a][k - 1]) * 0.5 - mean) * step_ * (a ? -1 : 1); tall[a] = max(tall[a], h / (k * step_) * (1 - (k - 1.0) / K)); }
			hide += tall[a] * tall[a] / (1 + tall[a] * tall[a]);
		}
		if (!i && lit) { float low = up / flat_; o.sun = 1 - saturate((tall[0] - low) / (0.25 * low + 0.06)); }
	}
	o.open = 1 - saturate(hide / 6 * 1.6); o.open = lerp(1, o.open, saturate(P.relief) * seen); o.sun = lerp(1, o.sun, saturate(P.relief) * seen); return o;
}
