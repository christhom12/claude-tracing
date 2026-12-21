// Claude Tracing for DX11 games: the in-game add-on of the framework. One source for 32-bit (.addon32) and
// 64-bit (.addon64) games. What a game needs identified lives in profile.hpp; everything here is generic.
//
// 0.1:
//  * Memory log: RAM, address space (the limit of 32-bit games), video memory, what moved into system RAM,
//    and every texture and buffer the game makes and frees. A burst (the game makes a lot at once) or a spill
//    (video memory moves into system RAM) is listed in detail: size, format and use of what was made.
//  * HDR output: the swap chain becomes HDR10 or scRGB; the game's SDR picture is shown at paper white
//    until its tonemap is replaced by ACES (shaders/aces.hlsli, tested; put in once the recon finds the pass).
//  * Frame capture (F2): every pass of a frame with its targets, inputs and pixel shader, tonemap
//    candidates marked. That's how each game's profile gets filled in.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <psapi.h>
#include <d3d11_1.h>
#include <dxgi1_6.h>
#include "settings.hpp"
#include "profile.hpp"
#include "aces_params.hpp"
#include "gen/vs_main.h"
#include "gen/ps_blit.h"
#include "gen/ps_sdr_to_hdr.h"
#include <share.h>
#include <algorithm>
#include <cstdarg>
#include <cstdio>
#include <map>
#include <mutex>
#include <shared_mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

using namespace reshade::api;

static const char *const VERSION = "0.1";
static const char *const ARCH = sizeof(void *) == 8 ? "64-bit" : "32-bit";

extern "C" __declspec(dllexport) const char *NAME = "Claude Tracing";
extern "C" __declspec(dllexport) const char *DESCRIPTION =
	"Claude Tracing framework for DX11 games: memory log, HDR output, frame capture. Writes claudetracingdx11.log.";

// ---- log --------------------------------------------------------------------------------------------------
static std::mutex g_log_m;
static FILE *g_log;
static std::wstring g_dir;

static void logs(const std::string &s)
{
	std::lock_guard<std::mutex> lock(g_log_m);
	if (!g_log) return;
	fwrite(s.data(), 1, s.size(), g_log);
	fputc('\n', g_log);
	fflush(g_log);
}
static std::string strf(const char *fmt, ...)
{
	char b[2048];
	va_list a; va_start(a, fmt); vsnprintf(b, sizeof(b), fmt, a); va_end(a);
	return b;
}
#define logf(...) logs(strf(__VA_ARGS__))

template <class T> static void release(T *&p) { if (p) { p->Release(); p = nullptr; } }

static double now_s()
{
	static LARGE_INTEGER f = [] { LARGE_INTEGER x; QueryPerformanceFrequency(&x); return x; }();
	LARGE_INTEGER t; QueryPerformanceCounter(&t);
	return static_cast<double>(t.QuadPart) / static_cast<double>(f.QuadPart);
}

static uint32_t crc32_of(const void *p, size_t n)
{
	static uint32_t tab[256];
	static bool ready = false;
	if (!ready)
	{
		for (uint32_t i = 0; i < 256; ++i) { uint32_t c = i; for (int k = 0; k < 8; ++k) c = c & 1 ? 0xEDB88320u ^ (c >> 1) : c >> 1; tab[i] = c; }
		ready = true;
	}
	uint32_t c = 0xFFFFFFFFu;
	const uint8_t *b = static_cast<const uint8_t *>(p);
	for (size_t i = 0; i < n; ++i) c = tab[(c ^ b[i]) & 0xFF] ^ (c >> 8);
	return ~c;
}

// ---- names ------------------------------------------------------------------------------------------------
static std::string fmt_name(format f)
{
	switch (f)
	{
	case format::unknown: return "unknown";
	case format::r8g8b8a8_typeless: return "rgba8_typeless";
	case format::r8g8b8a8_unorm: return "rgba8";
	case format::r8g8b8a8_unorm_srgb: return "rgba8_srgb";
	case format::b8g8r8a8_typeless: return "bgra8_typeless";
	case format::b8g8r8a8_unorm: return "bgra8";
	case format::b8g8r8a8_unorm_srgb: return "bgra8_srgb";
	case format::b8g8r8x8_unorm: return "bgrx8";
	case format::b8g8r8x8_unorm_srgb: return "bgrx8_srgb";
	case format::r10g10b10a2_typeless: return "rgb10a2_typeless";
	case format::r10g10b10a2_unorm: return "rgb10a2";
	case format::r11g11b10_float: return "r11g11b10f";
	case format::r16g16b16a16_typeless: return "rgba16_typeless";
	case format::r16g16b16a16_float: return "rgba16f";
	case format::r16g16b16a16_unorm: return "rgba16";
	case format::r32g32b32a32_typeless: return "rgba32_typeless";
	case format::r32g32b32a32_float: return "rgba32f";
	case format::r16g16_float: return "rg16f";
	case format::r16g16_unorm: return "rg16";
	case format::r16g16_typeless: return "rg16_typeless";
	case format::r32_float: return "r32f";
	case format::r32_typeless: return "r32_typeless";
	case format::r16_float: return "r16f";
	case format::r16_unorm: return "r16";
	case format::r16_typeless: return "r16_typeless";
	case format::r8_unorm: return "r8";
	case format::r8g8_unorm: return "rg8";
	case format::a8_unorm: return "a8";
	case format::d16_unorm: return "d16";
	case format::d24_unorm_s8_uint: return "d24s8";
	case format::r24_g8_typeless: return "r24g8_typeless";
	case format::d32_float: return "d32f";
	case format::d32_float_s8_uint: return "d32fs8";
	case format::r32_g8_typeless: return "r32g8x24_typeless";
	case format::bc1_typeless: case format::bc1_unorm: return "bc1";
	case format::bc1_unorm_srgb: return "bc1_srgb";
	case format::bc2_typeless: case format::bc2_unorm: return "bc2";
	case format::bc3_typeless: case format::bc3_unorm: return "bc3";
	case format::bc3_unorm_srgb: return "bc3_srgb";
	case format::bc4_typeless: case format::bc4_unorm: return "bc4";
	case format::bc5_typeless: case format::bc5_unorm: return "bc5";
	case format::bc7_typeless: case format::bc7_unorm: return "bc7";
	case format::bc7_unorm_srgb: return "bc7_srgb";
	default: return strf("fmt%u", static_cast<uint32_t>(f));
	}
}
static bool is_srgb(format f) { return format_to_default_typed(f, 1) == f && format_to_default_typed(f, 0) != f; }

// ---- the game's resources ---------------------------------------------------------------------------------
enum { C_TARGET, C_TEXTURE, C_BUFFER, C_N };
static const char *const C_NAMES[C_N] = { "render targets", "textures", "buffers" };
struct res_rec { resource_desc d; uint64_t bytes; int cls; };

