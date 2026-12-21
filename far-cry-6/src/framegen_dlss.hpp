// DLSS Frame Generation through NVIDIA's Streamline (fc6_rtgi_sl\), see framegen.hpp. NVIDIA requires Reflex with it: it runs only while this does.
#pragma once
#include "sl.h"
#include "sl_consts.h"
#include "sl_dlss_g.h"
#include "sl_reflex.h"
#include "sl_pcl.h"
struct fg_dlss final : fg_backend
{
	HMODULE dll = nullptr; std::wstring folder; ID3D12Device *dev = nullptr; IDXGIFactory2 *proxy = nullptr; bool told_vram = false, started = false, on_now = false, vsync_ok = false; uint32_t made_n = 0; UINT w = 0, h = 0; uint64_t last = 0; sl::FrameToken *tok[4] = {}; uint64_t tok_id[4] = {}; sl::FrameToken *now = nullptr; sl::DLSSGStatus status = sl::DLSSGStatus::eOk;
	PFun_slInit *init = nullptr; PFun_slSetD3DDevice *set_device = nullptr; PFun_slUpgradeInterface *upgrade = nullptr; PFun_slGetNewFrameToken *new_token = nullptr; PFun_slSetConstants *constants = nullptr; PFun_slSetTagForFrame *tag = nullptr; PFun_slGetFeatureFunction *feature = nullptr; PFun_slIsFeatureSupported *supported = nullptr; PFun_slFreeResources *free_res = nullptr;
	PFun_slDLSSGSetOptions *g_set = nullptr; PFun_slDLSSGGetState *g_state = nullptr; PFun_slReflexSleep *sleep = nullptr; PFun_slReflexSetOptions *reflex = nullptr; PFun_slPCLSetMarker *marker = nullptr;
	const sl::ViewportHandle view{ 0 };
	const char *name() override { return "DLSS"; }
	static void told(sl::LogType t, const char *m) {
#ifdef FG_TEST
		if (getenv("SLLOG") && m) printf("SL %s", m);
#endif
		if (t == sl::LogType::eInfo || !m) return; static std::atomic<int> n{ 0 }; if (n++ < 12) { std::string s = m; while (!s.empty() && (s.back() == '\n' || s.back() == '\r')) s.pop_back(); logf("[fg] Streamline: %.300s", s.c_str()); } }
	bool fail(const char *what, sl::Result r) { char b[128]; snprintf(b, sizeof(b), "Streamline error %d at %s", static_cast<int>(r), what); if (error.empty()) logf("[fg] DLSS: %s.", b); error = b; return false; }
	bool load(const std::wstring &dir) override
	{
		folder = dir + L"fc6_rtgi_sl"; dll = LoadLibraryExW((folder + L"\\sl.interposer.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH); if (!dll) { error = "fc6_rtgi_sl\\sl.interposer.dll is missing"; return false; }
		const auto get = [&](auto &f, const char *n) { f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(reinterpret_cast<void *>(GetProcAddress(dll, n))); return f != nullptr; };
		if (!get(init, "slInit") || !get(set_device, "slSetD3DDevice") || !get(upgrade, "slUpgradeInterface") || !get(new_token, "slGetNewFrameToken") || !get(constants, "slSetConstants") || !get(tag, "slSetTagForFrame") || !get(feature, "slGetFeatureFunction") || !get(supported, "slIsFeatureSupported") || !get(free_res, "slFreeResources")) { error = "sl.interposer.dll isn't the right version"; return false; }
		static const sl::Feature f[] = { sl::kFeatureDLSS_G, sl::kFeatureReflex, sl::kFeaturePCL }; const std::wstring ours = dir + L"fc6_rtgi_ngx"; const wchar_t *paths[] = { folder.c_str(), ours.c_str() };   // (NGX is started once per program, and Streamline starts it: our models have to be known to it too)
		sl::Preferences p; p.logLevel = sl::LogLevel::eDefault; p.logMessageCallback = told; p.pathsToPlugins = paths; p.numPathsToPlugins = 2; p.featuresToLoad = f; p.numFeaturesToLoad = 3; p.engine = sl::EngineType::eCustom; p.engineVersion = "1.0"; p.projectId = "6f0c1f0e-5d0b-4a57-9c0e-3c6f6c7274a1"; p.renderAPI = sl::RenderAPI::eD3D12;
		p.flags = sl::PreferenceFlags::eDisableCLStateTracking | sl::PreferenceFlags::eUseManualHooking | sl::PreferenceFlags::eUseFrameBasedResourceTagging;   // nothing is downloaded
		const auto r = init(p, sl::kSDKVersion); if (r != sl::Result::eOk) return fail("the start", r); return true;
	}
	bool start(ID3D12CommandQueue *q)
	{
		if (started) return true;
		if (FAILED(q->GetDevice(IID_PPV_ARGS(&dev)))) return false;
		LUID id = dev->GetAdapterLuid(); sl::AdapterInfo a; a.deviceLUID = reinterpret_cast<uint8_t *>(&id); a.deviceLUIDSizeInBytes = sizeof(id);
		auto r = supported(sl::kFeatureDLSS_G, a); if (r != sl::Result::eOk) { fail("the check of this card", r); error = r == sl::Result::eErrorOSDisabledHWS ? "Windows' hardware-accelerated GPU scheduling is off" : r == sl::Result::eErrorDriverOutOfDate ? "the NVIDIA driver is too old" : r == sl::Result::eErrorNoSupportedAdapterFound || r == sl::Result::eErrorAdapterNotSupported ? "it needs a GeForce RTX 40 or newer" : error; return false; }
		r = set_device(dev); if (r != sl::Result::eOk) return fail("the device", r);
		const auto get = [&](sl::Feature x, auto &f, const char *n) { void *p = nullptr; const auto e = feature(x, n, p); f = reinterpret_cast<std::remove_reference_t<decltype(f)>>(p); if (e != sl::Result::eOk || !p) { fail(n, e); return false; } return true; };
		if (!get(sl::kFeatureDLSS_G, g_set, "slDLSSGSetOptions") || !get(sl::kFeatureDLSS_G, g_state, "slDLSSGGetState") || !get(sl::kFeatureReflex, sleep, "slReflexSleep") || !get(sl::kFeatureReflex, reflex, "slReflexSetOptions") || !get(sl::kFeaturePCL, marker, "slPCLSetMarker")) return false;
		return started = true;
	}
	HRESULT create(IDXGIFactory2 *f, ID3D12CommandQueue *q, HWND win, const DXGI_SWAP_CHAIN_DESC1 *d, const DXGI_SWAP_CHAIN_FULLSCREEN_DESC *fd, IDXGISwapChain1 **out) override
	{
		if (!start(q)) return E_FAIL;
		void *p = f; f->AddRef(); const auto r = upgrade(&p); if (r != sl::Result::eOk) { f->Release(); fail("the factory", r); return E_FAIL; }
		auto *pf = static_cast<IDXGIFactory2 *>(p); const HRESULT hr = pf->CreateSwapChainForHwnd(q, win, d, fd, nullptr, out); if (proxy) proxy->Release(); proxy = pf; return hr;
	}
	sl::FrameToken *token(uint64_t id)
	{
		const UINT k = id & 3; if (tok_id[k] != id || !tok[k]) { const uint32_t n = static_cast<uint32_t>(id); sl::FrameToken *t = nullptr; if (new_token(t, &n) != sl::Result::eOk) return nullptr; tok[k] = t; tok_id[k] = id; } return tok[k];
	}
	void mark(sl::PCLMarker m, sl::FrameToken *t) { if (marker && t) marker(m, *t); }
	void scene(ID3D12GraphicsCommandList *l, const fg_frame &f, uint64_t id) override
	{
		sl::FrameToken *t = token(id); if (!t || !started) return;
		mark(sl::PCLMarker::eSimulationEnd, t); mark(sl::PCLMarker::eRenderSubmitStart, t);
		sl::Constants c; memcpy(&c.cameraViewToClip, f.view_to_clip, 64); memcpy(&c.clipToCameraView, f.inv_proj, 64); memcpy(&c.clipToPrevClip, f.clip_to_prev, 64); memcpy(&c.prevClipToClip, f.prev_to_clip, 64); for (int i = 0; i < 4; ++i) c.clipToLensClip[i] = sl::float4(i == 0, i == 1, i == 2, i == 3);
		c.jitterOffset = { f.jx, f.jy }; c.mvecScale = { 1.0f / f.w, 1.0f / f.h }; c.cameraPinholeOffset = { 0, 0 }; c.cameraPos = { f.pos[0], f.pos[1], f.pos[2] }; c.cameraUp = { f.up[0], f.up[1], f.up[2] }; c.cameraRight = { f.right[0], f.right[1], f.right[2] }; c.cameraFwd = { f.fwd[0], f.fwd[1], f.fwd[2] };
		c.cameraNear = f.near_z; c.cameraFar = 1e5f; c.cameraFOV = f.fov; c.cameraAspectRatio = static_cast<float>(f.w) / f.h; c.depthInverted = sl::Boolean::eTrue; c.cameraMotionIncluded = sl::Boolean::eTrue; c.motionVectors3D = sl::Boolean::eFalse; c.reset = f.reset ? sl::Boolean::eTrue : sl::Boolean::eFalse;
		auto r = constants(c, *t, view); if (r != sl::Result::eOk) fail("the camera", r);
		// volatile: Streamline copies them, the next frame may already be drawing over them when this one is shown
		sl::Resource d(sl::ResourceType::eTex2d, f.depth, FG_0), m(sl::ResourceType::eTex2d, f.mv, FG_0); const sl::Extent e{ 0, 0, f.w, f.h }; const sl::ResourceTag tags[] = { { &d, sl::kBufferTypeDepth, sl::ResourceLifecycle::eOnlyValidNow, &e }, { &m, sl::kBufferTypeMotionVectors, sl::ResourceLifecycle::eOnlyValidNow, &e } };
		r = tag(*t, view, tags, 2, l); if (r != sl::Result::eOk) fail("the scene", r);
	}
	void mode(bool on)
	{
		sl::DLSSGOptions o; o.mode = on ? sl::DLSSGMode::eOn : sl::DLSSGMode::eOff; made_n = std::clamp<uint32_t>(g_fg_count.load(), 1, std::max(max_made.load(), 1u)); o.numFramesToGenerate = made_n; o.flags = sl::DLSSGFlags::eRetainResourcesWhenOff;
		const auto r = g_set(view, o); short_vram = r == sl::Result::eWarnOutOfVRAM;   // (a warning, 39: frames are still made)
		if (short_vram && !told_vram) { told_vram = true; logf("[fg] DLSS: Streamline says the video memory is full (%u of %u MB); frames are still made.", g_vram_used.load(), g_vram_most.load()); }
		if (r != sl::Result::eOk && !short_vram) fail("its settings", r); if (on_now == on) return; on_now = on;
		sl::ReflexOptions x; x.mode = on ? sl::ReflexMode::eLowLatency : sl::ReflexMode::eOff; reflex(x);
	}
	void present(uint64_t id, ID3D12Resource *nohud, bool on, const DXGI_SWAP_CHAIN_DESC1 &d, bool) override
	{
		now = nullptr; if (!started) return;
		if (on || on_now) mode(on);   // every frame: of two changes within one frame (a resize) Streamline drops the second
		now = token(on ? id : id + 1); if (!on || !now) { now = nullptr; return; }
		sl::Resource n(sl::ResourceType::eTex2d, nohud, FG_0); const sl::Extent e{ 0, 0, d.Width, d.Height }; const sl::ResourceTag t[] = { { nohud ? &n : nullptr, sl::kBufferTypeHUDLessColor, sl::ResourceLifecycle::eValidUntilPresent, &e } };
		const auto r = tag(*now, view, t, 1, nullptr); if (r != sl::Result::eOk) fail("the picture without the HUD", r);
		mark(sl::PCLMarker::eRenderSubmitEnd, now); mark(sl::PCLMarker::ePresentStart, now); last = id;
	}
	void after_present() override
	{
		if (!started || !now) return;
		mark(sl::PCLMarker::ePresentEnd, now); now = nullptr;
		sl::DLSSGState s; const auto gr = g_state(view, s, nullptr);
#ifdef FG_TEST
		if (getenv("SLLOG") && last % 40 == 5) printf("state result %d status %x presented %u max %u\n", (int)gr, (unsigned)s.status, s.numFramesActuallyPresented, s.numFramesToGenerateMax);
#endif
		if (gr == sl::Result::eOk) { if (s.numFramesActuallyPresented > 1) made += s.numFramesActuallyPresented - 1; max_made = std::max(static_cast<uint32_t>(s.numFramesToGenerateMax), 1u); if (s.status != status) { status = s.status; logf("[fg] DLSS: state %x%s.", static_cast<unsigned>(s.status), s.status == sl::DLSSGStatus::eOk ? " (fine)" : ""); } }
		if (sl::FrameToken *t = token(last + 1)) { sleep(*t); mark(sl::PCLMarker::eSimulationStart, t); }
	}
	void stop() override { if (started && on_now) mode(false); }
};
static std::unique_ptr<fg_backend> fg_make_dlss() { return std::unique_ptr<fg_backend>(new fg_dlss); }
