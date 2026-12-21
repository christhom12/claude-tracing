// FC6's camera: a ring of two slots in a persistently mapped upload buffer, and what to do when one of them holds something else.
#pragma once
struct camera_slot { float inv_proj[16], inv_view[16], view_proj[16], pos[3], prev_pos[3]; float jx, jy, near_z, wsign; };
static uint64_t g_cam_res = 0;
static int g_cam_newest = 0;           // last slot judged newest
static bool g_cam_parity_known = false;
static uint64_t g_cam_parity = 0;      // frame parity at which slot 0 was newest

static bool read_slot(const uint8_t *base, camera_slot &s, float aspect)
{
	uint8_t buf[0x300];
	if (!safe_copy(buf, base, sizeof(buf)))
		return false;
	const float *f = reinterpret_cast<const float *>(buf);
	proj_hit h;
	if (!test_projection(f + 0x80 / 4, aspect, h) || h.layout != 1 || !approx(h.z_b, 0.1f, 0.01f))
		return false;
	memcpy(s.inv_proj, f, 64);
	memcpy(s.inv_view, f + 0x40 / 4, 64);
	memcpy(s.view_proj, f + 0x100 / 4, 64);   // jittered P*V, same jitter as the depth buffer
	s.near_z = f[0x1c0 / 4];
	if (!(s.near_z > 0.001f && s.near_z < 10.0f)) s.near_z = 0.1f;
	memcpy(s.pos, f + 0x220 / 4, 12);
	memcpy(s.prev_pos, f + 0x240 / 4, 12);
	s.jx = h.jx; s.jy = h.jy;
	// layout B: clip.w = P[3][2] * z (+-1), so the NDC jitter is jx * P[3][2]
	s.wsign = f[0x80 / 4 + 14] < 0 ? -1.0f : 1.0f;
	return true;
}

static float dist3(const float *a, const float *b)
{
	const float x = a[0] - b[0], y = a[1] - b[1], z = a[2] - b[2];
	return std::sqrt(x * x + y * y + z * z);
}

// Now and then FC6 has another view in one of the two slots (an extra picture it draws about once a second in some missions). Without
// a camera the frame went to FC6's own TAA and the denoiser began again: a flash. This frame's camera is then the slot that goes on
// from the last one, or somewhere else in the same buffer; failing that, the last one stays for a few frames.
static struct { camera_slot slot; uint64_t good = 0, frame = 0; int held = 0; uint32_t n_slot = 0, n_found = 0, n_held = 0, logged = 0; } cam_last;   // good: last frame that was read as usual or found

