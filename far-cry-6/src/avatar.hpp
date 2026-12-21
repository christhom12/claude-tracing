// FC6 RTGI: the player's body for the ray tracing, dressed as co-op partners see them. Included by entities.hpp.
//
// In first person FC6 draws only arms, trousers and shoes. Its outfit files name a mesh for the first-person and one for
// the third-person view of every piece (outfits.h). What FC6 draws at the player's place is recognized by its triangle
// counts; the matching third-person meshes are read (never written) from the player's own installation, on a thread.
//   archives  data_final\pc\**\*.fat: "2TAF", count at 20, 20 bytes each: hash, size and packing, place and packed size; LZ4
//   meshes    "HSEM" chunks: NODE the skeleton (names, parents, places), CLUS per LOD and part: counts, bone palette,
//             LODS vertices (position s16 x PCMP's scale, weights and bones u8) and indices
// The bones follow 13 rigid pieces, posed to the eyes, the ground and the way the player walks.
#pragma once
#include "outfits.h"
#include <windows.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <unordered_set>
#include <vector>

static constexpr UINT AV_PARTS = 16, AV_BONES = 13, AV_MAX_CORNERS = 72000;   // parts: 0 chest, then left / right: 1 upper arms, 3 forearms, 5 hands, 7 thighs, 9 calves, 11 feet; 13 hips, 14 neck and head, 15 waist
struct av_v3 { float x, y, z; };
static av_v3 operator+(av_v3 a, av_v3 b) { return { a.x + b.x, a.y + b.y, a.z + b.z }; }
static av_v3 operator-(av_v3 a, av_v3 b) { return { a.x - b.x, a.y - b.y, a.z - b.z }; }
static av_v3 operator*(av_v3 a, float s) { return { a.x * s, a.y * s, a.z * s }; }
static float av_dot(av_v3 a, av_v3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
static av_v3 av_cross(av_v3 a, av_v3 b) { return { a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x }; }
static av_v3 av_norm(av_v3 a) { const float l = std::sqrt(av_dot(a, a)); return l > 1e-8f ? a * (1 / l) : av_v3{ 0, 0, 1 }; }

struct av_vert { av_v3 p; uint8_t part[4]; float w[4]; };
struct av_body_mesh { std::vector<av_vert> v; std::vector<uint32_t> i; uint32_t arms_from = 0, head_to = 0; int pieces = 0; };   // i: triangles, the head's first, those of forearms and hands last
struct av_choice { uint64_t h[12] = {}; int sex = 0; uint32_t known = 0; bool operator==(const av_choice &o) const { return memcmp(h, o.h, sizeof(h)) == 0; } };   // by slot: 0 skin 1 head 2 hair, then outfits.h's

struct av_reader
{
	struct place { std::wstring file; uint64_t at; uint32_t size, packed, kind; };
	std::vector<std::filesystem::path> fats;
	static bool read(const std::wstring &f, uint64_t at, uint64_t n, std::vector<uint8_t> &o)
	{
		HANDLE h = CreateFileW(f.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
		if (h == INVALID_HANDLE_VALUE) return false;
		LARGE_INTEGER s; if (!n && GetFileSizeEx(h, &s)) n = s.QuadPart;
		LARGE_INTEGER p; p.QuadPart = static_cast<LONGLONG>(at); DWORD got = 0;
		const bool ok = n && n < 256u << 20 && SetFilePointerEx(h, p, nullptr, FILE_BEGIN) && (o.resize(static_cast<size_t>(n)), ReadFile(h, o.data(), static_cast<DWORD>(n), &got, nullptr)) && got == n;
		CloseHandle(h); return ok;
	}
	static bool lz4(const std::vector<uint8_t> &b, std::vector<uint8_t> &o)
	{
		const size_t n = b.size(), cap = o.size(); size_t i = 0, p = 0;
		while (i < n)
		{
			const uint32_t t = b[i++]; size_t l = t >> 4;
			if (l == 15) { uint8_t x; do { if (i >= n) return false; x = b[i++]; l += x; } while (x == 255); }
			if (i + l > n || p + l > cap) return false;
			memcpy(o.data() + p, b.data() + i, l); p += l; i += l;
			if (i + 2 > n) break;
			const size_t d = b[i] | b[i + 1] << 8; i += 2; l = t & 15;
			if (l == 15) { uint8_t x; do { if (i >= n) return false; x = b[i++]; l += x; } while (x == 255); }
			l += 4; if (!d || d > p || p + l > cap) return false;
			for (; l; --l, ++p) o[p] = o[p - d];
		}
		return p == cap;
	}
	// all wanted files in one pass over the lists; the patch archive wins
	std::vector<std::vector<uint8_t>> get(const std::filesystem::path &dir, const uint64_t *h, int n)
	{
		std::vector<std::vector<uint8_t>> out(n); std::vector<place> at(n); std::error_code ec;
		if (fats.empty())
		{
			for (std::filesystem::recursive_directory_iterator it(dir, ec), end; !ec && it != end; it.increment(ec)) if (it->path().extension() == L".fat") fats.push_back(it->path());
			std::stable_partition(fats.begin(), fats.end(), [](const auto &p) { return p.filename() != L"patch.fat"; });
		}
		std::vector<uint8_t> b;
		for (const auto &f : fats)
		{
			if (!read(f.wstring(), 0, 0, b) || b.size() < 24 || memcmp(b.data(), "2TAF", 4) != 0) continue;
			uint32_t c; memcpy(&c, &b[20], 4); std::wstring dat = f.wstring(); dat.replace(dat.size() - 3, 3, L"dat");
			for (uint32_t i = 0; i < c && 24 + (i + 1) * size_t(20) <= b.size(); ++i)
			{
				uint32_t x[5]; memcpy(x, &b[24 + i * size_t(20)], 20); const uint64_t k = uint64_t(x[0]) << 32 | x[1];
				for (int j = 0; j < n; ++j) if (h[j] && h[j] == k) at[j] = { dat, (uint64_t(x[3]) << 3 | x[4] >> 29) << 4, x[2] >> 2, x[4] & 0x1fffffff, x[2] & 3 };
			}
		}
		for (int j = 0; j < n; ++j)
		{
			if (!at[j].packed || at[j].size > 64u << 20 || !read(at[j].file, at[j].at, at[j].packed, b)) continue;
			if (!at[j].kind) out[j] = b; else { out[j].resize(at[j].size); if (!lz4(b, out[j])) out[j].clear(); }
		}
		return out;
	}
};

static int av_part_of(const std::string &s)
{
	static const struct { const char *n; int p; } K[] = { { "Hips", 13 }, { "Spine", 15 }, { "Spine1", 0 }, { "Spine2", 0 }, { "Neck", 14 }, { "Head", 14 }, { "LeftShoulder", 0 }, { "RightShoulder", 0 }, { "LeftArm", 1 }, { "RightArm", 2 },
		{ "LeftForeArm", 3 }, { "RightForeArm", 4 }, { "LeftHand", 5 }, { "RightHand", 6 }, { "LeftUpLeg", 7 }, { "RightUpLeg", 8 }, { "LeftLeg", 9 }, { "RightLeg", 10 }, { "LeftFoot", 11 }, { "RightFoot", 12 } };
	for (const auto &k : K) if (s == k.n) return k.p;
	return -1;
}

// One piece into the body: the finest LOD with at most `most` triangles (or the coarsest). Everything is checked: a file of another version adds nothing.
static bool av_add(const std::vector<uint8_t> &b, uint32_t most, av_body_mesh &o)
{
	if (b.size() < 64 || memcmp(b.data(), "HSEM", 4) != 0) return false;
	const auto u = [&](size_t at) { uint32_t v = 0; if (at + 4 <= b.size()) memcpy(&v, &b[at], 4); return v; };
	const auto h = [&](size_t at) { uint16_t v = 0; if (at + 2 <= b.size()) memcpy(&v, &b[at], 2); return v; };
	const auto f = [&](size_t at) { float v = 0; if (at + 4 <= b.size()) memcpy(&v, &b[at], 4); return v; };
	size_t node = 0, clus = 0, cend = 0, lods = 0, pcmp = 0;
	const auto walk = [&](const auto &self, size_t a, size_t e) -> void
	{
		while (a + 20 <= e)
		{
			const uint32_t t = u(a), all = u(a + 8), data = u(a + 12); if (all < 20 || a + all > e) return;
			if (t == 'NODE') node = a + 20; else if (t == 'CLUS') { clus = a + 20; cend = clus + data; } else if (t == 'LODS') lods = a + 20; else if (t == 'PCMP') pcmp = a + 20;
			if (u(a + 16) && data < all - 20) self(self, a + 20, a + all - data);
			a += all;
		}
	};
	walk(walk, 32, b.size());
	if (!node || !clus || !lods || !pcmp) return false;
	const uint32_t nn = u(node); if (nn == 0 || nn > 4096) return false;
	std::vector<uint8_t> part(nn); size_t at = node + 4;
	for (uint32_t i = 0; i < nn; ++i)
	{
		const uint32_t pa = u(at + 12), len = u(at + 68); if (len > 256 || at + 72 + len + 1 > b.size()) return false;
		const int p = av_part_of(std::string(reinterpret_cast<const char *>(&b[at + 72]), len));
		part[i] = static_cast<uint8_t>(p >= 0 ? p : pa < i ? part[pa] : 0); at += 73 + len;
	}
	const uint32_t nl = u(lods); size_t c = clus, l = lods + 8; const float scale = f(pcmp + 4);
	if (nl == 0 || nl > 16 || !(scale > 1e-7f && scale < 1e-2f)) return false;
	std::vector<size_t> groups;   // CLUS: groups of parts, each 4 + 1200 per part
	while (c + 4 <= cend && groups.size() < 256) { const uint32_t nc = u(c); if (nc == 0 || nc > 64 || c + 4 + nc * size_t(1200) > cend) break; groups.push_back(c); c += 4 + nc * size_t(1200); }
	for (uint32_t k = 0; k < nl; ++k)
	{
		const uint32_t nd = u(l + 4); if (nd == 0 || nd > 64 || l + 12 + nd * size_t(36) > b.size()) return false;
		// draws: 0 vertices' place, 4 (group, part), 6 first index, 7 first vertex, 8 last; then the vertices, then the indices' count and they
		const size_t calls = l + 8, vsize = u(calls + nd * 36), vb = ((calls + nd * 36 + 4) + 15) & ~size_t(15);
		if (vsize > b.size() || vb + vsize + 4 > b.size()) return false;
		const size_t total = u(vb + vsize), ib = (vb + vsize + 4 + 15) & ~size_t(15);
		if (ib + total * 2 > b.size()) return false;
		struct call { uint32_t start, lo, nv, first, nt, stride; size_t rec; } cs[64]; uint32_t tris = 0;
		for (uint32_t j = 0; j < nd; ++j)
		{
			const size_t d = calls + j * 36; const uint32_t gr = u(d + 16), ci = u(d + 20);
			if (gr >= groups.size() || ci >= u(groups[gr]) || u(d + 32) < u(d + 28)) return false;
			call &q = cs[j]; q.rec = groups[gr] + 4 + ci * size_t(1200);
			q.start = u(d); q.lo = u(d + 28); q.nv = u(d + 32) - q.lo + 1; q.first = u(d + 24); q.nt = h(q.rec + 2); q.stride = h(q.rec + 12);
			if (q.nv > 65536 || q.first + size_t(q.nt) * 3 > total) return false;
			tris += q.nt;
		}
		if (tris <= most || k + 1 == nl)
		{
			for (uint32_t j = 0; j < nd; ++j)
			{
				const size_t r = cs[j].rec; const uint32_t nt = cs[j].nt, nv = cs[j].nv, stride = cs[j].stride, first = cs[j].first, lo = cs[j].lo, start = cs[j].start;
				if (stride != 16 && stride != 24) continue;
				const uint32_t base = static_cast<uint32_t>(o.v.size());
				if (start + (lo + size_t(nv)) * stride > vsize || ib + (first + size_t(nt) * 3) * 2 > b.size()) return false;
				for (uint32_t i = 0; i < nv; ++i)
				{
					const size_t q = vb + start + size_t(lo + i) * stride; int16_t s[3]; memcpy(s, &b[q], 6);
					av_vert v = {}; v.p = { s[0] * scale, s[1] * scale, s[2] * scale };
					float w[AV_PARTS] = {};
					for (uint32_t x = 0; x < (stride == 24 ? 8u : 4u); ++x)
					{
						const uint8_t we = b[q + (x < 4 ? 8 : 16) + (x & 3)], bo = b[q + (x < 4 ? 12 : 20) + (x & 3)]; if (!we) continue;
						const uint16_t nd = h(r + 164 + bo * size_t(2)); w[nd < nn ? part[nd] : 0] += we;
					}
					float sum = 0; for (int x = 0; x < 4; ++x) { const int m = static_cast<int>(std::max_element(w, w + AV_PARTS) - w); v.part[x] = static_cast<uint8_t>(m); v.w[x] = w[m]; sum += w[m]; w[m] = 0; }
					if (sum > 0) for (float &x : v.w) x /= sum; else v.w[0] = 1;
					o.v.push_back(v);
				}
				for (uint32_t i = 0; i < nt * 3; ++i) { const uint32_t x = h(ib + (first + size_t(i)) * 2); if (x < lo || x >= lo + nv) return false; o.i.push_back(base + x - lo); }
			}
			++o.pieces; return true;
		}
		l = ib + total * size_t(2);   // the next LOD: its distance first
	}
	return false;
}

static struct
{
	std::shared_ptr<const av_body_mesh> mesh; std::atomic<bool> busy{ false };
	std::atomic<int> sex{ 0 };   // the player's choice: 0 find out, 1 male, 2 female
	float votes[3] = {};         // what the pieces seen so far say, slowly forgotten
	av_choice have, want; std::unordered_set<uint32_t> seen; std::vector<std::string> log; std::mutex m;   // m: mesh, log
	int held_for = 0, sex_had = 0;
	bool tried = false; float root[3] = { 0, 0, -1.62f }; bool rooted = false; uint64_t check = 0;
	std::filesystem::path dir;   // tests set it
} av;

// What the player wears, from the index counts of the draws at their place.
static av_choice av_match(const std::unordered_set<uint32_t> &seen, float votes[3], int sex)
{
	uint32_t by_sex[3] = {}, best[12] = {}; const outfit_piece *pick[12] = {};
	const auto score = [&](const outfit_piece &o) { uint32_t hit = 0, all = 0; for (uint16_t t : o.tris) { all += t; if (t >= 60 && seen.count(t * 3u)) hit += t; } return hit >= 250 && hit * 10 >= all * 7 ? hit : 0u; };
	// Proof of a sex: skin, tops, trousers, what is on them, shoes and gloves, and of those only parts that nothing of the other sex has in that size.
	// Bracelets, bags and the like are tagged for one sex in FC6's files now and then, but both wear them.
	static const std::array<std::unordered_set<uint32_t>, 3> sizes = [] { std::array<std::unordered_set<uint32_t>, 3> r; for (const auto &o : OUTFITS) for (int i = 1; i < 3; ++i) if (o.sex & i) r[i].insert(std::begin(o.tris), std::end(o.tris)); return r; }();
	for (const auto &o : OUTFITS) if (o.sex != 3 && (o.slot == 20 || o.slot <= 7 || o.slot == 9) && score(o))
		for (uint16_t t : o.tris) if (t >= 250 && seen.count(t * 3u) && !sizes[3 - o.sex].count(t)) by_sex[o.sex] += o.slot == 20 ? t * 4 : t;
	// a look's vote counts by its share; a change of mind takes a run of looks, not one odd draw
	if (const uint32_t all = by_sex[1] + by_sex[2]) for (int i = 1; i < 3; ++i) votes[i] = votes[i] * 0.95f + static_cast<float>(by_sex[i]) / all;
	av_choice c; c.sex = sex ? sex : votes[2] > votes[1] * 1.2f ? 2 : 1;
	for (const auto &o : OUTFITS) if (o.slot < 12 && ((o.sex & c.sex) || o.slot >= 8)) if (const uint32_t s = score(o) * 4 + ((o.sex & c.sex) ? 1 : 0) + (o.sex == c.sex ? 1 : 0); s > 3 && s > best[o.slot]) { best[o.slot] = s; pick[o.slot] = &o; }
	const bool f = c.sex == 2;
	c.h[0] = f ? 0x8b890daeaee216afull : 0x8b890ac10c2216afull; c.h[1] = f ? 0x9ca3cf4e469e137bull : 0x4a038faeb15b1c4full; c.h[2] = f ? 0x697414764f299f85ull : 0x0de2388b4f6c72edull;
	c.h[3] = f ? 0x7913a717fa91ccb5ull : 0x1cf727ca6869e277ull; c.h[5] = f ? 0x76845ec509c18e99ull : 0x8bfcdd3625b19b06ull; c.h[7] = 0x7a4c5da717286fe6ull;   // something plain where nothing was recognized
	for (int i = 3; i < 12; ++i) if (pick[i]) { c.h[i] = pick[i]->worn; c.known |= 1u << i; }
	if (sex || votes[1] != votes[2]) c.known |= 1;
	return c;
}

static void av_load(av_choice c, std::filesystem::path dir)
{
	static av_reader reader;
	static const uint32_t most[12] = { 4500, 2500, 2000, 4000, 2000, 3500, 2000, 1600, 1200, 1200, 1500, 800 };
	const auto files = reader.get(dir, c.h, 12);
	auto o = std::make_shared<av_body_mesh>(); int wanted = 0; size_t head_a = 0, head_b = 0;
	for (int i = 0; i < 12; ++i)
	{
		if (!c.h[i]) continue;
		++wanted; const size_t v = o->v.size(), x = o->i.size();
		if (i == 1) head_a = head_b = x;
		if (!av_add(files[i], most[i], *o) || o->i.size() > AV_MAX_CORNERS) { o->v.resize(v); o->i.resize(x); }
		if (i == 1 || i == 2) head_b = o->i.size();
	}
	std::vector<uint32_t> a, rest(o->i.begin() + head_a, o->i.begin() + head_b); o->head_to = static_cast<uint32_t>(rest.size());
	for (size_t i = 0; i + 2 < o->i.size(); i += 3)
	{
		if (i >= head_a && i < head_b) continue;
		bool arm = true; for (int k = 0; k < 3; ++k) { const int p = o->v[o->i[i + k]].part[0]; arm &= p >= 3 && p <= 6; }
		auto &to = arm ? a : rest; to.insert(to.end(), &o->i[i], &o->i[i] + 3);
	}
	o->arms_from = static_cast<uint32_t>(rest.size()); rest.insert(rest.end(), a.begin(), a.end()); o->i.swap(rest);
	{
		std::string s = "[entities] Its pieces (skin, head, hair, top, on it, trousers, on them, shoes, wrists, gloves, backpack, on it; * = recognized):";
		for (int i = 0; i < 12; ++i) { char x[32]; snprintf(x, sizeof(x), " %llx%s", static_cast<unsigned long long>(c.h[i]), c.known >> i & 1 ? "*" : ""); s += x; }
		std::lock_guard<std::mutex> l(av.m); av.log.push_back(s);
	}
	char t[200]; snprintf(t, sizeof(t), "[entities] The player's body: %s, %d of %d pieces from FC6's third-person (co-op) meshes, %zu triangles%s.", c.sex == 2 ? "female" : "male", o->pieces, wanted, o->i.size() / 3, o->pieces < 3 ? ": too few, the simple stand-in stays" : "");
	std::lock_guard<std::mutex> l(av.m); av.log.push_back(t);
	if (o->pieces >= 3) av.mesh = o;
}

// Now and then: look at what was drawn, load what changed.
static void av_update(uint64_t frame)
{
	if (av.busy || (av.tried && frame < av.check + 120)) return;
	av.check = frame;
	if (av.seen.empty() && av.sex == 0) return;   // none of the player's draws yet (menus, loading): no guess
	av_choice c = av_match(av.seen, av.votes, av.sex);
	{	// for the log: sizes of the player's meshes that the table doesn't know
		static std::unordered_set<uint32_t> known, told;
		if (known.empty()) for (const auto &o : OUTFITS) for (uint16_t t : o.tris) known.insert(t);
		std::string s; for (uint32_t n : av.seen) if (n >= 600 && !known.count(n / 3) && told.size() < 60 && told.insert(n).second) s += " " + std::to_string(n / 3);
		if (!s.empty()) { std::lock_guard<std::mutex> l(av.m); av.log.push_back("[entities] Parts of the player that no known piece of clothing has (triangles):" + s); }
	}
	av.seen.clear();
	if (av.tried)   // what isn't in view right now is still worn
	{
		const bool same = !(c.known & 1) || c.sex == av.have.sex;
		if (same) { c.sex = av.have.sex; for (int i = 0; i < 3; ++i) c.h[i] = av.have.h[i]; }
		for (int i = 3; i < 12; ++i) if (same && !(c.known >> i & 1) && !((i == 4 || i == 6) && (c.known >> (i - 1) & 1) && c.h[i - 1] != av.have.h[i - 1])) c.h[i] = av.have.h[i];
	}
	if (av.tried && c == av.have) { av.want = c; av.held_for = 0; return; }
	if (av.tried && !(c == av.want)) { av.want = c; av.held_for = 1; return; }
	if (av.tried && av.sex == av.sex_had && ++av.held_for < 3) return;   // a change must hold for three looks
	av.held_for = 0; av.sex_had = av.sex;
	av.want = av.have = c; av.tried = true;
	if (av.dir.empty()) { wchar_t p[MAX_PATH * 2] = {}; GetModuleFileNameW(nullptr, p, MAX_PATH * 2 - 1); av.dir = std::filesystem::path(p).parent_path().parent_path() / L"data_final" / L"pc"; }
	av.busy = true;
	try { std::thread([c, d = av.dir] { try { av_load(c, d); } catch (...) {} av.busy = false; }).detach(); } catch (...) { av.busy = false; }
}

struct av_xf { float m[3][3]; av_v3 t; };
// The turn that takes direction d0 to d1 and, around it, r0 to r1; a0 goes to a1.
static av_xf av_turn(av_v3 a0, av_v3 d0, av_v3 r0, av_v3 a1, av_v3 d1, av_v3 r1)
{
	d0 = av_norm(d0); d1 = av_norm(d1); r0 = av_norm(r0 - d0 * av_dot(r0, d0)); r1 = av_norm(r1 - d1 * av_dot(r1, d1));
	const av_v3 s0 = av_cross(d0, r0), s1 = av_cross(d1, r1); av_xf x;
	const float A[3][3] = { { d1.x, r1.x, s1.x }, { d1.y, r1.y, s1.y }, { d1.z, r1.z, s1.z } }, B[3][3] = { { d0.x, d0.y, d0.z }, { r0.x, r0.y, r0.z }, { s0.x, s0.y, s0.z } };
	for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) x.m[i][j] = A[i][0] * B[0][j] + A[i][1] * B[1][j] + A[i][2] * B[2][j];
	x.t = a1 - av_v3{ x.m[0][0] * a0.x + x.m[0][1] * a0.y + x.m[0][2] * a0.z, x.m[1][0] * a0.x + x.m[1][1] * a0.y + x.m[1][2] * a0.z, x.m[2][0] * a0.x + x.m[2][1] * a0.y + x.m[2][2] * a0.z };
	return x;
}
static av_v3 av_on(const av_xf &x, av_v3 p) { return { x.m[0][0] * p.x + x.m[0][1] * p.y + x.m[0][2] * p.z + x.t.x, x.m[1][0] * p.x + x.m[1][1] * p.y + x.m[1][2] * p.z + x.t.y, x.m[2][0] * p.x + x.m[2][1] * p.y + x.m[2][2] * p.z + x.t.z }; }
// Elbow or knee: between a and the target (moved into reach), bending toward pole.
static av_v3 av_bend(av_v3 a, av_v3 &to, float l1, float l2, av_v3 pole)
{
	av_v3 d = to - a; float l = std::sqrt(av_dot(d, d)); const float r = std::min(std::max(l, std::fabs(l1 - l2) + 0.02f), (l1 + l2) * 0.999f);
	d = av_norm(d); to = a + d * r;
	const float x = (l1 * l1 - l2 * l2 + r * r) / (2 * r), y = std::sqrt(std::max(0.0f, l1 * l1 - x * x));
	return a + d * x + av_norm(pole - d * av_dot(pole, d)) * y;
}

static av_v3 av_dir(const av_xf &x, av_v3 p) { return { x.m[0][0] * p.x + x.m[0][1] * p.y + x.m[0][2] * p.z, x.m[1][0] * p.x + x.m[1][1] * p.y + x.m[1][2] * p.z, x.m[2][0] * p.x + x.m[2][1] * p.y + x.m[2][2] * p.z }; }
static av_v3 av_mix(av_v3 a, av_v3 b, float k) { return a * (1 - k) + b * k; }
static float av_smooth(float a, float b, float v) { const float t = std::min(1.0f, std::max(0.0f, (v - a) / (b - a))); return t * t * (3 - 2 * t); }

// Where FC6's skeleton has its joints at rest, by part.
static const av_v3 AV_REST[AV_PARTS] = { { 0, -0.016f, 1.509f }, { -0.171f, -0.053f, 1.447f }, { 0.171f, -0.053f, 1.447f }, { -0.419f, 0.009f, 1.238f }, { 0.419f, 0.009f, 1.238f }, { -0.538f, 0.204f, 1.132f }, { 0.538f, 0.204f, 1.132f },
	{ -0.105f, 0, 0.934f }, { 0.105f, 0, 0.934f }, { -0.142f, 0.094f, 0.511f }, { 0.142f, 0.094f, 0.511f }, { -0.178f, 0.001f, 0.099f }, { 0.178f, 0.001f, 0.099f }, { 0, -0.019f, 0.933f }, { 0, -0.016f, 1.509f }, { 0, -0.045f, 1.002f } };
static const av_v3 AV_EYE = { 0, 0.06f, 1.66f };

// How the body moves: phase of the steps (0 = the left heel lands), speed (m/s) and its direction (right, ahead), the view's pitch, time.
struct av_gait { float walk = 0, v = 0, dir[2] = { 0, 1 }, pitch = 0, t = 0; };
// What FC6's own animation does right now, from the bones of what it draws of the player: joints (feet, knees, hips from the point under the
// player, hands and elbows from the eyes) and how hands and feet are turned. w: how much of it counts: hips, left / right leg, left / right arm.
struct av_live { float w[5] = {}; av_v3 p[AV_BONES] = {}; av_xf r[AV_BONES] = {}; };

static float av_stride(float v) { return std::min(3.2f, std::max(0.9f, 0.75f + 0.5f * v)); }   // metres until the same foot lands again

// One foot over a step: how far ahead of the hips, how high the ankle, how the foot tips (toes up > 0). On the ground it stays where it
// landed: it moves back exactly as fast as the body goes ahead.
struct av_foot { float along, up, tip, lift; };
static av_foot av_step(float phase, float v)
{
	const float run = av_smooth(2.2f, 4.2f, v), amp = av_smooth(0.05f, 0.7f, v), on = std::min(0.62f - 0.26f * run, 0.95f / av_stride(v));
	float u = phase / 6.2831853f; u -= std::floor(u);
	const float S = on * av_stride(v) * amp; av_foot f = {};
	const float land = 0.30f * (1 - 0.75f * run), push = 0.95f;
	if (u < on) { const float q = u / on, k = std::max(0.0f, (q - 0.55f) / 0.45f); f.along = S * (0.44f - q); f.tip = land * std::max(0.0f, 1 - q / 0.16f) - push * k * k; }
	else { const float q = (u - on) / (1 - on), e = q * q * (3 - 2 * q); f.along = S * (-0.56f + e); f.tip = -push + (push + land) * av_smooth(0.0f, 0.85f, q); f.lift = std::sin(3.14159265f * std::pow(q, 0.8f)); f.up = f.lift * (0.06f + 0.24f * run); }
	f.tip *= amp; f.lift *= amp; f.up *= amp;
	if (f.tip < 0) { const float c = std::cos(f.tip), s = std::sin(f.tip); f.along += 0.139f * (1 - c) - 0.099f * s; f.up += -0.139f * s + 0.099f * (c - 1); }   // the heel comes up over the ball of the foot, which stays
	return f;
}

// The pose, in metres: x right, y ahead, z up from the point under the player. root: that point seen from the eyes (right, ahead, up).
// grip: what the hands hold, from the eyes; held: 0 = nothing, the arms hang and swing, 1 = hands there. live: FC6's own, where it draws some.
static void av_pose(const float root[3], const av_gait &g, av_xf *x, const float *grip = nullptr, float held = 0, const av_live *live = nullptr)
{
	const float PI = 3.14159265f; const av_v3 eye = { -root[0], -root[1], -root[2] };
	const float run = av_smooth(2.2f, 4.2f, g.v), amp = av_smooth(0.05f, 0.7f, g.v), low = std::min(1.0f, std::max(0.0f, (1.50f - eye.z) / 0.6f)), L = live ? 1.0f : 0.0f;
	const av_foot step[2] = { av_step(g.walk, g.v), av_step(g.walk + PI, g.v) };
	// the head looks where the view does; the neck takes part of it
	const float look = std::min(1.1f, std::max(-1.1f, g.pitch)), bow = look * 0.3f, nod = look * 0.75f;
	const av_v3 nd = AV_REST[14] - AV_EYE, neck = eye + av_v3{ 0, nd.y * std::cos(bow) - nd.z * std::sin(bow), nd.y * std::sin(bow) + nd.z * std::cos(bow) };
	x[14] = av_turn(AV_REST[14], { 0, 1, 0 }, { 1, 0, 0 }, neck, { 0, std::cos(nod), std::sin(nod) }, { 1, 0, 0 });
	// hips: under the neck and over the feet, over the standing leg while walking, further back when crouching, ahead of them when running
	const float up = AV_REST[14].z - AV_REST[13].z, breath = std::sin(g.t * 1.7f), shift = std::sin(g.t * 0.45f) * (1 - amp);
	const float lean = std::min(0.95f, std::max(-0.2f, std::asin(std::min(0.9f, std::max(-0.3f, (neck.y + 0.016f) / up))) + 0.45f * low + 0.16f * run * g.dir[1] + 0.006f * breath));
	const float ahead = std::cos(g.walk) * amp;   // 1: the left foot is furthest ahead
	av_v3 hip = { neck.x * 0.3f + 0.022f * (step[0].lift - step[1].lift) + 0.014f * shift, neck.y - std::sin(lean) * up, neck.z - std::cos(lean) * up };
	for (const av_foot &f : step) { const float r = 0.845f, h = std::sqrt(std::max(0.2f, r * r - f.along * f.along)) + 0.099f + f.up; if (hip.z > h) hip.z = std::max(h, hip.z - 0.07f); }
	hip.z = std::max(0.30f, hip.z);
	if (L) hip = av_mix(hip, live->p[0], live->w[0]);
	const av_v3 spine = av_norm(neck - hip); const float twist = 0.11f * ahead * g.dir[1];
	x[0] = av_turn(AV_REST[14], { 0, 0, 1 }, { 1, 0, 0 }, neck, spine, { std::cos(twist), std::sin(twist), 0 });
	const float tw = -0.14f * ahead * g.dir[1]; const av_v3 pu = av_norm(av_mix(spine, { 0, 0, 1 }, 0.45f) + av_v3{ 0.05f * (step[0].lift - step[1].lift), 0, 0 });
	x[13] = av_turn(AV_REST[13], { 0, 0, 1 }, { 1, 0, 0 }, hip, pu, { std::cos(tw), std::sin(tw), 0 });
	for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) x[15].m[i][j] = (x[0].m[i][j] + x[13].m[i][j]) * 0.5f;
	x[15].t = (x[0].t + x[13].t) * 0.5f;
	for (int s = 0; s < 2; ++s)
	{
		const float k = s ? 1.0f : -1.0f, wl = L ? live->w[1 + s] : 0, wa = L ? live->w[3 + s] : 0; const av_foot &f = step[s];
		const av_v3 thigh0 = AV_REST[7 + s], knee0 = AV_REST[9 + s], foot0 = AV_REST[11 + s], arm0 = AV_REST[1 + s], elbow0 = AV_REST[3 + s], hand0 = AV_REST[5 + s];
		const av_v3 thigh = av_on(x[13], thigh0);
		av_v3 foot = { k * (0.125f - 0.04f * amp) + f.along * g.dir[0], f.along * g.dir[1] + (1 - amp) * k * (0.03f + 0.10f * low), 0.099f + f.up };
		av_v3 pole = { k * (0.14f + 0.25f * low), 1, 0.1f }, toe = { k * 0.10f, std::cos(f.tip * g.dir[1]), std::sin(f.tip * g.dir[1]) }, tr = { 1, 0, 0 };
		if (wl > 0)
		{
			foot = av_mix(foot, live->p[11 + s], wl); pole = av_mix(pole, av_norm(live->p[9 + s] - thigh), wl);
			toe = av_mix(toe, av_dir(live->r[11 + s], { 0, 1, 0 }), wl); tr = av_mix(tr, av_dir(live->r[11 + s], { 1, 0, 0 }), wl);
		}
		const av_v3 knee = av_bend(thigh, foot, 0.435f, 0.424f, pole);
		x[7 + s] = av_turn(thigh0, knee0 - thigh0, { 1, 0, 0 }, thigh, knee - thigh, { 1, 0, 0 });
		x[9 + s] = av_turn(knee0, foot0 - knee0, { 1, 0, 0 }, knee, foot - knee, { 1, 0, 0 });
		x[11 + s] = av_turn(foot0, { 0, 1, 0 }, { 1, 0, 0 }, foot, toe, tr);
		// free arms swing against the legs from the shoulder, the elbow follows; running bends it
		const float sw = (s ? ahead : -ahead) * g.dir[1], th = sw * (0.36f + 0.36f * run) + 0.04f - 0.10f * run + 0.35f * low, fl = th + 0.28f + 1.15f * run + 0.16f * amp * (1 + sw) + 0.5f * low, out = 0.16f + 0.10f * run + 0.15f * low + 0.004f * breath;
		const av_v3 arm = av_on(x[0], arm0), free_elbow = arm + av_norm({ k * out, std::sin(th), -std::cos(th) }) * 0.330f;
		av_v3 hand = free_elbow + av_norm({ k * (0.05f - 0.45f * run), std::sin(fl), -std::cos(fl) }) * 0.252f, ep = free_elbow - arm;
		if (grip && held > 0)   // right hand at the grip, the left one further along
		{
			const av_v3 at = eye + av_v3{ grip[0], grip[1], grip[2] } + (s ? av_v3{ 0.01f, -0.03f, -0.04f } : av_v3{ -0.04f, 0.14f, -0.04f });
			hand = av_mix(hand, at, held); ep = av_mix(ep * 3.0f, { k * 0.6f, -0.2f, -1 }, held);
		}
		if (wa > 0) { hand = av_mix(hand, eye + live->p[5 + s], wa); ep = av_mix(av_norm(ep), av_norm(eye + live->p[3 + s] - arm), wa); }
		const av_v3 elbow = av_bend(arm, hand, 0.330f, 0.252f, ep);
		const av_v3 n0 = av_cross(elbow0 - arm0, hand0 - elbow0), n1 = av_cross(elbow - arm, hand - elbow);   // the elbow bends one way only: that turns the arm
		x[1 + s] = av_turn(arm0, elbow0 - arm0, n0, arm, elbow - arm, n1);
		x[3 + s] = av_turn(elbow0, hand0 - elbow0, n0, elbow, hand - elbow, n1);
		const av_v3 d0 = av_norm({ k * 0.038f, 0.067f, -0.039f }); const float h = grip ? held : 0;
		av_v3 hd = av_mix(av_dir(x[3 + s], d0), { -k * 0.25f, 1, 0.05f }, h), hu = av_mix(av_dir(x[3 + s], { 0, 0, 1 }), { 0, 0, 1 }, h);
		if (wa > 0) { hd = av_mix(av_norm(hd), av_dir(live->r[5 + s], d0), wa); hu = av_mix(av_norm(hu), av_dir(live->r[5 + s], { 0, 0, 1 }), wa); }
		x[5 + s] = av_turn(hand0, d0, { 0, 0, 1 }, hand, hd, hu);
	}
}