static std::mutex g_res_m;
static std::unordered_map<uint64_t, res_rec> g_res;
static std::unordered_map<uint64_t, uint64_t> g_view_res;   // view -> resource
static uint64_t g_live_n[C_N], g_live_b[C_N];
static uint64_t g_made_b, g_freed_b; static uint32_t g_made_n, g_freed_n;   // since the last tick
static std::vector<res_rec> g_made_recent;                                  // this tick, capped
static std::unordered_set<uint64_t> g_depth_sizes;
static std::atomic<uint64_t> g_frame{ 0 };

static uint64_t res_bytes(const resource_desc &d)
{
	if (d.type == resource_type::buffer) return d.buffer.size;
	if (d.type == resource_type::unknown || d.type == resource_type::surface) return 0;
	bool vol = d.type == resource_type::texture_3d;
	uint32_t w = d.texture.width, h = d.texture.height;
	uint32_t layers = vol ? 1 : std::max<uint32_t>(d.texture.depth_or_layers, 1), depth = vol ? d.texture.depth_or_layers : 1;
	uint32_t levels = std::max<uint32_t>(d.texture.levels, 1);
	uint64_t total = 0;
	for (uint32_t l = 0; l < levels; ++l)
	{
		uint32_t lw = std::max(w >> l, 1u), lh = std::max(h >> l, 1u), ld = std::max(depth >> l, 1u);
		uint64_t slice = format_slice_pitch(d.texture.format, format_row_pitch(d.texture.format, lw), lh);
		if (slice == 0) slice = static_cast<uint64_t>(lw) * lh * 4;
		total += slice * ld;
	}
	return total * layers * std::max<uint32_t>(d.texture.samples, 1);
}
static int cls_of(const resource_desc &d)
{
	if (d.type == resource_type::buffer) return C_BUFFER;
	return (d.usage & (resource_usage::render_target | resource_usage::depth_stencil)) != 0 ? C_TARGET : C_TEXTURE;
}
static std::string usage_str(const resource_desc &d)
{
	std::string s;
	auto add = [&](resource_usage u, const char *n) { if ((d.usage & u) != 0) { if (!s.empty()) s += '+'; s += n; } };
	add(resource_usage::render_target, "RT"); add(resource_usage::depth_stencil, "DS"); add(resource_usage::shader_resource, "SR");
	add(resource_usage::unordered_access, "UA"); add(resource_usage::vertex_buffer, "VB"); add(resource_usage::index_buffer, "IB");
	add(resource_usage::constant_buffer, "CB");
	if (d.heap == memory_heap::upload) s += s.empty() ? "dynamic" : "+dynamic";
	if (d.heap == memory_heap::readback) s += s.empty() ? "staging" : "+staging";
	return s.empty() ? "-" : s;
}
static std::string res_str(const resource_desc &d)
{
	if (d.type == resource_type::buffer) return strf("buffer %s", usage_str(d).c_str());
	const char *t = d.type == resource_type::texture_3d ? "3D" : d.type == resource_type::texture_1d ? "1D" : (d.flags & resource_flags::cube_compatible) != 0 ? "cube" : "2D";
	std::string s = strf("%s %ux%u %s", t, d.texture.width, d.texture.height, fmt_name(d.texture.format).c_str());
	if (d.texture.depth_or_layers > 1) s += strf(" x%u", d.texture.depth_or_layers);
	if (d.texture.samples > 1) s += strf(" msaa%u", d.texture.samples);
	if (d.texture.levels > 1) s += strf(" mips%u", d.texture.levels);
	return s + " " + usage_str(d);
}

// ---- our objects on the game's device ---------------------------------------------------------------------
static struct
{
	device *dev = nullptr;
	ID3D11Device *d3d = nullptr;
	ID3DDeviceContextState *state = nullptr;   // our own pipeline state; the game's is swapped back after our passes
	IDXGIAdapter3 *adapter = nullptr;
	std::string gpu_name;
	ID3D11VertexShader *vs = nullptr;
	ID3D11PixelShader *ps_blit = nullptr, *ps_hdr = nullptr;
	ID3D11SamplerState *samp = nullptr;
	ID3D11Buffer *cb = nullptr;
	ID3D11Texture2D *copy = nullptr; ID3D11ShaderResourceView *copy_srv = nullptr;   // the back buffer, before our HDR pass
	ID3D11Texture2D *blit = nullptr; ID3D11ShaderResourceView *blit_srv = nullptr; format blit_fmt = format::unknown; uint32_t blit_w = 0, blit_h = 0;
	std::unordered_map<uint64_t, ID3D11RenderTargetView *> bb_rtv;
} g;

struct present_cb { float paper_white, peak; uint32_t out_mode, in_linear, in_gamma; float pad[3]; };

static bool gpu_setup(device *dev)
{
	if (g.dev == dev) return true;
	if (g.dev != nullptr || dev->get_api() != device_api::d3d11) return false;
	g.dev = dev;
	g.d3d = reinterpret_cast<ID3D11Device *>(static_cast<uintptr_t>(dev->get_native()));
	g.d3d->AddRef();
	ID3D11Device1 *d1 = nullptr;
	if (SUCCEEDED(g.d3d->QueryInterface(IID_PPV_ARGS(&d1))))
	{
		D3D_FEATURE_LEVEL fl = g.d3d->GetFeatureLevel();
		if (FAILED(d1->CreateDeviceContextState(0, &fl, 1, D3D11_SDK_VERSION, __uuidof(ID3D11Device), nullptr, &g.state)))
			logs("[gpu] No context state object: HDR passes are off.");
		d1->Release();
	}
	IDXGIDevice *dx = nullptr; IDXGIAdapter *ad = nullptr;
	if (SUCCEEDED(g.d3d->QueryInterface(IID_PPV_ARGS(&dx))) && SUCCEEDED(dx->GetAdapter(&ad)))
	{
		DXGI_ADAPTER_DESC ds{}; ad->GetDesc(&ds);
		char name[128] = {}; WideCharToMultiByte(CP_UTF8, 0, ds.Description, -1, name, sizeof(name), nullptr, nullptr);
		g.gpu_name = name;
		if (FAILED(ad->QueryInterface(IID_PPV_ARGS(&g.adapter)))) logs("[gpu] No IDXGIAdapter3: video memory can't be read.");
		logf("[gpu] %s, %llu MB video memory, feature level %x.", name, static_cast<unsigned long long>(ds.DedicatedVideoMemory >> 20), g.d3d->GetFeatureLevel());
	}
	release(ad); release(dx);
	g.d3d->CreateVertexShader(g_vs_main, sizeof(g_vs_main), nullptr, &g.vs);
	g.d3d->CreatePixelShader(g_ps_blit, sizeof(g_ps_blit), nullptr, &g.ps_blit);
	g.d3d->CreatePixelShader(g_ps_sdr_to_hdr, sizeof(g_ps_sdr_to_hdr), nullptr, &g.ps_hdr);
	D3D11_SAMPLER_DESC sd{}; sd.Filter = D3D11_FILTER_MIN_MAG_MIP_LINEAR; sd.AddressU = sd.AddressV = sd.AddressW = D3D11_TEXTURE_ADDRESS_CLAMP; sd.MaxLOD = D3D11_FLOAT32_MAX;
	g.d3d->CreateSamplerState(&sd, &g.samp);
	D3D11_BUFFER_DESC bd{}; bd.ByteWidth = sizeof(present_cb); bd.BindFlags = D3D11_BIND_CONSTANT_BUFFER; bd.Usage = D3D11_USAGE_DEFAULT;
	g.d3d->CreateBuffer(&bd, nullptr, &g.cb);
	return true;
}
static void hdr_release_views()
{
	for (auto &e : g.bb_rtv) e.second->Release();
	g.bb_rtv.clear();
	release(g.copy_srv); release(g.copy);
}
static void gpu_release()
{
	hdr_release_views();
	release(g.blit_srv); release(g.blit);
	release(g.cb); release(g.samp); release(g.ps_hdr); release(g.ps_blit); release(g.vs);
	release(g.adapter); release(g.state); release(g.d3d);
	g.dev = nullptr;
}

