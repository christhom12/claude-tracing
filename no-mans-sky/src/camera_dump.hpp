// Camera constant-block helpers (v4).
// Once the scanner knows where the game's jittered projection matrix lives, the rest of the camera block
// (view matrix, camera position, previous-frame matrices, inverses) is almost always stored next to it.
// These helpers copy a 4 KB window around each projection hit and flag what each 16-byte row could be.
//
// Pure functions without C++ objects that need unwinding, so the copy can run under SEH.

#pragma once
#include <cstdint>
#include <cstring>
#include <cmath>

// Copies n bytes from possibly-unmapped memory. Returns false if the source faulted.
static inline bool safe_copy(void *dst, const void *src, size_t n)
{
	__try
	{
		memcpy(dst, src, n);
		return true;
	}
	__except (1)
	{
		return false;
	}
}

static inline float len3(const float *v) { return std::sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]); }
static inline float dot3(const float *a, const float *b) { return a[0] * b[0] + a[1] * b[1] + a[2] * b[2]; }

// A rotation block: three rows of 3 floats at stride 4 (f[0..2], f[4..6], f[8..10]) that are unit length
// and mutually perpendicular. This catches row-major 4x4, column-major 4x4 (the transpose of a rotation
// is also a rotation) and the 3x4 matrices many engines use for views.
// Returns 0 = no, 1 = rotation, 2 = identity (flagged separately: too common to mean anything).
static inline int test_rotation(const float *f, float eps = 2e-3f)
{
	const float *r0 = f, *r1 = f + 4, *r2 = f + 8;
	for (int i = 0; i < 12; ++i)
		if (!std::isfinite(f[i]))
			return 0;
	if (std::fabs(len3(r0) - 1.0f) > eps || std::fabs(len3(r1) - 1.0f) > eps || std::fabs(len3(r2) - 1.0f) > eps)
		return 0;
	if (std::fabs(dot3(r0, r1)) > eps || std::fabs(dot3(r0, r2)) > eps || std::fabs(dot3(r1, r2)) > eps)
		return 0;
	const bool ident = std::fabs(r0[0] - 1) < 1e-5f && std::fabs(r1[1] - 1) < 1e-5f && std::fabs(r2[2] - 1) < 1e-5f;
	return ident ? 2 : 1;
}

// A matrix that is a projection times a rotation (view-projection without translation, or a
// "camera-relative" view-projection): its rows 0..2 (column-vector layout) have lengths sx, sy, ... and
// row 3 is a unit vector (the view direction) because the perspective row is [0 0 +-1 0] * R.
// Checks both layouts. Returns 1 = rows layout, 2 = columns layout.
static inline int test_viewproj(const float *f, float sx, float sy, float eps = 0.01f)
{
	for (int i = 0; i < 16; ++i)
		if (!std::isfinite(f[i]))
			return 0;
	// Column-vector layout (rows): row0 = sx*right (+jitter*fwd), row1 = sy*up, row3 = +-fwd.
	{
		const float *r0 = f, *r1 = f + 4, *r3 = f + 12;
		if (std::fabs(len3(r3) - 1.0f) < eps && std::fabs(len3(r1) - sy) < eps * sy && std::fabs(len3(r0) - sx) < eps * sx * 2)
			return 1;
	}
	// Row-vector layout (columns): column c = f[c], f[4+c], f[8+c].
	{
		const float c0[3] = { f[0], f[4], f[8] }, c1[3] = { f[1], f[5], f[9] }, c3[3] = { f[3], f[7], f[11] };
		if (std::fabs(len3(c3) - 1.0f) < eps && std::fabs(len3(c1) - sy) < eps * sy && std::fabs(len3(c0) - sx) < eps * sx * 2)
			return 2;
	}
	return 0;
}
