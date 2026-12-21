// Frame generation: FSR (AMD FidelityFX) and DLSS (NVIDIA Streamline), fed with what the add-on already knows: FC6's depth, exact motion of
// every surface and character, the camera, its cuts, and the picture without the HUD.
//   swap chain  Both put their own swap chain between the game and Windows. ReShade wraps the game's, so ours has to come below ReShade's: the
//               function ReShade calls in the end (IDXGIFactory2::CreateSwapChainForHwnd inside dxgi.dll) is hooked. Only if frame generation was
//               chosen before the game started: otherwise nothing is hooked and nothing is loaded.
//   no HUD      FC6: tone mapping draws the picture (RGBA16F, 3 corners), the HUD goes on top of it, one draw of 4 corners encodes it to the
//               screen. The picture is kept before the HUD; at that last draw it's put in place, the same draw runs once more (so it has the
//               same encoding, HDR and RenoDX included), the result is kept, and the picture with the HUD goes back for the game's own draw.
#pragma once
#include <dxgi1_6.h>
#include "ffx_api.h"
#include "dx12/ffx_api_dx12.h"
#include "ffx_framegeneration.h"
#include "dx12/ffx_api_framegeneration_dx12.h"
#include <functional>
#include "audio_delay.hpp"

struct fg_frame   // one frame's scene, from rr_evaluate. depth: R32F, reversed, infinite; mv: pixels to last frame's place, both in COMMON
{
	ID3D12Resource *depth = nullptr, *mv = nullptr; UINT w = 0, h = 0; float jx = 0, jy = 0, dt = 16, fov = 1, near_z = 0.1f; bool reset = false;
	float pos[3] = {}, right[3] = {}, up[3] = {}, fwd[3] = {}; float view_to_clip[16] = {}, inv_proj[16] = {}, clip_to_prev[16] = {}, prev_to_clip[16] = {};   // row-major, row vectors
};
static std::atomic<uint32_t> g_vram_used{ 0 }, g_vram_most{ 0 };   // MB: this program's, and what Windows lets it have
struct fg_backend
{
	virtual ~fg_backend() {}
	virtual bool load(const std::wstring &dir) = 0;                                  // before the swap chain exists
	virtual HRESULT create(IDXGIFactory2 *f, ID3D12CommandQueue *q, HWND w, const DXGI_SWAP_CHAIN_DESC1 *d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fd, IDXGISwapChain1 **out) = 0;
	virtual void scene(ID3D12GraphicsCommandList *l, const fg_frame &f, uint64_t id) = 0;   // recorded while the frame is drawn
	virtual void present(uint64_t id, ID3D12Resource *nohud, bool on, const DXGI_SWAP_CHAIN_DESC1 &d, bool pq) = 0;   // just before Present
	virtual void after_present() {}
	virtual void stop() = 0;                                                         // before the buffers are resized or go away
	virtual const char *name() = 0;
	std::string error; std::atomic<bool> short_vram{ false }; std::atomic<uint64_t> made{ 0 }; std::atomic<uint32_t> max_made{ 1 };
};
static std::atomic<int> g_fg_mode{ 0 };     // chosen: 0 off, 1 FSR, 2 DLSS. Off <-> on at once, another one after a restart
static std::atomic<int> g_fg_count{ 1 };
static std::atomic<int> g_fg_cut{ 0 };        // 1 = frames in between only in cutscenes (the game holds them at 30 fps; gameplay stays as it is)
static std::atomic<int> g_fg_audio{ -1 };     // sound held back while frames are generated in cutscenes: -1 automatic, else ms
static std::atomic<bool> g_fg_cutscene{ false };   // set at Present (rtgi_p1.cpp): the camera hasn't been the player's eyes for a while    // DLSS on RTX 50: how many frames in between
static struct
{
	std::mutex m; std::wstring dir; int kind = 0; std::unique_ptr<fg_backend> be; bool hooked = false, live = false, failed = false, hdr_pq = false; ID3D12Device *dev = nullptr; IDXGISwapChain *sc = nullptr; DXGI_SWAP_CHAIN_DESC1 desc = {}; uint64_t bb[16] = {};
	ID3D12Resource *clean = nullptr, *keep = nullptr, *nohud[4] = {}; uint64_t id = 0, shown = 0, clean_of = 0, scene_at = 0, hud_at = 0, hud_rec = 0, picture = 0;   // _at: handed to the GPU, _rec: recorded
	struct pend { uint64_t scene = 0, hud = 0; }; std::unordered_map<uint64_t, pend> lists; std::vector<std::pair<uint64_t, ID3D12Resource *>> old;
	uint32_t n_on = 0, n_off = 0, n_nohud = 0; uint64_t presents = 0, made0 = 0; std::atomic<bool> replay{ false };
} fg;
static bool fg_running() { return fg.live && g_fg_mode.load(std::memory_order_relaxed) == fg.kind; }