static bool follows(const camera_slot &s, uint64_t gap)   // is it the one after the last?
{
	return dist3(s.prev_pos, cam_last.slot.pos) < (gap == 1 ? 2e-3f : 1.0f * gap) && memcmp(s.view_proj, cam_last.slot.view_proj, 64) != 0;
}
static float turn_of(const camera_slot &c) { float d = 0; for (int i = 0; i < 3; ++i) d += c.inv_view[i * 4 + 2] * cam_last.slot.inv_view[i * 4 + 2]; return d; }   // cosine
static float lens_off(const camera_slot &c) { const float a = std::fabs(cam_last.slot.inv_proj[0]), b = std::fabs(cam_last.slot.inv_proj[5]); return std::max(std::fabs(std::fabs(c.inv_proj[0]) / a - 1), std::fabs(std::fabs(c.inv_proj[5]) / b - 1)); }
static bool bridge_camera(const mapped_region &r, const camera_slot *s, const bool *ok, float aspect, uint64_t frame, camera_slot &out)
{
	if (cam_last.good == 0 || frame < cam_last.frame) return false;
	if (frame == cam_last.frame) { out = cam_last.slot; return true; }   // asked again in the same frame
	const uint64_t gap = frame - cam_last.good;
	if (gap > 4) return false;
	if (cam_last.logged < 6)
	{
		++cam_last.logged; float m[2][16] = {};
		for (int i = 0; i < 2; ++i) safe_copy(m[i], r.ptr + (i ? 0x1480 : 0x480), 64);
		logf("[camera] Frame %llu: slot %s without the main view (scale %.3f x %.3f and %.3f x %.3f, picture's shape %.3f).", static_cast<unsigned long long>(frame), ok[0] ? "2" : ok[1] ? "1" : "1 and 2", m[0][0], m[0][5], m[1][0], m[1][5], aspect);
	}
	const auto take = [&](const camera_slot &c) { out = cam_last.slot = c; cam_last.good = cam_last.frame = frame; cam_last.held = 0; return true; };
	// Standing still, every view from this eye follows on, whatever its lens: the one whose lens is like the last one's it is. (Taking the first
	// gave a flash every second frame.) Another lens only if no such view is there for a while: then it is the picture's own.
	for (int i = 0; i < 2; ++i) if (ok[i] && follows(s[i], gap) && lens_off(s[i]) < 0.04f) { ++cam_last.n_slot; return take(s[i]); }
	const uint64_t end = std::min<uint64_t>(r.size, 4u << 20); camera_slot best; float least = 9;
	for (uint64_t at = 0; at + 0x300 <= end; at += 0x100)
	{
		float w; camera_slot c;   // one number first: this memory is slow to read
		if (safe_copy(&w, r.ptr + at + 0xb8, 4) && std::fabs(std::fabs(w) - 1) < 1e-4f && read_slot(r.ptr + at, c, aspect) && follows(c, gap))
		{
			const float off = lens_off(c) + (1 - turn_of(c));
			if (off < least) { least = off; best = c; }
			if (least < 1e-4f) break;
		}
	}
	if (least < 0.04f || (least < 9 && gap > 2)) { ++cam_last.n_found; return take(best); }
	++cam_last.n_held; ++cam_last.held; cam_last.frame = frame; out = cam_last.slot;
	return true;
}
// The slot can hold another view from the very same place: same eye, same direction, other lens (in some missions FC6 does that every 56
// frames). Taken for this frame's camera, the whole picture seemed to jump by 60 pixels and the denoiser threw its history away.
static struct { uint64_t fixed = 0, held = 0, changed = 0; uint32_t n_found = 0, n_held = 0, logged = 0; } cam_lens;
// c: what the slots say. True: out is better.
static bool other_lens(const mapped_region &r, const camera_slot &c, float aspect, uint64_t frame, camera_slot &out)
{
	if (cam_lens.fixed == frame) { out = cam_last.slot; return true; }   // asked again in the same frame
	if (cam_last.good == 0 || frame <= cam_last.frame || frame - cam_last.good > 2 || dist3(c.pos, cam_last.slot.pos) > 3 || turn_of(c) < 0.97f) return false;
	const float jump = lens_off(c);
	if (jump < 0.08f) return false;
	const auto take = [&](const camera_slot &n, bool good) { out = cam_last.slot = n; cam_last.frame = cam_lens.fixed = frame; if (good) cam_last.good = frame; return true; };
	const bool tell = cam_lens.logged < 4; if (tell) { ++cam_lens.logged; logf("[camera] Frame %llu: a view with another lens (off by %.2f; lens %.4f x %.4f, before %.4f x %.4f) in this frame's slot.", static_cast<unsigned long long>(frame), jump, c.inv_proj[0], c.inv_proj[5], cam_last.slot.inv_proj[0], cam_last.slot.inv_proj[5]); }
	const uint64_t end = std::min<uint64_t>(r.size, 4u << 20); camera_slot best; float least = 0.04f; uint64_t where = 0;
	for (uint64_t at = 0; at + 0x300 <= end; at += 0x100)
	{
		float w; camera_slot n;
		if (!safe_copy(&w, r.ptr + at + 0xb8, 4) || std::fabs(std::fabs(w) - 1) > 1e-4f || !read_slot(r.ptr + at, n, aspect)) continue;
		if (dist3(n.pos, c.pos) > 0.5f || turn_of(n) < 0.97f) continue;
		const float off = lens_off(n), gone = dist3(n.pos, c.pos); const bool stale = memcmp(n.view_proj, cam_last.slot.view_proj, 64) == 0;
		if (tell) logf("[camera]   at %llx: off by %.3f, %.4f m from the slot's eye, lens %.4f%s", static_cast<unsigned long long>(at), off, gone, n.inv_proj[0], stale ? " (last frame's)" : "");
		if (!stale && gone < 2e-3f && off < least) { best = n; least = off; where = at; }
	}
	if (where) { ++cam_lens.n_found; return take(best, true); }
	if (cam_lens.held + 1 == frame || frame - cam_lens.changed < 20) { cam_lens.changed = frame; return false; }   // still so: the picture's own lens changes (a scope)
	++cam_lens.n_held; cam_lens.held = frame;
	// nowhere else: this frame's eye and direction with the last frame's lens
	camera_slot n = c; memcpy(n.inv_proj, cam_last.slot.inv_proj, 64);
	n.wsign = cam_last.slot.wsign;   // (the jitter is this frame's: every view has the same)
	const float dx = c.jx - cam_last.slot.jx, dy = c.jy - cam_last.slot.jy; n.inv_proj[3] -= n.wsign * dx * n.inv_proj[0]; n.inv_proj[7] -= n.wsign * dy * n.inv_proj[5];
	{	// P = last view_proj * last inv_view; new view_proj = P * V
		float P[16], V[16]; for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) { double s = 0; for (int k = 0; k < 4; ++k) s += double(cam_last.slot.view_proj[i * 4 + k]) * cam_last.slot.inv_view[k * 4 + j]; P[i * 4 + j] = float(s); }
		P[2] += dx; P[6] += dy;
		for (int i = 0; i < 3; ++i) { double s = 0; for (int j = 0; j < 3; ++j) { V[i * 4 + j] = c.inv_view[j * 4 + i]; s -= double(c.inv_view[j * 4 + i]) * c.inv_view[j * 4 + 3]; } V[i * 4 + 3] = float(s); V[12 + i] = 0; } V[15] = 1;
		for (int i = 0; i < 4; ++i) for (int j = 0; j < 4; ++j) { double s = 0; for (int k = 0; k < 4; ++k) s += double(P[i * 4 + k]) * V[k * 4 + j]; n.view_proj[i * 4 + j] = float(s); }
	}
	return take(n, true);
}
static void camera_report()
{
	std::lock_guard<std::mutex> lock(g_map_mutex);
	if (cam_last.n_slot + cam_last.n_found + cam_last.n_held) logf("[camera] lately: another view in FC6's camera slots; this frame's was the other slot %u times, elsewhere in the buffer %u, the last one kept %u", cam_last.n_slot, cam_last.n_found, cam_last.n_held);
	cam_last.n_slot = cam_last.n_found = cam_last.n_held = 0;
	if (cam_lens.n_found + cam_lens.n_held) logf("[camera] lately: a view with another lens in this frame's slot %u times; the right one was elsewhere in the buffer %u times, else the last lens was kept", cam_lens.n_found + cam_lens.n_held, cam_lens.n_found);
	cam_lens.n_found = cam_lens.n_held = 0;
}