// Our passes run in our own state object; the game's whole pipeline state comes back afterwards.
struct ctx_scope
{
	ID3D11DeviceContext1 *c1 = nullptr; ID3DDeviceContextState *prev = nullptr;
	explicit ctx_scope(ID3D11DeviceContext *ctx)
	{
		if (g.state != nullptr && SUCCEEDED(ctx->QueryInterface(IID_PPV_ARGS(&c1)))) c1->SwapDeviceContextState(g.state, &prev);
	}
	~ctx_scope()
	{
		if (!c1) return;
		c1->SwapDeviceContextState(prev, nullptr);
		release(prev); release(c1);
	}
	bool ok() const { return c1 != nullptr; }
};

static void draw_full(ID3D11DeviceContext *ctx, ID3D11RenderTargetView *rtv, ID3D11ShaderResourceView *srv, ID3D11PixelShader *ps, uint32_t w, uint32_t h)
{
	ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
	ctx->VSSetShader(g.vs, nullptr, 0);
	ctx->PSSetShader(ps, nullptr, 0);
	ctx->PSSetShaderResources(0, 1, &srv);
	ctx->PSSetSamplers(0, 1, &g.samp);
	ctx->PSSetConstantBuffers(0, 1, &g.cb);
	D3D11_VIEWPORT vp{ 0, 0, static_cast<float>(w), static_cast<float>(h), 0, 1 };
	ctx->RSSetViewports(1, &vp);
	ctx->OMSetRenderTargets(1, &rtv, nullptr);
	ctx->Draw(3, 0);
	ID3D11ShaderResourceView *none = nullptr;
	ctx->PSSetShaderResources(0, 1, &none);
}

// ---- HDR output -------------------------------------------------------------------------------------------
static std::mutex g_hdr_m;
static struct
{
	bool requested = false, active = false, linear_writes = false;
	format fmt = format::unknown, game_fmt = format::unknown;
	uint32_t w = 0, h = 0;
	std::unordered_set<uint64_t> bbs;
	std::string status = "off";
	uint32_t blits = 0, deferred_skips = 0;
} g_hdr;

static bool is_bb(resource r) { std::lock_guard<std::mutex> lock(g_hdr_m); return g_hdr.bbs.count(r.handle) != 0; }

static ID3D11RenderTargetView *bb_rtv(resource bb)
{
	auto it = g.bb_rtv.find(bb.handle);
	if (it != g.bb_rtv.end()) return it->second;
	ID3D11RenderTargetView *v = nullptr;
	g.d3d->CreateRenderTargetView(reinterpret_cast<ID3D11Resource *>(static_cast<uintptr_t>(bb.handle)), nullptr, &v);
	g.bb_rtv[bb.handle] = v;
	return v;
}

static bool on_create_swapchain(device_api api, swapchain_desc &d, void *)
{
	if (api != device_api::d3d11 || !cfg.hdr_on) return false;
	std::lock_guard<std::mutex> lock(g_hdr_m);
	g_hdr.game_fmt = d.back_buffer.texture.format;
	logf("[hdr] The game asks for a %ux%u %s swap chain, %u buffers, swap effect %u, flags %x.", d.back_buffer.texture.width, d.back_buffer.texture.height,
		fmt_name(d.back_buffer.texture.format).c_str(), d.back_buffer_count, d.present_mode, d.present_flags);
	if (d.back_buffer.texture.samples > 1)
	{
		g_hdr.status = "off: the game draws multisampled straight into the back buffer (turn its MSAA off)";
		logf("[hdr] %s.", g_hdr.status.c_str());
		g_hdr.requested = false;
		return false;
	}
	d.back_buffer.texture.format = cfg.hdr_format == 0 ? format::r10g10b10a2_unorm : format::r16g16b16a16_float;
	if (d.present_mode == 0) d.present_mode = 4;        // DISCARD -> FLIP_DISCARD (HDR needs the flip model)
	else if (d.present_mode == 1) d.present_mode = 3;   // SEQUENTIAL -> FLIP_SEQUENTIAL
	d.back_buffer_count = std::max(d.back_buffer_count, 2u);
	g_hdr.requested = true;
	return true;
}

