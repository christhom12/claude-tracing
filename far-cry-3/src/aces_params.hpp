// ACES 1.x single-stage tone scale (SSTS): points and spline coefficients for a display's black and peak,
// after ACESlib.SSTS.ctl, with 18% grey placed at mid_nits (15 in the Academy's HDR transforms).
// The shader (shaders/aces.hlsli) evaluates the same spline; tests/test_aces.cpp compares the two.
#pragma once
#include <algorithm>
#include <cmath>

struct aces_ts
{
	double min_x, min_y, min_s, mid_x, mid_y, mid_s, max_x, max_y, max_s;   // log10 x, log10 y, slope
	double lo[6], hi[6];
	double y_min, y_max;
};

// Layout of cbuffer AcesParams (b1).
struct aces_cb
{
	float min[4], mid[4], max[4], lo[8], hi[8], range[4];
};

inline double aces_interp2(double x0, double y0, double x1, double y1, double x)
{
	double t = std::clamp((x - x0) / (x1 - x0), 0.0, 1.0);
	return y0 + t * (y1 - y0);
}

inline aces_ts aces_init(double y_min, double y_max, double exp_shift)
{
	const double MIN_STOP_RRT = -15, MIN_STOP_SDR = -6.5, MAX_STOP_SDR = 6.5, MAX_STOP_RRT = 18;
	double a_min = 0.18 * std::exp2(aces_interp2(std::log10(0.0001), MIN_STOP_RRT, std::log10(0.02), MIN_STOP_SDR, std::log10(y_min)));
	double a_max = 0.18 * std::exp2(aces_interp2(std::log10(48.0), MAX_STOP_SDR, std::log10(10000.0), MAX_STOP_RRT, std::log10(y_max)));
	aces_ts t{};
	t.min_x = std::log10(a_min); t.min_y = std::log10(y_min); t.min_s = 0;
	t.mid_x = std::log10(0.18);  t.mid_y = std::log10(4.8);   t.mid_s = 1.55;
	t.max_x = std::log10(a_max); t.max_y = std::log10(y_max); t.max_s = 0;
	// slope * (x + d) + (y - slope * x)
	auto at = [](double s, double y, double d) { return s * d + y; };
	double kl = (t.mid_x - t.min_x) / 3, kh = (t.max_x - t.mid_x) / 3;
	t.lo[0] = at(t.min_s, t.min_y, -0.5 * kl); t.lo[1] = at(t.min_s, t.min_y, 0.5 * kl);
	t.lo[3] = at(t.mid_s, t.mid_y, -0.5 * kl); t.lo[4] = at(t.mid_s, t.mid_y, 0.5 * kl);
	double pct_lo = aces_interp2(MIN_STOP_RRT, 0.18, MIN_STOP_SDR, 0.35, std::log2(a_min / 0.18));
	t.lo[2] = t.min_y + pct_lo * (t.mid_y - t.min_y); t.lo[5] = t.lo[4];
	t.hi[0] = at(t.mid_s, t.mid_y, -0.5 * kh); t.hi[1] = at(t.mid_s, t.mid_y, 0.5 * kh);
	t.hi[3] = at(t.max_s, t.max_y, -0.5 * kh); t.hi[4] = at(t.max_s, t.max_y, 0.5 * kh);
	double pct_hi = aces_interp2(MAX_STOP_SDR, 0.89, MAX_STOP_RRT, 0.90, std::log2(a_max / 0.18));
	t.hi[2] = t.mid_y + pct_hi * (t.max_y - t.mid_y); t.hi[5] = t.hi[4];
	// The exposure shift moves the points along x only; the coefficients are in y.
	double sh = exp_shift * std::log10(2.0);
	t.min_x -= sh; t.mid_x -= sh; t.max_x -= sh;
	t.y_min = y_min; t.y_max = y_max;
	return t;
}

inline double aces_spline3(double c0, double c1, double c2, double u)
{
	return u * u * (0.5 * c0 - c1 + 0.5 * c2) + u * (c1 - c0) + 0.5 * (c0 + c1);
}

inline double aces_ssts(const aces_ts &t, double x)
{
	double lx = std::log10(std::max(x, 1e-10)), ly;
	if (lx <= t.min_x) ly = lx * t.min_s + (t.min_y - t.min_s * t.min_x);
	else if (lx < t.mid_x)
	{
		double k = 3 * (lx - t.min_x) / (t.mid_x - t.min_x); int j = std::min(static_cast<int>(k), 2);
		ly = aces_spline3(t.lo[j], t.lo[j + 1], t.lo[j + 2], k - j);
	}
	else if (lx < t.max_x)
	{
		double k = 3 * (lx - t.mid_x) / (t.max_x - t.mid_x); int j = std::min(static_cast<int>(k), 2);
		ly = aces_spline3(t.hi[j], t.hi[j + 1], t.hi[j + 2], k - j);
	}
	else ly = lx * t.max_s + (t.max_y - t.max_s * t.max_x);
	return std::pow(10.0, ly);
}

// The tone scale rises monotonically between its end points, so bisection finds its inverse.
inline double aces_inv_ssts(const aces_ts &t, double y)
{
	double lo = t.min_x, hi = t.max_x;
	for (int i = 0; i < 200; ++i)
	{
		double m = 0.5 * (lo + hi);
		(aces_ssts(t, std::pow(10.0, m)) < y ? lo : hi) = m;
	}
	return std::pow(10.0, 0.5 * (lo + hi));
}

inline aces_ts aces_params(double y_min, double y_max, double mid_nits = 15)
{
	aces_ts t0 = aces_init(y_min, y_max, 0);
	double shift = std::log2(aces_inv_ssts(t0, mid_nits)) - std::log2(0.18);
	return aces_init(y_min, y_max, shift);
}

inline aces_cb aces_to_cb(const aces_ts &t)
{
	aces_cb c{};
	c.min[0] = float(t.min_x); c.min[1] = float(t.min_y); c.min[2] = float(t.min_s);
	c.mid[0] = float(t.mid_x); c.mid[1] = float(t.mid_y); c.mid[2] = float(t.mid_s);
	c.max[0] = float(t.max_x); c.max[1] = float(t.max_y); c.max[2] = float(t.max_s);
	for (int i = 0; i < 6; ++i) { c.lo[i] = float(t.lo[i]); c.hi[i] = float(t.hi[i]); }
	c.range[0] = float(t.y_min); c.range[1] = float(t.y_max);
	return c;
}