static struct { uint64_t frame = 0; int newest = 0; float vp[2][16] = {}; } cam_seen;   // both slots as they were last time

// Returns the camera slot for this frame. use_older flips the choice (F7).
// ofs: 1 while FC6 is still recording the frame (g_frame counts Presents).
static bool get_camera(float aspect, bool use_older, camera_slot &out, uint64_t ofs = 0)
{
	std::lock_guard<std::mutex> lock(g_map_mutex);
	camera_slot s[2];
	auto it = g_cam_res ? g_regions.find(g_cam_res) : g_regions.end();
	const uint64_t frame = g_frame + ofs;
	bool ok[2] = {};
	if (it != g_regions.end()) for (int i = 0; i < 2; ++i) ok[i] = read_slot(it->second.ptr + (i ? 0x1400 : 0x400), s[i], aspect);
	if (!ok[0] || !ok[1])
	{
		if (it != g_regions.end() && bridge_camera(it->second, s, ok, aspect, frame, out)) return true;
		// (Re)discover: only every 15 frames, two 768-byte reads per mapped buffer. The old place is kept until there is a new one:
		// after a cutscene or the phone FC6 goes on writing there, and it is read again at once.
		if ((g_frame + ofs) % 15 != 0)
			return false;
		uint64_t found = 0;
		for (const auto &[h, r] : g_regions)
			if (r.size >= 0x1700 && read_slot(r.ptr + 0x400, s[0], aspect) && read_slot(r.ptr + 0x1400, s[1], aspect))
			{
				found = g_cam_res = h;
				logf("[camera] Camera block found in buffer res=%llx (%.2f MB). Camera at (%.1f, %.1f, %.1f).",
					static_cast<unsigned long long>(h), r.size / 1048576.0, s[0].pos[0], s[0].pos[1], s[0].pos[2]);
				break;
			}
		if (found == 0)
			return false;
	}
	// Newest slot: its "previous position" is the other slot's position.
	const float a = dist3(s[0].prev_pos, s[1].pos), b = dist3(s[1].prev_pos, s[0].pos);
	int newest;
	if (std::fabs(a - b) > 1e-4f)
	{
		newest = a < b ? 0 : 1;
		g_cam_parity = (g_frame + ofs + newest) & 1;
		g_cam_parity_known = true;
	}
	else if (cam_seen.frame == frame) newest = cam_seen.newest;   // asked again in the same frame
	else if (cam_seen.frame + 1 == frame && (memcmp(cam_seen.vp[0], s[0].view_proj, 64) != 0) != (memcmp(cam_seen.vp[1], s[1].view_proj, 64) != 0))
	{	// standing still: the slot that changed since the last frame
		newest = memcmp(cam_seen.vp[1], s[1].view_proj, 64) != 0;
		g_cam_parity = (frame + newest) & 1; g_cam_parity_known = true;
	}
	else
		newest = g_cam_parity_known ? static_cast<int>((g_frame + ofs + g_cam_parity) & 1) : g_cam_newest ^ 1;
	g_cam_newest = newest;
	cam_seen.frame = frame; cam_seen.newest = newest; for (int i = 0; i < 2; ++i) memcpy(cam_seen.vp[i], s[i].view_proj, 64);
	if (!use_older && other_lens(g_regions.find(g_cam_res)->second, s[newest], aspect, frame, out)) return true;
	out = s[use_older ? newest ^ 1 : newest];
	cam_last.slot = s[newest]; cam_last.good = cam_last.frame = frame; cam_last.held = 0;
	return true;
}