static void on_init_swapchain(swapchain *sc, bool)
{
	device *dev = sc->get_device();
	if (!gpu_setup(dev)) return;
	resource bb0 = sc->get_back_buffer(0);
	resource_desc bd = dev->get_resource_desc(bb0);
	std::lock_guard<std::mutex> lock(g_hdr_m);
	g_hdr.bbs.clear();
	for (uint32_t i = 0; i < sc->get_back_buffer_count(); ++i) g_hdr.bbs.insert(sc->get_back_buffer(i).handle);
	g_hdr.fmt = bd.texture.format; g_hdr.w = bd.texture.width; g_hdr.h = bd.texture.height;
	g_hdr.active = false;
	if (!g_hdr.requested) return;
	if (g_hdr.fmt != format::r10g10b10a2_unorm && g_hdr.fmt != format::r16g16b16a16_float)
	{
		g_hdr.status = "off: the swap chain didn't take the HDR format";
		logf("[hdr] %s (%s).", g_hdr.status.c_str(), fmt_name(g_hdr.fmt).c_str());
		return;
	}
	if (!g.state) { g_hdr.status = "off: no context state object"; return; }
	auto *native = reinterpret_cast<IDXGISwapChain *>(static_cast<uintptr_t>(sc->get_native()));
	IDXGISwapChain3 *s3 = nullptr;
	if (FAILED(native->QueryInterface(IID_PPV_ARGS(&s3)))) { g_hdr.status = "off: no IDXGISwapChain3 (Windows too old?)"; logf("[hdr] %s.", g_hdr.status.c_str()); return; }
	bool pq = g_hdr.fmt == format::r10g10b10a2_unorm;
	DXGI_COLOR_SPACE_TYPE cs = pq ? DXGI_COLOR_SPACE_RGB_FULL_G2084_NONE_P2020 : DXGI_COLOR_SPACE_RGB_FULL_G10_NONE_P709;
	UINT support = 0;
	s3->CheckColorSpaceSupport(cs, &support);
	if ((support & DXGI_SWAP_CHAIN_COLOR_SPACE_SUPPORT_FLAG_PRESENT) == 0 || FAILED(s3->SetColorSpace1(cs)))
	{
		g_hdr.status = "off: the display or Windows doesn't take HDR (is Windows HDR on?)";
		logf("[hdr] %s", g_hdr.status.c_str());
		s3->Release();
		return;
	}
	IDXGISwapChain4 *s4 = nullptr;
	if (SUCCEEDED(s3->QueryInterface(IID_PPV_ARGS(&s4))))
	{
		DXGI_HDR_METADATA_HDR10 md{};
		md.RedPrimary[0] = 35400; md.RedPrimary[1] = 14600; md.GreenPrimary[0] = 8500; md.GreenPrimary[1] = 39850;
		md.BluePrimary[0] = 6550; md.BluePrimary[1] = 2300; md.WhitePoint[0] = 15635; md.WhitePoint[1] = 16450;
		md.MaxMasteringLuminance = static_cast<UINT>(cfg.peak_nits); md.MinMasteringLuminance = 1;
		md.MaxContentLightLevel = static_cast<UINT16>(cfg.peak_nits); md.MaxFrameAverageLightLevel = static_cast<UINT16>(cfg.paper_white);
		s4->SetHDRMetaData(DXGI_HDR_METADATA_TYPE_HDR10, sizeof(md), &md);
		s4->Release();
	}
	s3->Release();
	D3D11_TEXTURE2D_DESC td{}; td.Width = g_hdr.w; td.Height = g_hdr.h; td.MipLevels = td.ArraySize = 1; td.Format = static_cast<DXGI_FORMAT>(g_hdr.fmt);
	td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
	if (FAILED(g.d3d->CreateTexture2D(&td, nullptr, &g.copy)) || FAILED(g.d3d->CreateShaderResourceView(g.copy, nullptr, &g.copy_srv)))
	{
		g_hdr.status = "off: out of video memory for the copy";
		return;
	}
	g_hdr.active = true;
	g_hdr.status = strf("on: %s %ux%u, the game's SDR picture at paper white (ACES once the tonemap pass is known)", pq ? "HDR10" : "scRGB", g_hdr.w, g_hdr.h);
	logf("[hdr] %s.", g_hdr.status.c_str());
}

static void on_destroy_swapchain(swapchain *sc, bool)
{
	if (sc->get_device() != g.dev) return;
	hdr_release_views();
	std::lock_guard<std::mutex> lock(g_hdr_m);
	g_hdr.bbs.clear();
	g_hdr.active = false;
}

// Views of the back buffer in the game's old format (an sRGB or 8-bit view) take the HDR format instead.
static bool on_create_view(device *dev, resource r, resource_usage, resource_view_desc &d)
{
	if (dev != g.dev || !g_hdr.requested || d.format == format::unknown || !is_bb(r)) return false;
	format bb = dev->get_resource_desc(r).texture.format;
	if (format_to_typeless(d.format) == format_to_typeless(bb)) return false;
	static bool once = false;
	if (!once) { once = true; logf("[hdr] The game makes a %s view of the back buffer: it gets %s.", fmt_name(d.format).c_str(), fmt_name(bb).c_str()); }
	if (is_srgb(d.format)) g_hdr.linear_writes = true;   // it meant the hardware to encode: what it writes is linear
	d.format = bb;
	return true;
}

// Copies into the back buffer from a picture of another format don't work with the HDR format: we draw them.
static bool bb_write(command_list *cl, resource src, uint32_t src_sub, resource dst, uint32_t dst_sub, bool resolve)
{
	if (!g_hdr.active || cl->get_device() != g.dev || !is_bb(dst)) return false;
	resource_desc sd = g.dev->get_resource_desc(src);
	if (sd.type != resource_type::texture_2d || format_to_typeless(sd.texture.format) == format_to_typeless(g_hdr.fmt)) return false;
	if (src_sub != 0 || dst_sub != 0) return false;
	auto *ctx = reinterpret_cast<ID3D11DeviceContext *>(static_cast<uintptr_t>(cl->get_native()));
	if (ctx->GetType() != D3D11_DEVICE_CONTEXT_IMMEDIATE) { ++g_hdr.deferred_skips; return false; }
	format tl = format_to_typeless(sd.texture.format), typed = format_to_default_typed(tl, 0);
	if (!g.blit || g.blit_fmt != tl || g.blit_w != sd.texture.width || g.blit_h != sd.texture.height)
	{
		release(g.blit_srv); release(g.blit);
		D3D11_TEXTURE2D_DESC td{}; td.Width = sd.texture.width; td.Height = sd.texture.height; td.MipLevels = td.ArraySize = 1;
		td.Format = static_cast<DXGI_FORMAT>(tl); td.SampleDesc.Count = 1; td.Usage = D3D11_USAGE_DEFAULT; td.BindFlags = D3D11_BIND_SHADER_RESOURCE;
		D3D11_SHADER_RESOURCE_VIEW_DESC vd{}; vd.Format = static_cast<DXGI_FORMAT>(typed); vd.ViewDimension = D3D11_SRV_DIMENSION_TEXTURE2D; vd.Texture2D.MipLevels = 1;
		if (FAILED(g.d3d->CreateTexture2D(&td, nullptr, &g.blit)) || FAILED(g.d3d->CreateShaderResourceView(g.blit, &vd, &g.blit_srv))) { release(g.blit); return false; }
		g.blit_fmt = tl; g.blit_w = sd.texture.width; g.blit_h = sd.texture.height;
		logf("[hdr] The game copies a %s picture into the back buffer: drawn instead.", res_str(sd).c_str());
	}
	ctx_scope scope(ctx);
	if (!scope.ok()) return false;
	auto *s = reinterpret_cast<ID3D11Resource *>(static_cast<uintptr_t>(src.handle));
	if (resolve || sd.texture.samples > 1) ctx->ResolveSubresource(g.blit, 0, s, 0, static_cast<DXGI_FORMAT>(typed));
	else ctx->CopySubresourceRegion(g.blit, 0, 0, 0, 0, s, 0, nullptr);
	draw_full(ctx, bb_rtv(dst), g.blit_srv, g.ps_blit, g_hdr.w, g_hdr.h);
	++g_hdr.blits;
	return true;
}
static bool on_copy_resource(command_list *cl, resource s, resource d) { return bb_write(cl, s, 0, d, 0, false); }
static bool on_copy_region(command_list *cl, resource s, uint32_t ss, const subresource_box *, resource d, uint32_t ds, const subresource_box *, filter_mode)
{
	return bb_write(cl, s, ss, d, ds, false);
}
static bool on_resolve(command_list *cl, resource s, uint32_t ss, const subresource_box *, resource d, uint32_t ds, uint32_t, uint32_t, uint32_t, format)
{
	return bb_write(cl, s, ss, d, ds, true);
}