// Which phase of the steps fits feet this far ahead of each other (left minus right, in metres), the left one moving that way.
static float av_phase(float apart, float left_moves, float v)
{
	const float most = std::max(0.05f, av_step(0, v).along - av_step(3.14159265f, v).along), a = std::acos(std::min(1.0f, std::max(-1.0f, apart / most)));
	return left_moves <= 0 ? a : 6.2831853f - a;
}

// The bones FC6 moved, as ent_head hands them on (a mask of what is there, then 3 x 4 numbers each, world axes, from the player's place),
// into joints in the body's axes. right, ahead: those; root: the player's place from the eyes. Only what makes sense counts. Returns: groups.
static uint32_t av_read_live(uint32_t mask, const float *m, const float right[2], const float ahead[2], const float root[3], av_live &o)
{
	av_xf b[AV_BONES]; av_v3 j[AV_BONES]; uint32_t ok = 0;
	for (uint32_t i = 0; i < AV_BONES; ++i, m += 12)
	{
		if (!(mask >> i & 1)) continue;
		for (int c = 0; c < 4; ++c)
		{
			const float v[3] = { m[c] * right[0] + m[4 + c] * right[1], m[c] * ahead[0] + m[4 + c] * ahead[1], m[8 + c] };
			if (c < 3) for (int r = 0; r < 3; ++r) b[i].m[r][c] = v[r]; else b[i].t = { v[0], v[1], v[2] };
		}
		const av_v3 c0 = { b[i].m[0][0], b[i].m[1][0], b[i].m[2][0] }, c1 = { b[i].m[0][1], b[i].m[1][1], b[i].m[2][1] }, c2 = { b[i].m[0][2], b[i].m[1][2], b[i].m[2][2] };
		const float vol = av_dot(av_cross(c0, c1), c2); j[i] = av_on(b[i], AV_REST[i ? i : 13]);
		if (vol > 0.8f && vol < 1.25f && av_dot(c0, c0) > 0.8f && av_dot(c0, c0) < 1.25f && av_dot(j[i], j[i]) < 9) ok |= 1u << i;
	}
	const auto dist = [&](av_v3 a, av_v3 c) { return std::sqrt(av_dot(a - c, a - c)); };
	uint32_t got = 0;
	if (ok & 1 && j[0].x * j[0].x + j[0].y * j[0].y < 0.5f * 0.5f && j[0].z > 0.15f && j[0].z < 1.25f) { got |= 1; o.p[0] = j[0]; }
	const av_v3 R = { root[0], root[1], root[2] };
	for (uint32_t s = 0; s < 2; ++s)
	{
		const uint32_t leg = 5u << (9 + s), arm = 5u << (3 + s);   // shin and foot, forearm and hand
		// without the shin or the forearm, the foot and the hand tell well enough where knee and elbow are
		if (ok >> (11 + s) & 1 && !(ok >> (9 + s) & 1)) { j[9 + s] = av_on(b[11 + s], AV_REST[9 + s]); ok |= leg; }
		if (ok >> (5 + s) & 1 && !(ok >> (3 + s) & 1)) { j[3 + s] = av_on(b[5 + s], AV_REST[3 + s]); ok |= arm; }
		if ((ok & leg) == leg && std::fabs(dist(j[9 + s], j[11 + s]) - 0.424f) < 0.05f && j[11 + s].z > -0.5f && j[11 + s].z < 1.1f) { got |= 2u << s; for (uint32_t i : { 9u, 11u }) { o.p[i + s] = j[i + s]; o.r[i + s] = b[i + s]; } }
		const av_v3 h = j[5 + s] + R, e = j[3 + s] + R;
		if ((ok & arm) == arm && std::fabs(dist(h, e) - 0.252f) < 0.05f && av_dot(h, h) < 1.1f) { got |= 8u << s; o.p[3 + s] = e; o.p[5 + s] = h; o.r[5 + s] = b[5 + s]; }
	}
	return got;
}