// ---- the hook ----------------------------------------------------------------------------------------------------------------------------------
typedef HRESULT (STDMETHODCALLTYPE *fg_create_fn)(IDXGIFactory2 *, IUnknown *, HWND, const DXGI_SWAP_CHAIN_DESC1 *, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *, IDXGIOutput *, IDXGISwapChain1 **);
static fg_create_fn fg_create_next = nullptr;
static thread_local bool fg_inside = false;
// How many whole instructions cover the first 5 bytes? Only the kinds functions begin with, 0: something else (then no hook).
static size_t fg_prologue(const uint8_t *p)
{
	size_t n = 0;
	while (n < 5)
	{
		const uint8_t *q = p + n; size_t k = 0;
		if ((q[0] & 0xf8) == 0x50) k = 1;                                                          // push
		else if (q[0] >= 0x40 && q[0] <= 0x4f && (q[1] & 0xf8) == 0x50) k = 2;
		else if ((q[0] == 0x48 || q[0] == 0x4c || q[0] == 0x44) && q[1] == 0x89 && (q[2] & 0xc7) == 0x44 && q[3] == 0x24) k = 5;   // mov [rsp+x], r
		else if ((q[0] == 0x48 || q[0] == 0x4c) && q[1] == 0x8b && (q[2] & 0xc0) == 0xc0) k = 3;   // mov r, r
		else if (q[0] == 0x48 && q[1] == 0x89 && (q[2] & 0xc7) == 0x40) k = 4;                      // mov [rax+x], r
		else if (q[0] == 0x48 && q[1] == 0x83 && q[2] == 0xec) k = 4;                               // sub rsp, x
		else if (q[0] == 0x48 && q[1] == 0x81 && q[2] == 0xec) k = 7;
		else return 0;
		n += k;
	}
	return n;
}
static void fg_jump(uint8_t *at, const void *to) { static const uint8_t op[6] = { 0xff, 0x25, 0, 0, 0, 0 }; memcpy(at, op, 6); memcpy(at + 6, &to, 8); }
static uint8_t *fg_page = nullptr;   // where the hooked function goes first
static bool fg_detour(uint8_t *fn, void *to, void **next)
{
	if (fn[0] == 0xe9 || (fn[0] == 0xff && fn[1] == 0x25))   // another program hooked it first: ours goes before it
	{
		const uint8_t *t; if (fn[0] == 0xe9) { int32_t r; memcpy(&r, fn + 1, 4); t = fn + 5 + r; } else { int32_t r; memcpy(&r, fn + 2, 4); memcpy(&t, fn + 6 + r, 8); }
		*next = const_cast<uint8_t *>(t);
	}
	const size_t n = *next ? 5 : fg_prologue(fn); if (n == 0) return false;
	uint8_t *page = nullptr; SYSTEM_INFO si; GetSystemInfo(&si); const uintptr_t g = si.dwAllocationGranularity, base = reinterpret_cast<uintptr_t>(fn) & ~(g - 1);
	for (uintptr_t d = g; d < 0x70000000 && !page; d += g) { page = static_cast<uint8_t *>(VirtualAlloc(reinterpret_cast<void *>(base - d), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)); if (!page) page = static_cast<uint8_t *>(VirtualAlloc(reinterpret_cast<void *>(base + d), 4096, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE)); }
	if (!page) return false;
	fg_jump(page, to);
	if (!*next) { memcpy(page + 64, fn, n); fg_jump(page + 64 + n, fn + n); *next = page + 64; }
	DWORD was; VirtualProtect(page, 4096, PAGE_EXECUTE_READ, &was); FlushInstructionCache(GetCurrentProcess(), page, 4096);
	if (!VirtualProtect(fn, 16, PAGE_EXECUTE_READWRITE, &was)) return false;
	uint8_t j[8]; memcpy(j, fn, 8); j[0] = 0xe9; const int32_t rel = static_cast<int32_t>(page - (fn + 5)); memcpy(j + 1, &rel, 4);
	if ((reinterpret_cast<uintptr_t>(fn) & 7) == 0) { LONG64 v; memcpy(&v, j, 8); InterlockedExchange64(reinterpret_cast<LONG64 *>(fn), v); } else memcpy(fn, j, 5);
	VirtualProtect(fn, 16, was, &was); FlushInstructionCache(GetCurrentProcess(), fn, 16);
	fg_page = page; return true;
}
// The add-on is unloaded (ReShade does so when a program drops its device, and loads it again with the next one: FC6 at every start). The hook
// stays, others may have built on it, but leads past us from now on.
static void fg_unhook()
{
	DWORD was; if (!fg_page || !fg_create_next || !VirtualProtect(fg_page, 4096, PAGE_EXECUTE_READWRITE, &was)) return;
	fg_jump(fg_page, reinterpret_cast<void *>(fg_create_next)); VirtualProtect(fg_page, 4096, PAGE_EXECUTE_READ, &was); FlushInstructionCache(GetCurrentProcess(), fg_page, 64); fg_page = nullptr;
}
// Windows' own function, even though ReShade (and others) changed the table it's found in: read from dxgi.dll's file
static uint8_t *fg_real_create()
{
	wchar_t sys[MAX_PATH]; GetSystemDirectoryW(sys, MAX_PATH); const std::wstring path = std::wstring(sys) + L"\\dxgi.dll";
	HMODULE m = GetModuleHandleW(path.c_str()); if (!m) m = LoadLibraryW(path.c_str()); if (!m) return nullptr;
	typedef HRESULT (WINAPI *make_fn)(UINT, REFIID, void **); const auto make = reinterpret_cast<make_fn>(reinterpret_cast<void *>(GetProcAddress(m, "CreateDXGIFactory2"))); IDXGIFactory2 *f = nullptr;
	if (!make || FAILED(make(0, IID_PPV_ARGS(&f)))) return nullptr;
	void **slot = *reinterpret_cast<void ***>(f) + 15; f->Release();
	uint8_t *const base = reinterpret_cast<uint8_t *>(m); const uint64_t rva = reinterpret_cast<uint8_t *>(slot) - base;
	const auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(base + reinterpret_cast<const IMAGE_DOS_HEADER *>(base)->e_lfanew);
	if (rva >= nt->OptionalHeader.SizeOfImage) return nullptr;
	HANDLE h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr); if (h == INVALID_HANDLE_VALUE) return nullptr;
	uint8_t *fn = nullptr; const auto *sec = IMAGE_FIRST_SECTION(nt);
	uint8_t head[4096]; DWORD got = 0;
	if (ReadFile(h, head, sizeof(head), &got, nullptr) && got == sizeof(head))
	{
		const auto *fnt = reinterpret_cast<const IMAGE_NT_HEADERS64 *>(head + reinterpret_cast<const IMAGE_DOS_HEADER *>(head)->e_lfanew);
		for (int i = 0; i < nt->FileHeader.NumberOfSections; ++i) if (rva >= sec[i].VirtualAddress && rva + 8 <= sec[i].VirtualAddress + sec[i].SizeOfRawData)
		{
			uint64_t v = 0; LARGE_INTEGER at; at.QuadPart = rva - sec[i].VirtualAddress + sec[i].PointerToRawData;
			if (SetFilePointerEx(h, at, nullptr, FILE_BEGIN) && ReadFile(h, &v, 8, &got, nullptr) && got == 8) { const uint64_t r = v - fnt->OptionalHeader.ImageBase; if (r > 0x1000 && r < nt->OptionalHeader.SizeOfImage) fn = base + r; }
		}
	}
	CloseHandle(h); return fn;
}
static std::unique_ptr<fg_backend> fg_make(int kind);
static HRESULT STDMETHODCALLTYPE fg_create_hook(IDXGIFactory2 *f, IUnknown *dev, HWND w, const DXGI_SWAP_CHAIN_DESC1 *d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fd, IDXGIOutput *o, IDXGISwapChain1 **out)
{
	ID3D12CommandQueue *q = nullptr;
	if (!fg_inside && fg.kind && !fg.failed && dev && d && out && w && d->Width + d->Height != 1 && SUCCEEDED(dev->QueryInterface(IID_PPV_ARGS(&q))))
	{
		fg_inside = true;
		if (!fg.be)   // only now: devices made and dropped before would unload us with the library still calling back. From here on we stay loaded.
		{
			fg.be = fg_make(fg.kind); HMODULE self; GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_PIN, reinterpret_cast<LPCWSTR>(&fg_create_hook), &self);
			if (!fg.be || !fg.be->load(fg.dir)) { fg.failed = true; logf("[fg] Frame generation is off: %s.", fg.be ? fg.be->error.c_str() : "unknown kind"); fg_inside = false; q->Release(); return fg_create_next(f, dev, w, d, fd, o, out); }
		}
		fg.be->stop(); HRESULT hr = fg.be->create(f, q, w, d, fd, out); fg_inside = false; q->Release();
		if (SUCCEEDED(hr) && *out) { fg.live = true; fg.sc = *out; logf("[fg] %s: its swap chain is in place (%ux%u, format %u, %u buffers).", fg.be->name(), d->Width, d->Height, d->Format, d->BufferCount); return hr; }
		fg.failed = true; logf("[fg] %s could not start (%s, %08x): the game's own swap chain is used.", fg.be->name(), fg.be->error.c_str(), static_cast<unsigned>(hr));
	}
	return fg_create_next(f, dev, w, d, fd, o, out);
}
static std::unique_ptr<fg_backend> fg_make(int kind);
static void fg_install(const std::wstring &dir)   // once, when the game's device appears (before its swap chain)
{
	if (fg.hooked || fg.failed || g_fg_mode.load() == 0) return;
	fg.kind = g_fg_mode.load(); fg.dir = dir;
	uint8_t *fn = fg_real_create();
	if (!fn || !fg_detour(fn, reinterpret_cast<void *>(fg_create_hook), reinterpret_cast<void **>(&fg_create_next))) { fg.failed = true; logf("[fg] Frame generation is off: Windows' swap chain function could not be hooked."); return; }
	fg.hooked = true; logf("[fg] %s frame generation waits for the game's swap chain%s.", fg.kind == 1 ? "FSR" : "DLSS", g_fg_cut.load() ? " (only in cutscenes)" : "");
	if (g_fg_audio.load() != 0) logf(audio_delay_install() ? "[fg] Sound: held back in cutscenes while frames are generated, to stay with the picture." : "[fg] Sound: no audio output found; it isn't held back.");
}