static void hdr_encode(command_queue *q, swapchain *sc)
{
	if (!g_hdr.active || !g.copy) return;
	auto *ctx = reinterpret_cast<ID3D11DeviceContext *>(static_cast<uintptr_t>(q->get_immediate_command_list()->get_native()));
	resource bb = sc->get_current_back_buffer();
	present_cb c{ cfg.paper_white, cfg.peak_nits, g_hdr.fmt == format::r10g10b10a2_unorm ? 0u : 1u, g_hdr.linear_writes ? 1u : 0u, static_cast<uint32_t>(cfg.game_gamma), {} };
	ctx_scope scope(ctx);
	if (!scope.ok()) return;
	ctx->UpdateSubresource(g.cb, 0, nullptr, &c, 0, 0);
	ctx->CopyResource(g.copy, reinterpret_cast<ID3D11Resource *>(static_cast<uintptr_t>(bb.handle)));
	draw_full(ctx, bb_rtv(bb), g.copy_srv, g.ps_hdr, g_hdr.w, g_hdr.h);
}

// ---- resources: events ------------------------------------------------------------------------------------
static void on_init_resource(device *dev, const resource_desc &d, const subresource_data *, resource_usage, resource r)
{
	if (dev->get_api() != device_api::d3d11) return;
	res_rec rr{ d, res_bytes(d), cls_of(d) };
	bool new_depth = false;
	{
		std::lock_guard<std::mutex> lock(g_res_m);
		auto it = g_res.find(r.handle);
		if (it != g_res.end()) { --g_live_n[it->second.cls]; g_live_b[it->second.cls] -= it->second.bytes; it->second = rr; }
		else g_res.emplace(r.handle, rr);
		++g_live_n[rr.cls]; g_live_b[rr.cls] += rr.bytes;
		++g_made_n; g_made_b += rr.bytes;
		if (g_made_recent.size() < 8192) g_made_recent.push_back(rr);
		if ((d.usage & resource_usage::depth_stencil) != 0 && d.texture.width >= 640)
			new_depth = g_depth_sizes.insert(static_cast<uint64_t>(d.texture.width) << 32 | d.texture.height).second;
	}
	// A depth buffer of a new size: the render size changed (cutscenes, menus, the map).
	if (new_depth) logf("[size] First depth buffer of %ux%u (%s), frame %llu.", d.texture.width, d.texture.height, fmt_name(d.texture.format).c_str(), static_cast<unsigned long long>(g_frame.load()));
}
static void on_destroy_resource(device *dev, resource r)
{
	if (dev->get_api() != device_api::d3d11) return;
	std::lock_guard<std::mutex> lock(g_res_m);
	auto it = g_res.find(r.handle);
	if (it == g_res.end()) return;
	--g_live_n[it->second.cls]; g_live_b[it->second.cls] -= it->second.bytes;
	++g_freed_n; g_freed_b += it->second.bytes;
	g_res.erase(it);
}
static void on_init_view(device *dev, resource r, resource_usage, const resource_view_desc &, resource_view v)
{
	if (dev->get_api() != device_api::d3d11) return;
	std::lock_guard<std::mutex> lock(g_res_m);
	g_view_res[v.handle] = r.handle;
}
static void on_destroy_view(device *dev, resource_view v)
{
	if (dev->get_api() != device_api::d3d11) return;
	std::lock_guard<std::mutex> lock(g_res_m);
	g_view_res.erase(v.handle);
}
static bool view_desc(uint64_t v, resource_desc &out)
{
	std::lock_guard<std::mutex> lock(g_res_m);
	auto vi = g_view_res.find(v);
	if (vi == g_view_res.end()) return false;
	auto ri = g_res.find(vi->second);
	if (ri != g_res.end()) { out = ri->second.d; return true; }
	if (g.dev) { out = g.dev->get_resource_desc(resource{ vi->second }); return true; }   // the back buffer isn't in our list
	return false;
}

// ---- memory log -------------------------------------------------------------------------------------------
struct mem_now { double ws, priv, va_used, va_total, vram, vram_budget, sys, sys_budget; };
static mem_now mem_read()
{
	const double MB = 1024.0 * 1024.0;
	mem_now m{};
	PROCESS_MEMORY_COUNTERS_EX pmc{}; pmc.cb = sizeof(pmc);
	if (GetProcessMemoryInfo(GetCurrentProcess(), reinterpret_cast<PROCESS_MEMORY_COUNTERS *>(&pmc), sizeof(pmc))) { m.ws = pmc.WorkingSetSize / MB; m.priv = pmc.PrivateUsage / MB; }
	MEMORYSTATUSEX ms{}; ms.dwLength = sizeof(ms);
	if (GlobalMemoryStatusEx(&ms)) { m.va_total = ms.ullTotalVirtual / MB; m.va_used = (ms.ullTotalVirtual - ms.ullAvailVirtual) / MB; }
	if (g.adapter)
	{
		DXGI_QUERY_VIDEO_MEMORY_INFO li{}, ni{};
		if (SUCCEEDED(g.adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &li))) { m.vram = li.CurrentUsage / MB; m.vram_budget = li.Budget / MB; }
		if (SUCCEEDED(g.adapter->QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &ni))) { m.sys = ni.CurrentUsage / MB; m.sys_budget = ni.Budget / MB; }
	}
	return m;
}

static std::mutex g_ui_m;
static mem_now g_ui_mem{};
static std::string g_ui_live;
static double g_last_tick = 0, g_last_line = 0, g_prev_sys = -1;

