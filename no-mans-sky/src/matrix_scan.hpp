// Finds perspective projection matrices in a block of constants and reads their sub-pixel jitter.
// From the Far Cry 6 project, changed for Vulkan: sy may be negative (flipped clip space).
//
// Layout A (row vectors, HLSL mul(v, M)):  [sx 0 0 0] [0 sy 0 0] [jx jy a +-1] [0 0 b 0]
// Layout B (column vectors) is its transpose. |sy / sx| is the aspect ratio.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>

struct proj_hit
{
	uint64_t resource, offset;
	int layout;        // 0 = A, 1 = B
	float sx, sy;      // sy keeps its sign
	float jx, jy;      // NDC units
	float z_a, z_b;    // depth terms: a ~ 0 = reversed-Z, a ~ +-1 = normal
	float w;           // +1 or -1: the view direction
};

static inline bool approx(float v, float target, float eps) { return std::fabs(v - target) <= eps; }

static inline bool test_projection(const float *m, float aspect, float aspect_tol, proj_hit &h)
{
	const float sx = m[0], sy = std::fabs(m[5]);
	if (!(sx > 0.05f && sx < 20.0f && sy > 0.05f && sy < 20.0f)) return false;
	if (!approx(sy / sx, aspect, aspect_tol * aspect)) return false;
	if (std::fabs(m[1]) > 1e-3f || std::fabs(m[4]) > 1e-3f) return false;
	if (!std::isfinite(m[10]) || !std::isfinite(m[11]) || !std::isfinite(m[14])) return false;
	const auto zero = [&](int i) { return std::fabs(m[i]) < 1e-6f; };
	if (approx(std::fabs(m[11]), 1.0f, 1e-4f) && zero(15) && zero(3) && zero(7) && zero(12) && zero(13) &&
		std::fabs(m[8]) < 0.05f && std::fabs(m[9]) < 0.05f && m[14] != 0.0f)
	{
		h.layout = 0; h.sx = sx; h.sy = m[5]; h.jx = m[8]; h.jy = m[9]; h.z_a = m[10]; h.z_b = m[14]; h.w = m[11];
		return true;
	}
	if (approx(std::fabs(m[14]), 1.0f, 1e-4f) && zero(15) && zero(12) && zero(13) && zero(3) && zero(7) &&
		std::fabs(m[2]) < 0.05f && std::fabs(m[6]) < 0.05f && m[11] != 0.0f)
	{
		h.layout = 1; h.sx = sx; h.sy = m[5]; h.jx = m[2]; h.jy = m[6]; h.z_a = m[10]; h.z_b = m[11]; h.w = m[14];
		return true;
	}
	return false;
}

// The data is our own readback copy (cached, can't vanish), so no staging or SEH is needed here.
static inline size_t scan_block(const uint8_t *data, uint64_t size, uint64_t resource, uint64_t base, float aspect, float tol,
	proj_hit *hits, size_t max_hits)
{
	size_t n = 0;
	for (uint64_t o = 0; o + 64 <= size && n < max_hits; o += 16)
	{
		float m[16];
		memcpy(m, data + o, 64);
		proj_hit h;
		if (!test_projection(m, aspect, tol, h)) continue;
		h.resource = resource; h.offset = base + o;
		hits[n++] = h;
	}
	return n;
}
