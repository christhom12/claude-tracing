// FC6 RTGI: reuse textures for ReSTIR PT Enhanced (shaders/p1_pt.hlsl), after section 3.1 of Lin, Kettunen, Wyman 2026:
// tiles in which every pixel holds the offset to a partner, and the partner the offset back. Pairs start side by side and
// are carried apart by shuffling 2x2 blocks; n = sigma^2 / 2 rounds give offsets with a standard deviation of sigma pixels.
#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>

static constexpr int REUSE_N[3] = { 254, 230, 210 };   // different sizes: their repeats don't line up
static constexpr uint32_t REUSE_BYTES = ((254 * 254 + 230 * 230 + 210 * 210) * 2 + 255) & ~255u;

static void reuse_make(float sigma, uint8_t *out)   // int8 x, int8 y per pixel
{
	uint32_t s = 0x2545F491; const auto rnd = [&] { s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s; };
	sigma = std::min(std::max(sigma, 0.8f), 30.0f);
	const int rounds = std::max(1, static_cast<int>(sigma * sigma / 2 + 1.46f / sigma - 1.76f / (sigma * sigma) + 0.656f / (sigma * sigma * sigma) + 0.5f));
	for (const int n : REUSE_N)
	{
		std::vector<int> id(n * n), first(n * n / 2, -1);
		for (int i = 0; i < n * n; ++i) id[i] = i / 2;
		for (int r = 0; r < rounds; ++r)
			for (int y = r & 1; y < n + (r & 1); y += 2) for (int x = r & 1; x < n + (r & 1); x += 2)
			{
				const int x1 = (x + 1) % n, y1 = (y + 1) % n; int *c[4] = { &id[y % n * n + x % n], &id[y % n * n + x1], &id[y1 * n + x % n], &id[y1 * n + x1] };
				for (int i = 3; i > 0; --i) std::swap(*c[i], *c[rnd() % (i + 1)]);
			}
		const auto put = [&](int at, int to)
		{
			int dx = to % n - at % n, dy = to / n - at / n;
			if (dx > n / 2) dx -= n; else if (dx < -n / 2) dx += n;   // the short way round: the tile repeats
			if (dy > n / 2) dy -= n; else if (dy < -n / 2) dy += n;
			out[at * 2] = static_cast<uint8_t>(static_cast<int8_t>(dx)); out[at * 2 + 1] = static_cast<uint8_t>(static_cast<int8_t>(dy));
		};
		for (int i = 0; i < n * n; ++i) { int &f = first[id[i]]; if (f < 0) f = i; else { put(i, f); put(f, i); } }
		out += n * n * 2;
	}
}