// The pose's matrices in the scene: at = the place the pose's zero has, right and ahead = its axes there.
static void av_place(av_xf *x, const float at[3], const float right[2], const float ahead[2])
{
	for (UINT i = 0; i < AV_PARTS; ++i)
	{
		const av_xf a = x[i];
		for (int c = 0; c < 3; ++c) for (int r = 0; r < 2; ++r) x[i].m[r][c] = a.m[0][c] * right[r] + a.m[1][c] * ahead[r];
		x[i].t = { at[0] + a.t.x * right[0] + a.t.y * ahead[0], at[1] + a.t.x * right[1] + a.t.y * ahead[1], at[2] + a.t.z };
	}
}

// The body's corners, as p1_skin.hlsl's ent_body writes them on the GPU (for the tests). Returns how many.
static UINT av_write(const av_body_mesh &b, const av_xf *x, float *out)
{
	const UINT n = std::min<UINT>(AV_MAX_CORNERS, static_cast<UINT>(b.i.size()));
	for (UINT i = 0; i < n; ++i)
	{
		const av_vert &q = b.v[b.i[i]]; av_v3 p = av_on(x[q.part[0]], q.p) * q.w[0];
		for (int k = 1; k < 4 && q.w[k] > 0; ++k) p = p + av_on(x[q.part[k]], q.p) * q.w[k];
		memcpy(out + i * size_t(3), &p, 12);
	}
	return n;
}

// The bones' places of a mesh part, by its corners. Null = not a part that shows how the player moves.
static const outfit_bones *av_bones(uint32_t corners)
{
	const outfit_bones *e = std::end(BONES), *i = std::lower_bound(std::begin(BONES), e, corners / 3, [](const outfit_bones &a, uint32_t n) { return a.tris < n; });
	return i != e && i->tris * 3u == corners ? i : nullptr;
}