// ---- the frame ---------------------------------------------------------------------------------------------------------------------------------
static void fg_bar(ID3D12GraphicsCommandList *l, std::initializer_list<std::tuple<ID3D12Resource *, D3D12_RESOURCE_STATES, D3D12_RESOURCE_STATES>> v)
{
	D3D12_RESOURCE_BARRIER b[8]; UINT n = 0; for (const auto &[r, x, y] : v) if (x != y) { b[n] = {}; b[n].Transition = { r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, x, y }; ++n; } if (n) l->ResourceBarrier(n, b);
}
static constexpr auto FG_0 = D3D12_RESOURCE_STATE_COMMON, FG_CS = D3D12_RESOURCE_STATE_COPY_SOURCE, FG_CD = D3D12_RESOURCE_STATE_COPY_DEST, FG_RT = D3D12_RESOURCE_STATE_RENDER_TARGET;
static bool fg_like(ID3D12Resource *&t, ID3D12Resource *src)   // a plain copy of src's shape
{
	const D3D12_RESOURCE_DESC a = src->GetDesc();
	if (t) { const D3D12_RESOURCE_DESC b = t->GetDesc(); if (a.Width == b.Width && a.Height == b.Height && a.Format == b.Format) return true; fg.old.push_back({ fg.presents, t }); t = nullptr; }
	if (a.SampleDesc.Count != 1 || a.MipLevels != 1 || a.DepthOrArraySize != 1) return false;
	D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC d = a; d.Alignment = 0; d.Flags = D3D12_RESOURCE_FLAG_NONE; d.Layout = D3D12_TEXTURE_LAYOUT_UNKNOWN;
	if (!fg.dev) src->GetDevice(IID_PPV_ARGS(&fg.dev));
	return SUCCEEDED(fg.dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, FG_0, nullptr, IID_PPV_ARGS(&t)));
}
static void fg_scene(ID3D12GraphicsCommandList *l, uint64_t list, const fg_frame &f)
{
	if (!fg_running()) return;
	std::lock_guard<std::mutex> lock(fg.m); ++fg.id; fg.be->scene(l, f, fg.id); fg.lists[list].scene = fg.id;
}
static void fg_before_hud(ID3D12GraphicsCommandList *l, ID3D12Resource *rt)   // rt: FC6's finished picture, a render target, nothing of the HUD on it yet
{
	if (!fg_running()) return;
	std::lock_guard<std::mutex> lock(fg.m); if ((fg.clean_of == fg.id && fg.picture == reinterpret_cast<uint64_t>(rt)) || fg.hud_rec == fg.id || fg.id == 0 || !fg_like(fg.clean, rt)) return;
	fg_bar(l, { { rt, FG_RT, FG_CS }, { fg.clean, FG_0, FG_CD } }); l->CopyResource(fg.clean, rt); fg_bar(l, { { rt, FG_CS, FG_RT }, { fg.clean, FG_CD, FG_0 } });
	fg.clean_of = fg.id; fg.picture = reinterpret_cast<uint64_t>(rt);
}
// FC6's matrices (row-major, column vectors, jittered) into what both libraries take. v2c: view to clip. Doubles: the map is kilometres wide.
static void fg_camera(fg_frame &f, const float *iv, const float *ip, const float *v2c, const float *piv, const float *pip, bool prev)
{
	typedef double M[16]; const auto mul = [](const double *a, const double *b, double *o) { for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) { o[r * 4 + c] = 0; for (int k = 0; k < 4; ++k) o[r * 4 + c] += a[r * 4 + k] * b[k * 4 + c]; } };
	const auto inv = [](const double *m, double *o) { double a[4][8]; for (int r = 0; r < 4; ++r) for (int c = 0; c < 8; ++c) a[r][c] = c < 4 ? m[r * 4 + c] : c - 4 == r; for (int i = 0; i < 4; ++i) { int p = i; for (int r = i; r < 4; ++r) if (std::fabs(a[r][i]) > std::fabs(a[p][i])) p = r; if (std::fabs(a[p][i]) < 1e-12) return false; for (int c = 0; c < 8; ++c) std::swap(a[i][c], a[p][c]); const double d = a[i][i]; for (double &x : a[i]) x /= d; for (int r = 0; r < 4; ++r) if (r != i) { const double k = a[r][i]; for (int c = 0; c < 8; ++c) a[r][c] -= k * a[i][c]; } } for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) o[r * 4 + c] = a[r][c + 4]; return true; };
	const auto out = [](const double *m, float *o) { for (int r = 0; r < 4; ++r) for (int c = 0; c < 4; ++c) o[c * 4 + r] = static_cast<float>(m[r * 4 + c]); };
	const float s = v2c[14] < 0 ? -1.0f : 1.0f; for (int i = 0; i < 3; ++i) { f.pos[i] = iv[i * 4 + 3]; f.right[i] = iv[i * 4]; f.up[i] = iv[i * 4 + 1]; f.fwd[i] = iv[i * 4 + 2] * s; }
	M P, iP, V, pV, piV, pP, t, u; for (int i = 0; i < 16; ++i) { P[i] = v2c[i]; V[i] = iv[i]; piV[i] = piv[i]; t[i] = pip[i]; } P[2] = P[6] = 0;   // [0][2], [1][2]: the jitter
	for (int i = 0; i < 3; ++i) { piV[i * 4 + 3] -= V[i * 4 + 3]; V[i * 4 + 3] = 0; }
	if (!inv(P, iP)) return; out(P, f.view_to_clip); out(iP, f.inv_proj);
	if (prev && inv(t, pP) && inv(piV, pV)) { pP[2] = pP[6] = 0; mul(V, iP, t); mul(pV, t, u); mul(pP, u, t); } else for (int i = 0; i < 16; ++i) t[i] = i % 5 == 0;
	out(t, f.clip_to_prev); if (inv(t, u)) out(u, f.prev_to_clip);
}
static bool fg_is_screen(uint64_t r) { for (uint64_t b : fg.bb) if (b && b == r) return true; return false; }
// Just before the game's last draw (src: the picture with the HUD, in state; bb: the screen, a render target, whole picture drawn over it)
static void fg_last_draw(ID3D12GraphicsCommandList *l, uint64_t list, ID3D12Resource *src, D3D12_RESOURCE_STATES state, ID3D12Resource *bb, const std::function<void()> &draw)
{
	std::lock_guard<std::mutex> lock(fg.m);
	const UINT k = fg.id & 3; if (fg.clean_of != fg.id || reinterpret_cast<uint64_t>(src) != fg.picture || fg.hud_rec == fg.id || !fg_like(fg.keep, src) || !fg_like(fg.nohud[k], bb)) return;
	fg_bar(l, { { src, state, FG_CS }, { fg.keep, FG_0, FG_CD }, { fg.clean, FG_0, FG_CS } }); l->CopyResource(fg.keep, src);
	fg_bar(l, { { src, FG_CS, FG_CD } }); l->CopyResource(src, fg.clean); fg_bar(l, { { src, FG_CD, state } });
	draw();
	fg_bar(l, { { bb, FG_RT, FG_CS }, { fg.nohud[k], FG_0, FG_CD }, { src, state, FG_CD }, { fg.keep, FG_CD, FG_CS } });
	l->CopyResource(fg.nohud[k], bb); l->CopyResource(src, fg.keep);
	fg_bar(l, { { bb, FG_CS, FG_RT }, { fg.nohud[k], FG_CD, FG_0 }, { src, FG_CD, state }, { fg.keep, FG_CS, FG_0 }, { fg.clean, FG_CS, FG_0 } });
	fg.lists[list].hud = fg.hud_rec = fg.id;
}
static void fg_submitted(uint64_t list)   // in the order the GPU gets them
{
	if (!fg.live) return;
	std::lock_guard<std::mutex> lock(fg.m); const auto it = fg.lists.find(list); if (it == fg.lists.end()) return;
	if (it->second.scene) fg.scene_at = it->second.scene; if (it->second.hud) fg.hud_at = it->second.hud; fg.lists.erase(it);
}
static void fg_on_present()
{
	if (!fg.live) return;
	std::lock_guard<std::mutex> lock(fg.m); ++fg.presents;
	for (size_t i = 0; i < fg.old.size();) if (fg.presents > fg.old[i].first + 8) { fg.old[i].second->Release(); fg.old.erase(fg.old.begin() + i); } else ++i;
	const bool cut = g_fg_cutscene.load(), want = fg_running() && fg.scene_at > fg.shown && (!g_fg_cut.load() || cut);
	static int steady = 0; steady = want ? std::min(steady + 1, 100) : 0;   // switched on again: the first frames in between came out wrong (tests): 3 frames first
	const bool on = want && (steady > 3 || !g_fg_cut.load()), hud = on && fg.hud_at == fg.scene_at;   // menus, loading, videos: nothing to go by, no frames in between
	// The real frame waits for the one before it: about half the game's frame time, and a few ms to make it. Sound waits as long (cutscenes only:
	// in play it would lag behind what one does). Lips and voice: people notice sound ahead of the picture from about 45 ms (ITU-R BT.1359).
	{
		LARGE_INTEGER t, f; QueryPerformanceCounter(&t); QueryPerformanceFrequency(&f); static LARGE_INTEGER last = {}; static float dt = 33;
		if (fg.scene_at > fg.shown && last.QuadPart) dt += (std::fmin(static_cast<float>((t.QuadPart - last.QuadPart) * 1000.0 / f.QuadPart), 100.0f) - dt) * 0.05f;
		if (fg.scene_at > fg.shown) last = t;
		const int a = g_fg_audio.load(); g_audio_delay_ms = on && cut ? (a < 0 ? 0.5f * dt + 5 : static_cast<float>(a)) : 0.0f;
	}
	fg.be->present(fg.scene_at, hud ? fg.nohud[fg.scene_at & 3] : nullptr, on, fg.desc, fg.hdr_pq); fg.shown = fg.scene_at; ++(on ? fg.n_on : fg.n_off); fg.n_nohud += hud;
}
static void fg_after_present() { if (fg.live) fg.be->after_present(); }
static void fg_swapchain(IDXGISwapChain *sc, const uint64_t *bb, UINT n, bool pq)   // made or resized
{
	if (!fg.live) return;
	std::lock_guard<std::mutex> lock(fg.m); IDXGISwapChain1 *s1 = nullptr; if (SUCCEEDED(sc->QueryInterface(IID_PPV_ARGS(&s1)))) { s1->GetDesc1(&fg.desc); s1->Release(); }
	for (UINT i = 0; i < 16; ++i) fg.bb[i] = i < n ? bb[i] : 0; fg.hdr_pq = pq;
}
static void fg_before_resize() { if (!fg.live) return; std::lock_guard<std::mutex> lock(fg.m); fg.be->stop(); for (auto &b : fg.bb) b = 0; }
static void fg_report()
{
	if (!fg.live) return;
	std::lock_guard<std::mutex> lock(fg.m); const uint64_t m = fg.be->made.load();
	logf("[fg] lately (%s): %u of the game's frames with one in between, %u without (menus, loading, off), %u with the HUD kept apart | %llu frames generated%s%s", fg.be->name(), fg.n_on, fg.n_off, fg.n_nohud, static_cast<unsigned long long>(m - fg.made0), fg.be->error.empty() ? "" : " | ", fg.be->error.c_str());
	fg.made0 = m; fg.n_on = fg.n_off = fg.n_nohud = 0;
}

