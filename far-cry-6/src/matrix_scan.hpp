// Projection-matrix scanner: finds perspective projection matrices in CPU-visible memory
// (the game's persistently mapped upload buffers) and extracts their sub-pixel jitter.
//
// A D3D perspective projection has a fixed shape. In row-vector layout (HLSL mul(v, M), "layout A"):
//   [ sx  0   0   0 ]
//   [ 0   sy  0   0 ]
//   [ jx  jy  a  +-1 ]
//   [ 0   0   b   0 ]
// The column-vector / transposed layout ("layout B") has jx, jy at [0][2], [1][2] and +-1 at [3][2].
// sy / sx equals the aspect ratio. The TAA jitter (in NDC units) sits in jx / jy.
//
// No C++ objects with destructors live in scan_region, so it can be wrapped in SEH (__try)
// to survive a buffer being freed mid-scan.

#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>

struct proj_hit
{
	uint64_t resource;
	uint64_t offset;
	int layout;      // 0 = A (jitter at m[8], m[9]), 1 = B (jitter at m[2], m[6])
	float sx, sy;
	float jx, jy;    // NDC units
	float z_a, z_b;  // depth terms (identify near/far / reversed-Z)
};

static inline bool approx(float v, float target, float eps) { return std::fabs(v - target) <= eps; }

// Tests one 16-float candidate. Returns true and fills hit when it looks like a perspective projection.
static inline bool test_projection(const float *m, float aspect, proj_hit &hit)
{
	const float sx = m[0], sy = m[5];
	if (!(sx > 0.05f && sx < 20.0f && sy > 0.05f && sy < 20.0f))
		return false;
	if (!approx(sy / sx, aspect, 0.02f * aspect))
		return false;
	if (std::fabs(m[1]) > 1e-3f || std::fabs(m[4]) > 1e-3f)
		return false;

	// Layout A: row 2 = [jx jy a +-1], row 3 = [0 0 b 0], column 3 of rows 0/1 = 0.
	if (approx(std::fabs(m[11]), 1.0f, 1e-4f) && std::fabs(m[15]) < 1e-6f &&
		std::fabs(m[3]) < 1e-6f && std::fabs(m[7]) < 1e-6f && std::fabs(m[12]) < 1e-6f && std::fabs(m[13]) < 1e-6f &&
		std::fabs(m[8]) < 0.05f && std::fabs(m[9]) < 0.05f)
	{
		hit.layout = 0; hit.sx = sx; hit.sy = sy; hit.jx = m[8]; hit.jy = m[9]; hit.z_a = m[10]; hit.z_b = m[14];
		return true;
	}
	// Layout B (transposed): column 2 = [jx jy a +-1]^T, row 3 = [0 0 +-1 0].
	if (approx(std::fabs(m[14]), 1.0f, 1e-4f) && std::fabs(m[15]) < 1e-6f &&
		std::fabs(m[12]) < 1e-6f && std::fabs(m[13]) < 1e-6f && std::fabs(m[3]) < 1e-6f && std::fabs(m[7]) < 1e-6f &&
		std::fabs(m[2]) < 0.05f && std::fabs(m[6]) < 0.05f)
	{
		hit.layout = 1; hit.sx = sx; hit.sy = sy; hit.jx = m[2]; hit.jy = m[6]; hit.z_a = m[10]; hit.z_b = m[11];
		return true;
	}
	return false;
}

// Scans [data, data + size) at 16-byte alignment. Copies through a cached staging buffer in chunks,
// because reading write-combined upload memory one float at a time is extremely slow.
// Returns number of hits written (up to max_hits).
static inline size_t scan_region(const uint8_t *data, uint64_t size, uint64_t resource, float aspect,
	proj_hit *hits, size_t max_hits, uint8_t *staging, size_t staging_size)
{
	size_t count = 0;
	if (size < 64 || staging_size < 4096)
		return 0;
	const uint64_t step = staging_size - 64; // overlap so matrices spanning chunk borders are still seen
	for (uint64_t base = 0; base + 64 <= size && count < max_hits; base += step)
	{
		const uint64_t n = (size - base) < staging_size ? (size - base) : staging_size;
		memcpy(staging, data + base, static_cast<size_t>(n));
		for (uint64_t o = 0; o + 64 <= n && count < max_hits; o += 16)
		{
			float m[16];
			memcpy(m, staging + o, 64);
			proj_hit h;
			if (test_projection(m, aspect, h))
			{
				// Skip duplicates from the chunk overlap.
				const uint64_t abs_off = base + o;
				if (count > 0 && hits[count - 1].resource == resource && hits[count - 1].offset == abs_off)
					continue;
				h.resource = resource;
				h.offset = abs_off;
				hits[count++] = h;
			}
		}
		if (n < staging_size)
			break;
	}
	return count;
}

#ifdef _MSC_VER
// SEH wrapper: a mapped buffer can be released by the game while we read it.
static inline size_t scan_region_safe(const uint8_t *data, uint64_t size, uint64_t resource, float aspect,
	proj_hit *hits, size_t max_hits, uint8_t *staging, size_t staging_size, bool *faulted)
{
	__try
	{
		*faulted = false;
		return scan_region(data, size, resource, aspect, hits, max_hits, staging, staging_size);
	}
	__except (1)
	{
		*faulted = true;
		return 0;
	}
}
#endif
