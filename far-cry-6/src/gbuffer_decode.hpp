// G-buffer decoding by search (Phase 2).
//
// FC6's G-buffer is RGBA8, RGBA8, RGBA8, RG8 with no documentation. Instead of guessing, the add-on samples
// ~1300 pixels: for each one it stores the true surface normal (computed from depth, in world and view space)
// and the raw values of all four targets. This header scores every plausible normal encoding against that
// ground truth: RGB, octahedral (any channel pair) and two-channel + reconstructed Z, in world or view space,
// with every axis order and sign. The best-scoring encoding is FC6's.

#pragma once
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <string>
#include <vector>

struct gb_sample
{
	float nw[3], nv[3];   // geometric normal from depth: world, view space
	float depth, valid;   // valid = 1 if the depth-derived normal is reliable (flat neighbourhood)
	float rt[4][4];       // raw UNORM values of G-buffer targets 0..3 (target 3 is RG8: b = a = 0)
};
static_assert(sizeof(gb_sample) == 96, "matches the shader's layout");

struct gb_candidate
{
	std::string name;
	float mean_dot = -2, frac_good = 0;   // mean cos(angle) to the true normal, fraction within ~25 degrees
};

namespace gbd
{
	inline void norm(float v[3]) { const float l = std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); if (l > 1e-6f) { v[0] /= l; v[1] /= l; v[2] /= l; } }

	inline void oct_decode(float x, float y, float n[3])
	{
		n[0] = x * 2 - 1; n[1] = y * 2 - 1; n[2] = 1 - std::fabs(n[0]) - std::fabs(n[1]);
		const float t = std::max(-n[2], 0.0f);
		n[0] += n[0] >= 0 ? -t : t;
		n[1] += n[1] >= 0 ? -t : t;
		norm(n);
	}

	// 48 signed axis permutations
	inline void permute(const float in[3], int p, float out[3])
	{
		static const int perm[6][3] = { {0,1,2}, {0,2,1}, {1,0,2}, {1,2,0}, {2,0,1}, {2,1,0} };
		const int *q = perm[p / 8];
		for (int i = 0; i < 3; ++i)
			out[i] = in[q[i]] * (((p % 8) >> i) & 1 ? -1.0f : 1.0f);
	}
	inline const char *perm_name(int p)
	{
		static char buf[48];
		static const char *ax[6] = { "xyz", "xzy", "yxz", "yzx", "zxy", "zyx" };
		snprintf(buf, sizeof(buf), "%s%s%s%s", ax[p / 8], (p & 1) ? " -x" : "", (p & 2) ? " -y" : "", (p & 4) ? " -z" : "");
		return buf;
	}
}

// Returns encodings sorted best first.
inline std::vector<gb_candidate> rank_normal_encodings(const gb_sample *s, size_t n, size_t keep = 8)
{
	using namespace gbd;
	struct source { std::string name; int kind; int rt, a, b, c; };   // kind 0 = rgb, 1 = oct(a,b), 2 = xy + recon z
	std::vector<source> src;
	const char ch[4] = { 'r', 'g', 'b', 'a' };
	for (int r = 0; r < 4; ++r)
	{
		const int nc = r == 3 ? 2 : 4;
		if (r < 3)
		{
			src.push_back({ "RT" + std::to_string(r) + ".rgb", 0, r, 0, 1, 2 });
			src.push_back({ "RT" + std::to_string(r) + ".gba", 0, r, 1, 2, 3 });
		}
		for (int a = 0; a < nc; ++a)
			for (int b = 0; b < nc; ++b)
				if (a != b)
				{
					const std::string pair = "RT" + std::to_string(r) + "." + ch[a] + ch[b];
					src.push_back({ pair + " octahedral", 1, r, a, b, 0 });
					if (a < b) src.push_back({ pair + " +reconstructed z", 2, r, a, b, 0 });
				}
	}

	std::vector<gb_candidate> all;
	std::vector<float> dec(n * 3);
	for (const auto &so : src)
	{
		size_t valid = 0;
		for (size_t i = 0; i < n; ++i)
		{
			float *d = &dec[i * 3];
			const float *v = s[i].rt[so.rt];
			if (so.kind == 0) { d[0] = v[so.a] * 2 - 1; d[1] = v[so.b] * 2 - 1; d[2] = v[so.c] * 2 - 1; norm(d); }
			else if (so.kind == 1) oct_decode(v[so.a], v[so.b], d);
			else { d[0] = v[so.a] * 2 - 1; d[1] = v[so.b] * 2 - 1; d[2] = std::sqrt(std::max(0.0f, 1 - d[0] * d[0] - d[1] * d[1])); }
			valid += s[i].valid > 0.5f;
		}
		if (valid < 16)
			continue;
		for (int space = 0; space < 2; ++space)
			for (int p = 0; p < 48; ++p)
			{
				double sum = 0; size_t good = 0;
				for (size_t i = 0; i < n; ++i)
				{
					if (s[i].valid < 0.5f) continue;
					float q[3];
					permute(&dec[i * 3], p, q);
					const float *t = space ? s[i].nv : s[i].nw;
					const float dt = q[0] * t[0] + q[1] * t[1] + q[2] * t[2];
					sum += dt;
					good += dt > 0.9f;
				}
				gb_candidate c;
				c.name = so.name + (space ? " view-space " : " world-space ") + perm_name(p);
				c.mean_dot = static_cast<float>(sum / valid);
				c.frac_good = static_cast<float>(good) / valid;
				all.push_back(c);
			}
	}
	std::sort(all.begin(), all.end(), [](const gb_candidate &a, const gb_candidate &b) { return a.mean_dot > b.mean_dot; });
	if (all.size() > keep) all.resize(keep);
	return all;
}

// One line per channel: mean, std, min, max and how often it sits at exactly 0 or 1 (flags, masks).
inline std::vector<std::string> channel_stats(const gb_sample *s, size_t n)
{
	std::vector<std::string> out;
	const char ch[4] = { 'r', 'g', 'b', 'a' };
	for (int r = 0; r < 4; ++r)
		for (int c = 0; c < (r == 3 ? 2 : 4); ++c)
		{
			double sum = 0, sq = 0; float mn = 1, mx = 0; size_t z = 0, o = 0, cnt = 0;
			for (size_t i = 0; i < n; ++i)
			{
				if (s[i].depth <= 0) continue;   // sky
				const float v = s[i].rt[r][c];
				sum += v; sq += v * v; mn = std::min(mn, v); mx = std::max(mx, v);
				z += v < 0.5f / 255; o += v > 254.5f / 255; ++cnt;
			}
			if (!cnt) continue;
			const double m = sum / cnt, sd = std::sqrt(std::max(0.0, sq / cnt - m * m));
			char b[160];
			snprintf(b, sizeof(b), "RT%d.%c: mean %.3f  std %.3f  min %.3f  max %.3f  zeros %4.1f%%  ones %4.1f%%",
				r, ch[c], m, sd, mn, mx, 100.0 * z / cnt, 100.0 * o / cnt);
			out.push_back(b);
		}
	return out;
}