static void mem_tick()
{
	double t = now_s();
	if (t - g_last_tick < 1.0) return;
	g_last_tick = t;
	const double MB = 1024.0 * 1024.0;
	mem_now m = mem_read();
	uint64_t made_b, freed_b; uint32_t made_n, freed_n;
	std::vector<res_rec> made;
	std::string live;
	{
		std::lock_guard<std::mutex> lock(g_res_m);
		made_b = g_made_b; freed_b = g_freed_b; made_n = g_made_n; freed_n = g_freed_n;
		g_made_b = g_freed_b = 0; g_made_n = g_freed_n = 0;
		made.swap(g_made_recent);
		for (int c = 0; c < C_N; ++c) live += strf("%s%s %llu (%.0f MB)", c ? ", " : "", C_NAMES[c], static_cast<unsigned long long>(g_live_n[c]), g_live_b[c] / MB);
	}
	double sys_grow = g_prev_sys < 0 ? 0 : m.sys - g_prev_sys;
	g_prev_sys = m.sys;
	{
		std::lock_guard<std::mutex> lock(g_ui_m);
		g_ui_mem = m; g_ui_live = live;
	}
	bool burst = made_b >= static_cast<uint64_t>(cfg.burst_mb) * 1024 * 1024;
	bool spill = sys_grow >= cfg.spill_mb;
	if (!burst && !spill && t - g_last_line < cfg.log_interval) return;
	g_last_line = t;
	logf("[mem] frame %llu | RAM %.0f MB (private %.0f) | address space %.0f of %.0f MB | video memory %.0f of %.0f MB | in system RAM %.0f MB (%+.0f) | live: %s | last second: made %u (%.0f MB), freed %u (%.0f MB)",
		static_cast<unsigned long long>(g_frame), m.ws, m.priv, m.va_used, m.va_total, m.vram, m.vram_budget, m.sys, sys_grow, live.c_str(), made_n, made_b / MB, freed_n, freed_b / MB);
	if (m.va_total > 0 && m.va_used > 0.85 * m.va_total) logs("[mem] Address space nearly full: the game is close to running out of memory.");
	if (!burst && !spill) return;
	logf("[mem] %s%s%s. What the game made in that second, largest first:", burst ? "BURST" : "", burst && spill ? " and " : "", spill ? "SPILL into system RAM" : "");
	std::map<std::string, std::pair<uint32_t, uint64_t>> groups;
	for (const res_rec &r : made) { auto &e = groups[res_str(r.d)]; ++e.first; e.second += r.bytes; }
	std::vector<std::pair<std::string, std::pair<uint32_t, uint64_t>>> v(groups.begin(), groups.end());
	std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) { return a.second.second > b.second.second; });
	for (size_t i = 0; i < v.size() && i < 24; ++i)
		logf("[mem]   %5u x %-48s %8.1f MB", v[i].second.first, v[i].first.c_str(), v[i].second.second / MB);
}

// ---- frame capture ----------------------------------------------------------------------------------------
static std::shared_mutex g_ps_m;
static std::unordered_map<uint64_t, uint32_t> g_ps;   // pixel shader -> CRC32 of its code

static void on_init_pipeline(device *dev, pipeline_layout, uint32_t n, const pipeline_subobject *subs, pipeline p)
{
	if (dev->get_api() != device_api::d3d11) return;
	for (uint32_t i = 0; i < n; ++i)
		if (subs[i].type == pipeline_subobject_type::pixel_shader && subs[i].data)
		{
			const auto *sd = static_cast<const shader_desc *>(subs[i].data);
			uint32_t crc = sd->code && sd->code_size ? crc32_of(sd->code, sd->code_size) : 0;
			std::unique_lock<std::shared_mutex> lock(g_ps_m);
			g_ps[p.handle] = crc;
		}
}
static void on_destroy_pipeline(device *dev, pipeline p)
{
	if (dev->get_api() != device_api::d3d11) return;
	std::unique_lock<std::shared_mutex> lock(g_ps_m);
	g_ps.erase(p.handle);
}
static uint32_t ps_crc(uint64_t p)
{
	std::shared_lock<std::shared_mutex> lock(g_ps_m);
	auto it = g_ps.find(p);
	return it == g_ps.end() ? 0 : it->second;
}

struct __declspec(uuid("8b4f3c6e-2d71-4a8e-9f0c-5e1d7a3b9c42")) cl_state
{
	uint64_t rtv0 = 0, dsv = 0, ps = 0;
	uint32_t n_rtv = 0;
	uint64_t srv[16] = {};
};
static cl_state *st(command_list *cl)
{
	cl_state *s = cl->get_private_data<cl_state>();
	return s ? s : cl->create_private_data<cl_state>();
}
static void on_init_cl(command_list *cl) { if (cl->get_device()->get_api() == device_api::d3d11) cl->create_private_data<cl_state>(); }
static void on_destroy_cl(command_list *cl) { if (cl->get_private_data<cl_state>()) cl->destroy_private_data<cl_state>(); }

static void on_bind_rts(command_list *cl, uint32_t count, const resource_view *rtvs, resource_view dsv)
{
	if (cl->get_device() != g.dev) return;
	cl_state *s = st(cl);
	s->n_rtv = count; s->rtv0 = count ? rtvs[0].handle : 0; s->dsv = dsv.handle;
}
static void on_bind_pipeline(command_list *cl, pipeline_stage stages, pipeline p)
{
	if (cl->get_device() != g.dev) return;
	if ((stages & pipeline_stage::pixel_shader) != 0) st(cl)->ps = p.handle;
}
static void on_push_descriptors(command_list *cl, shader_stage stages, pipeline_layout, uint32_t, const descriptor_table_update &u)
{
	if (cl->get_device() != g.dev || (stages & shader_stage::pixel) == 0 || u.type != descriptor_type::shader_resource_view) return;
	cl_state *s = st(cl);
	const auto *views = static_cast<const resource_view *>(u.descriptors);
	for (uint32_t i = 0; i < u.count; ++i)
		if (u.binding + i < 16) s->srv[u.binding + i] = views[i].handle;
}

static std::atomic<int> g_trace_left{ 0 };
static std::atomic<bool> g_trace_pending{ false };
static int g_trace_no = 0;
static std::mutex g_tr_m;
static std::vector<std::string> g_tr_lines;
struct tr_key { command_list *cl; uint64_t rtv0, dsv, ps; uint32_t n_rtv; uint64_t srv[16]; bool operator==(const tr_key &o) const { return memcmp(this, &o, sizeof(*this)) == 0; } };
static tr_key g_tr_last{};
static uint32_t g_tr_draws = 0, g_tr_total = 0;
static std::map<uint32_t, std::string> g_candidates;   // tonemap candidates: pixel shader CRC -> what it reads and writes

static bool hdr_source(format f)
{
	format t = format_to_typeless(f);
	return t == format::r16g16b16a16_typeless || t == format::r11g11b10_float || t == format::r32g32b32a32_typeless;
}
static bool sdr_target(format f)
{
	format t = format_to_typeless(f);
	return t == format::r8g8b8a8_typeless || t == format::b8g8r8a8_typeless || t == format::b8g8r8x8_typeless || t == format::r10g10b10a2_typeless;
}