#ifdef FG_TEST
static void (*fg_tap)(ID3D12GraphicsCommandList *, ID3D12Resource *) = nullptr;   // the test looks at the frames made
#endif
// ---- FSR ---------------------------------------------------------------------------------------------------------------------------------------
struct fg_fsr final : fg_backend
{
	HMODULE dll = nullptr, loader = nullptr; PfnFfxCreateContext create_ctx = nullptr; PfnFfxDestroyContext destroy_ctx = nullptr; PfnFfxConfigure configure = nullptr; PfnFfxDispatch dispatch = nullptr;
	ffxContext sc_ctx = nullptr, ctx = nullptr; IDXGISwapChain4 *sc = nullptr; ID3D12Device *dev = nullptr; UINT w = 0, h = 0, rw = 0, rh = 0; DXGI_FORMAT fmt = DXGI_FORMAT_UNKNOWN; bool enabled = false, pq = false, bad = false; std::atomic<bool> reset{ true }; UINT want_w = 0, want_h = 0;
	const char *name() override { return "FSR"; }
	bool load(const std::wstring &dir) override
	{
		const std::wstring f = dir + L"fc6_rtgi_ffx\\"; dll = LoadLibraryExW((f + L"amd_fidelityfx_framegeneration_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
		loader = dll ? LoadLibraryExW((f + L"amd_fidelityfx_loader_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) : nullptr; if (!loader) { error = "fc6_rtgi_ffx\\amd_fidelityfx_framegeneration_dx12.dll is missing"; return false; }
		const auto get = [&](const char *n) { return reinterpret_cast<void *>(GetProcAddress(loader, n)); };
		create_ctx = reinterpret_cast<PfnFfxCreateContext>(get("ffxCreateContext")); destroy_ctx = reinterpret_cast<PfnFfxDestroyContext>(get("ffxDestroyContext")); configure = reinterpret_cast<PfnFfxConfigure>(get("ffxConfigure")); dispatch = reinterpret_cast<PfnFfxDispatch>(get("ffxDispatch"));
		if (!create_ctx || !destroy_ctx || !configure || !dispatch) { error = "FSR's loader has no FidelityFX API"; return false; } return true;
	}
	HRESULT create(IDXGIFactory2 *f, ID3D12CommandQueue *q, HWND win, const DXGI_SWAP_CHAIN_DESC1 *d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fd, IDXGISwapChain1 **out) override
	{
		if (sc_ctx) { destroy_ctx(&sc_ctx, nullptr); sc_ctx = nullptr; sc = nullptr; }
		if (!dev) q->GetDevice(IID_PPV_ARGS(&dev));
		DXGI_SWAP_CHAIN_DESC1 dd = *d; DXGI_SWAP_CHAIN_FULLSCREEN_DESC ff = fd ? *fd : DXGI_SWAP_CHAIN_FULLSCREEN_DESC{}; IDXGISwapChain4 *s = nullptr;
		ffxCreateContextDescFrameGenerationSwapChainVersionDX12 v = {}; v.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_VERSION_DX12; v.version = FFX_FRAMEGENERATION_SWAPCHAIN_DX12_VERSION;
		ffxCreateContextDescFrameGenerationSwapChainForHwndDX12 c = {}; c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_FOR_HWND_DX12; c.header.pNext = &v.header;
		c.swapchain = &s; c.hwnd = win; c.desc = &dd; c.fullscreenDesc = fd ? &ff : nullptr; c.dxgiFactory = f; c.gameQueue = q;
		const auto r = create_ctx(&sc_ctx, &c.header, nullptr); if (r != FFX_API_RETURN_OK || !s) { char b[64]; snprintf(b, sizeof(b), "error %u from its swap chain", static_cast<unsigned>(r)); error = b; sc_ctx = nullptr; return E_FAIL; }
		sc = s; *out = s; return S_OK;
	}
	void scene(ID3D12GraphicsCommandList *l, const fg_frame &f, uint64_t id) override
	{
		want_w = f.w; want_h = f.h; if (!ctx || f.w > rw || f.h > rh) return;
		const auto R = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE; fg_bar(l, { { f.depth, FG_0, R }, { f.mv, FG_0, R } });
		ffxDispatchDescFrameGenerationPrepareV2 p = {}; p.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATION_PREPARE_V2; p.frameID = id; p.commandList = l; p.renderSize = { f.w, f.h }; p.jitterOffset = { f.jx, f.jy }; p.motionVectorScale = { 1, 1 };
		p.frameTimeDelta = f.dt; p.reset = f.reset; p.cameraNear = FLT_MAX; p.cameraFar = f.near_z; p.cameraFovAngleVertical = f.fov; p.viewSpaceToMetersFactor = 1;
		p.depth = ffxApiGetResourceDX12(f.depth, FFX_API_RESOURCE_STATE_COMPUTE_READ); p.motionVectors = ffxApiGetResourceDX12(f.mv, FFX_API_RESOURCE_STATE_COMPUTE_READ);
		memcpy(p.cameraPosition, f.pos, 12); memcpy(p.cameraUp, f.up, 12); memcpy(p.cameraRight, f.right, 12); memcpy(p.cameraForward, f.fwd, 12);
		const auto r = dispatch(&ctx, &p.header); if (r != FFX_API_RETURN_OK) fail("the scene", r); if (f.reset) reset = true;
		fg_bar(l, { { f.depth, R, FG_0 }, { f.mv, R, FG_0 } });
	}
	void fail(const char *what, uint32_t r) { if (error.empty()) { char b[96]; snprintf(b, sizeof(b), "error %u at %s", r, what); error = b; logf("[fg] FSR: %s.", b); } }
	static ffxReturnCode_t made_one(ffxDispatchDescFrameGeneration *p, void *u)
	{
		auto *t = static_cast<fg_fsr *>(u); if (t->reset.exchange(false)) p->reset = true;
		const auto r = t->dispatch(&t->ctx, &p->header);
#ifdef FG_TEST
		if (fg_tap) fg_tap(static_cast<ID3D12GraphicsCommandList *>(p->commandList), static_cast<ID3D12Resource *>(p->outputs[0].resource));
#endif
		if (r == FFX_API_RETURN_OK) t->made += p->numGeneratedFrames; else t->fail("a frame", r); return r;
	}
	void set(bool on, uint64_t id, ID3D12Resource *nohud)
	{
		if (on && !enabled) reset = true;   // its last frame is from before it was off (a cutscene starting): no frame in between from that
		ffxConfigureDescFrameGeneration c = {}; c.header.type = FFX_API_CONFIGURE_DESC_TYPE_FRAMEGENERATION; c.swapChain = sc; c.frameGenerationEnabled = on; c.allowAsyncWorkloads = false; c.frameID = id; c.generationRect = { 0, 0, static_cast<int32_t>(w), static_cast<int32_t>(h) };
		c.frameGenerationCallback = made_one; c.frameGenerationCallbackUserContext = this; if (nohud) c.HUDLessColor = ffxApiGetResourceDX12(nohud, FFX_API_RESOURCE_STATE_COMMON);
		const auto r = configure(&ctx, &c.header); if (r != FFX_API_RETURN_OK) fail("its settings", r); enabled = on;
	}
	void present(uint64_t id, ID3D12Resource *nohud, bool on, const DXGI_SWAP_CHAIN_DESC1 &d, bool hdr) override
	{
		if (bad || !sc) return;
		if (on && (!ctx || w != d.Width || h != d.Height || fmt != d.Format || pq != hdr || want_w > rw || want_h > rh))
		{
			stop(); w = d.Width; h = d.Height; fmt = d.Format; pq = hdr; rw = std::max(want_w, w); rh = std::max(want_h, h);   // cutscenes draw at the screen's size
			ffxCreateBackendDX12Desc be = {}; be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; be.device = dev;
			ffxCreateContextDescFrameGenerationVersion v = {}; v.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION_VERSION; v.header.pNext = &be.header; v.version = FFX_FRAMEGENERATION_VERSION;
			ffxCreateContextDescFrameGeneration c = {}; c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_FRAMEGENERATION; c.header.pNext = &v.header; c.displaySize = { w, h }; c.maxRenderSize = { rw, rh }; c.backBufferFormat = ffxApiGetSurfaceFormatDX12(fmt);
			c.flags = FFX_FRAMEGENERATION_ENABLE_DEPTH_INVERTED | FFX_FRAMEGENERATION_ENABLE_DEPTH_INFINITE | (hdr || fmt == DXGI_FORMAT_R16G16B16A16_FLOAT ? FFX_FRAMEGENERATION_ENABLE_HIGH_DYNAMIC_RANGE : 0);
			const auto r = create_ctx(&ctx, &c.header, nullptr); if (r != FFX_API_RETURN_OK) { ctx = nullptr; bad = true; fail("the start", r); return; }
			reset = true; logf("[fg] FSR frame generation created: %ux%u, scene up to %ux%u, format %u%s.", w, h, rw, rh, fmt, hdr ? ", HDR10" : ""); return;   // from the next frame on: this one's scene wasn't handed over
		}
		if (ctx && (on || enabled)) set(on, id, nohud);
	}
	void stop() override
	{
		if (!ctx) return;
		if (enabled) set(false, 0, nullptr);
		ffxDispatchDescFrameGenerationSwapChainWaitForPresentsDX12 p = {}; p.header.type = FFX_API_DISPATCH_DESC_TYPE_FRAMEGENERATIONSWAPCHAIN_WAIT_FOR_PRESENTS_DX12; if (sc_ctx) dispatch(&sc_ctx, &p.header);
		destroy_ctx(&ctx, nullptr); ctx = nullptr;
	}
};
static std::unique_ptr<fg_backend> fg_make_dlss();
static std::unique_ptr<fg_backend> fg_make(int kind) { return kind == 1 ? std::unique_ptr<fg_backend>(new fg_fsr) : kind == 2 ? fg_make_dlss() : nullptr; }