static void tr_flush()   // under g_tr_m
{
	if (g_tr_draws == 0) return;
	const tr_key &k = g_tr_last;
	resource_desc rt{}, ds{};
	bool has_rt = k.rtv0 && view_desc(k.rtv0, rt), has_ds = k.dsv && view_desc(k.dsv, ds);
	uint32_t crc = ps_crc(k.ps);
	auto *ctx = reinterpret_cast<ID3D11DeviceContext *>(static_cast<uintptr_t>(k.cl->get_native()));
	std::string line = strf("%s RT %s", ctx->GetType() == D3D11_DEVICE_CONTEXT_IMMEDIATE ? "imm" : "def", has_rt ?strf("%ux%u %s", rt.texture.width, rt.texture.height, fmt_name(rt.texture.format).c_str()).c_str() : "-");
	if (k.n_rtv > 1) line += strf(" (+%u)", k.n_rtv - 1);
	line += has_ds ? strf(" | DS %ux%u", ds.texture.width, ds.texture.height) : " | no DS";
	line += strf(" | PS %08x | in:", crc);
	bool reads_hdr = false;
	for (uint32_t i = 0; i < 16; ++i)
	{
		if (!k.srv[i]) continue;
		resource_desc d{};
		if (!view_desc(k.srv[i], d)) { line += strf(" t%u ?", i); continue; }
		if (d.type == resource_type::buffer) { line += strf(" t%u buffer", i); continue; }
		line += strf(" t%u %ux%u %s", i, d.texture.width, d.texture.height, fmt_name(d.texture.format).c_str());
		if (hdr_source(d.texture.format) && d.texture.width * 2 >= g_hdr.w) reads_hdr = true;
	}
	line += strf(" | %u draws", g_tr_draws);
	if (has_rt && reads_hdr && sdr_target(rt.texture.format) && rt.texture.width * 2 >= g_hdr.w && crc != 0)
	{
		line += "   <-- TONEMAP CANDIDATE";
		g_candidates[crc] = line;
	}
	g_tr_lines.push_back(std::move(line));
	g_tr_draws = 0;
}
static void tr_draw(command_list *cl)
{
	if (g_trace_left.load(std::memory_order_relaxed) <= 0 || cl->get_device() != g.dev) return;
	cl_state *s = st(cl);
	tr_key k{}; k.cl = cl; k.rtv0 = s->rtv0; k.dsv = s->dsv; k.ps = s->ps; k.n_rtv = s->n_rtv; memcpy(k.srv, s->srv, sizeof(k.srv));
	std::lock_guard<std::mutex> lock(g_tr_m);
	++g_tr_total;
	if (g_tr_draws && k == g_tr_last) { ++g_tr_draws; return; }
	tr_flush();
	g_tr_last = k; g_tr_draws = 1;
}
static bool on_draw(command_list *cl, uint32_t, uint32_t, uint32_t, uint32_t) { tr_draw(cl); return false; }
static bool on_draw_indexed(command_list *cl, uint32_t, uint32_t, uint32_t, int32_t, uint32_t) { tr_draw(cl); return false; }
static bool on_indirect(command_list *cl, indirect_command type, resource, uint64_t, uint32_t, uint32_t)
{
	if (type == indirect_command::draw || type == indirect_command::draw_indexed) tr_draw(cl);
	return false;
}

static void trace_frame_end()
{
	if (g_trace_pending.exchange(false))
	{
		std::lock_guard<std::mutex> lock(g_tr_m);
		g_tr_lines.clear(); g_tr_draws = 0; g_tr_total = 0;
		g_trace_left = cfg.trace_frames;
		logf("[capture] Capturing %d frame(s) from frame %llu.", cfg.trace_frames, static_cast<unsigned long long>(g_frame));
		return;
	}
	if (g_trace_left <= 0) return;
	std::vector<std::string> lines;
	uint32_t total;
	{
		std::lock_guard<std::mutex> lock(g_tr_m);
		tr_flush();
		lines.swap(g_tr_lines);
		total = g_tr_total; g_tr_total = 0;
	}
	++g_trace_no;
	std::wstring path = g_dir + L"claudetracingdx11_frame_" + std::to_wstring(g_trace_no) + L".txt";
	if (FILE *f = _wfsopen(path.c_str(), L"w", _SH_DENYWR))
	{
		fprintf(f, "Frame %llu, %u draws in %zu runs (a run: draws with the same targets, inputs and pixel shader).\n", static_cast<unsigned long long>(g_frame), total, lines.size());
		fprintf(f, "Back buffer %ux%u %s. PS = CRC32 of the pixel shader's code.\n\n", g_hdr.w, g_hdr.h, fmt_name(g_hdr.fmt).c_str());
		for (size_t i = 0; i < lines.size(); ++i) fprintf(f, "%4zu %s\n", i, lines[i].c_str());
		fclose(f);
	}
	logf("[capture] Frame %d: %u draws in %zu runs, written to claudetracingdx11_frame_%d.txt.", g_trace_no, total, lines.size(), g_trace_no);
	if (--g_trace_left == 0)
	{
		std::lock_guard<std::mutex> lock(g_tr_m);
		if (g_candidates.empty()) logs("[capture] No tonemap candidate (a pass that reads a float picture and writes an 8- or 10-bit one at screen size).");
		for (auto &c : g_candidates) logf("[capture] Tonemap candidate PS %08x: %s", c.first, c.second.c_str());
	}
}

// ---- frame ------------------------------------------------------------------------------------------------
static void on_present(command_queue *q, swapchain *sc, const rect *, const rect *, uint32_t, const rect *)
{
	if (sc->get_device() != g.dev) return;
	++g_frame;
	trace_frame_end();
	hdr_encode(q, sc);
	mem_tick();
}

static void on_reshade_present(effect_runtime *rt)
{
	if (rt->is_key_pressed(cfg.key_trace) && g_trace_left <= 0) g_trace_pending = true;
}

static void on_init_device(device *dev) { gpu_setup(dev); }
static void on_destroy_device(device *dev) { if (dev == g.dev) gpu_release(); }

// ---- window -----------------------------------------------------------------------------------------------
static const game_profile *g_profile = &g_generic;
static uint32_t g_tonemap_override = 0;
static bool g_laa = false;

static void draw_window(effect_runtime *)
{
	ImGui::Text("Claude Tracing %s for DX11 (%s), profile: %s", VERSION, ARCH, g_profile->name);
	ImGui::TextWrapped("%s", g_profile->notes);
	if (!g.dev) { ImGui::TextWrapped("No DX11 device: this game runs on another API, or its DX11 renderer isn't in use (Far Cry 3: start farcry3_d3d11.exe)."); return; }
	ImGui::Text("GPU: %s", g.gpu_name.c_str());
	{
		std::lock_guard<std::mutex> lock(g_hdr_m);
		ImGui::TextWrapped("HDR: %s", g_hdr.status.c_str());
		if (g_hdr.blits || g_hdr.deferred_skips) ImGui::Text("Copies into the back buffer drawn: %u, missed (deferred): %u", g_hdr.blits, g_hdr.deferred_skips);
	}
	mem_now m; std::string live;
	{ std::lock_guard<std::mutex> lock(g_ui_m); m = g_ui_mem; live = g_ui_live; }
	ImGui::Text("RAM %.0f MB   address space %.0f of %.0f MB%s", m.ws, m.va_used, m.va_total, sizeof(void *) == 4 && !g_laa ? " (exe not large address aware)" : "");
	ImGui::Text("Video memory %.0f of %.0f MB   in system RAM %.0f MB", m.vram, m.vram_budget, m.sys);
	ImGui::TextWrapped("Live: %s", live.c_str());
	uint32_t tm = g_tonemap_override ? g_tonemap_override : g_profile->tonemap_ps;
	ImGui::Text("Tonemap pass: %s", tm ? strf("PS %08x", tm).c_str() : "not known yet");
	{
		std::lock_guard<std::mutex> lock(g_tr_m);
		for (auto &c : g_candidates) ImGui::BulletText("Candidate PS %08x", c.first);
	}
	if (ImGui::Button(g_trace_left > 0 ? "Capturing..." : "Capture frame")) if (g_trace_left <= 0) g_trace_pending = true;
	ImGui::SameLine();
	if (ImGui::Button("Reset all settings")) settings_reset();
	if (g_needs_restart) ImGui::TextColored(ImVec4(1, 0.8f, 0.3f, 1), "Some changes take effect at the next start of the game.");
	ImGui::Separator();
	settings_draw();
}

// ---- start ------------------------------------------------------------------------------------------------
static bool exe_laa()
{
	auto *base = reinterpret_cast<const uint8_t *>(GetModuleHandleW(nullptr));
	auto *dos = reinterpret_cast<const IMAGE_DOS_HEADER *>(base);
	auto *nt = reinterpret_cast<const IMAGE_NT_HEADERS *>(base + dos->e_lfanew);
	return (nt->FileHeader.Characteristics & IMAGE_FILE_LARGE_ADDRESS_AWARE) != 0;
}

BOOL APIENTRY DllMain(HMODULE module, DWORD reason, LPVOID)
{
	using reshade::addon_event;
	if (reason == DLL_PROCESS_ATTACH)
	{
		if (!reshade::register_addon(module)) return FALSE;
		wchar_t path[MAX_PATH] = {};
		GetModuleFileNameW(module, path, MAX_PATH);
		g_dir = path; g_dir.resize(g_dir.find_last_of(L"\\/") + 1);
		GetModuleFileNameW(nullptr, path, MAX_PATH);
		std::wstring exe = path; exe = exe.substr(exe.find_last_of(L"\\/") + 1);
		for (wchar_t &c : exe) c = towlower(c);
		g_profile = &profile_for(exe.c_str());
		cfg_default.paper_white = cfg.paper_white = g_profile->paper_white;
		cfg_default.game_gamma = cfg.game_gamma = g_profile->game_gamma;
		settings_load();
		char hex[32] = {};
		size_t n = sizeof(hex);
		if (reshade::get_config_value(nullptr, CFG, "TonemapShader", hex, &n)) g_tonemap_override = strtoul(hex, nullptr, 16);
		g_laa = exe_laa();
		g_log = _wfsopen((g_dir + L"claudetracingdx11.log").c_str(), L"w", _SH_DENYWR);
		char exe8[MAX_PATH] = {}; WideCharToMultiByte(CP_UTF8, 0, exe.c_str(), -1, exe8, sizeof(exe8), nullptr, nullptr);
		logf("Claude Tracing %s for DX11 (%s). Game: %s, profile: %s. Large address aware: %s.", VERSION, ARCH, exe8, g_profile->name, g_laa ? "yes" : "no");
		logf("Settings: HDR %d (signal %d, peak %.0f, paper white %.0f, curve %d), log every %.0f s, burst %d MB, spill %d MB.",
			cfg.hdr_on, cfg.hdr_format, cfg.peak_nits, cfg.paper_white, cfg.game_gamma, cfg.log_interval, cfg.burst_mb, cfg.spill_mb);

		reshade::register_event<addon_event::init_device>(on_init_device);
		reshade::register_event<addon_event::destroy_device>(on_destroy_device);
		reshade::register_event<addon_event::create_swapchain>(on_create_swapchain);
		reshade::register_event<addon_event::init_swapchain>(on_init_swapchain);
		reshade::register_event<addon_event::destroy_swapchain>(on_destroy_swapchain);
		reshade::register_event<addon_event::present>(on_present);
		reshade::register_event<addon_event::reshade_present>(on_reshade_present);
		reshade::register_event<addon_event::init_resource>(on_init_resource);
		reshade::register_event<addon_event::destroy_resource>(on_destroy_resource);
		reshade::register_event<addon_event::create_resource_view>(on_create_view);
		reshade::register_event<addon_event::init_resource_view>(on_init_view);
		reshade::register_event<addon_event::destroy_resource_view>(on_destroy_view);
		reshade::register_event<addon_event::init_pipeline>(on_init_pipeline);
		reshade::register_event<addon_event::destroy_pipeline>(on_destroy_pipeline);
		reshade::register_event<addon_event::init_command_list>(on_init_cl);
		reshade::register_event<addon_event::destroy_command_list>(on_destroy_cl);
		reshade::register_event<addon_event::bind_render_targets_and_depth_stencil>(on_bind_rts);
		reshade::register_event<addon_event::bind_pipeline>(on_bind_pipeline);
		reshade::register_event<addon_event::push_descriptors>(on_push_descriptors);
		reshade::register_event<addon_event::draw>(on_draw);
		reshade::register_event<addon_event::draw_indexed>(on_draw_indexed);
		reshade::register_event<addon_event::draw_or_dispatch_indirect>(on_indirect);
		reshade::register_event<addon_event::copy_resource>(on_copy_resource);
		reshade::register_event<addon_event::copy_texture_region>(on_copy_region);
		reshade::register_event<addon_event::resolve_texture_region>(on_resolve);
		reshade::register_overlay("Claude Tracing", draw_window);
	}
	else if (reason == DLL_PROCESS_DETACH)
	{
		reshade::unregister_addon(module);
		std::lock_guard<std::mutex> lock(g_log_m);
		if (g_log) { fclose(g_log); g_log = nullptr; }
	}
	return TRUE;
}
