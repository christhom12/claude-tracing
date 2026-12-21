// AMD FSR upscaling (FSR 4 / FSR 3.1) through the FidelityFX API. AMD's signed DLLs are loaded from
// <game bin>\fc6_rtgi_ffx\ only when FSR is chosen. The API lists the versions this GPU and driver can run;
// the newest one that starts is used (FSR 4 needs a Radeon GPU that supports it, FSR 3.1 runs on any).
#pragma once
#include "ffx_api.h"
#include "dx12/ffx_api_dx12.h"
#include "ffx_upscale.h"

struct fsr_frame
{
	ID3D12Resource *color, *depth, *mv, *out, *reactive;   // out in the UAV state, the rest readable (SRV); reactive may be null
	UINT w, h, ow, oh;
	float jitter[2], dt_ms, near_z, fov_y; bool reset;
};

struct fsr_runner
{
	HMODULE loader = nullptr, upscaler = nullptr;
	PfnFfxCreateContext create_ctx = nullptr; PfnFfxDestroyContext destroy_ctx = nullptr; PfnFfxQuery query = nullptr; PfnFfxDispatch dispatch = nullptr;
	ffxContext ctx = nullptr;
	char version[64] = "";
	std::string listed;                         // every version offered, for the log
	uint32_t err = 0;
	const char *error = "";

	bool load(const std::wstring &folder)
	{
		if (dispatch) return true;
		// the upscaler first, by full path: AMD's loader then finds it already loaded under its name
		upscaler = LoadLibraryExW((folder + L"\\amd_fidelityfx_upscaler_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
		loader = upscaler ? LoadLibraryExW((folder + L"\\amd_fidelityfx_loader_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH) : nullptr;
		if (!loader) { err = GetLastError(); error = "FSR's DLLs could not be loaded from fc6_rtgi_ffx"; return false; }
		create_ctx = reinterpret_cast<PfnFfxCreateContext>(reinterpret_cast<void *>(GetProcAddress(loader, "ffxCreateContext")));
		destroy_ctx = reinterpret_cast<PfnFfxDestroyContext>(reinterpret_cast<void *>(GetProcAddress(loader, "ffxDestroyContext")));
		query = reinterpret_cast<PfnFfxQuery>(reinterpret_cast<void *>(GetProcAddress(loader, "ffxQuery")));
		dispatch = reinterpret_cast<PfnFfxDispatch>(reinterpret_cast<void *>(GetProcAddress(loader, "ffxDispatch")));
		if (!create_ctx || !destroy_ctx || !query || !dispatch) { dispatch = nullptr; error = "FSR's loader has no FidelityFX API"; return false; }
		return true;
	}

	// only3: skip FSR 4
	bool create(ID3D12Device *dev, UINT w, UINT h, UINT ow, UINT oh, bool only3)
	{
		uint64_t ids[16] = {}, n = 16; const char *names[16] = {};
		ffxQueryDescGetVersions q = {}; q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
		q.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; q.device = dev; q.outputCount = &n; q.versionIds = ids; q.versionNames = names;
		err = query(nullptr, &q.header);
		if (err != FFX_API_RETURN_OK || n == 0) { error = "FSR lists no version for this GPU"; return false; }
		n = std::min<uint64_t>(n, 16);
		listed.clear();
		std::vector<std::pair<std::string, uint64_t>> v;
		for (uint64_t i = 0; i < n; ++i)
		{
			const std::string name = names[i] ? names[i] : "?";
			listed += (i ? ", " : "") + name;
			v.push_back({ name, ids[i] });
		}
		const auto num = [](const std::string &s) { int a = 0, b = 0, c = 0; sscanf_s(s.c_str(), "%d.%d.%d", &a, &b, &c); return a * 1000000 + b * 1000 + c; };
		std::stable_sort(v.begin(), v.end(), [&](const auto &a, const auto &b) { return num(a.first) > num(b.first); });
		for (const auto &e : v)
		{
			const int major = num(e.first) / 1000000;
			if (major < 3 || (only3 && major > 3)) continue;
			ffxCreateBackendDX12Desc be = {}; be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; be.device = dev;
			ffxOverrideVersion ov = {}; ov.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION; ov.versionId = e.second; ov.header.pNext = &be.header;
			ffxCreateContextDescUpscale c = {}; c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_UPSCALE; c.header.pNext = &ov.header;
			c.flags = FFX_UPSCALE_ENABLE_HIGH_DYNAMIC_RANGE | FFX_UPSCALE_ENABLE_DEPTH_INVERTED | FFX_UPSCALE_ENABLE_DEPTH_INFINITE | FFX_UPSCALE_ENABLE_AUTO_EXPOSURE;
			c.maxRenderSize = { w, h }; c.maxUpscaleSize = { ow, oh };
			err = create_ctx(&ctx, &c.header, nullptr);
			if (err == FFX_API_RETURN_OK && ctx) { strncpy_s(version, e.first.c_str(), _TRUNCATE); return true; }
			ctx = nullptr;
		}
		error = "no FSR version could be started";
		return false;
	}

	bool run(ID3D12GraphicsCommandList *l, const fsr_frame &f)
	{
		ffxDispatchDescUpscale d = {}; d.header.type = FFX_API_DISPATCH_DESC_TYPE_UPSCALE;
		d.commandList = l;
		const uint32_t rd = FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ;
		d.color = ffxApiGetResourceDX12(f.color, rd); d.depth = ffxApiGetResourceDX12(f.depth, rd); d.motionVectors = ffxApiGetResourceDX12(f.mv, rd);
		if (f.reactive) d.reactive = ffxApiGetResourceDX12(f.reactive, rd);
		d.output = ffxApiGetResourceDX12(f.out, FFX_API_RESOURCE_STATE_UNORDERED_ACCESS);
		d.jitterOffset = { f.jitter[0], f.jitter[1] };
		d.motionVectorScale = { 1.0f, 1.0f };   // already in render pixels
		d.renderSize = { f.w, f.h }; d.upscaleSize = { f.ow, f.oh };
		d.frameTimeDelta = f.dt_ms; d.preExposure = 1.0f; d.reset = f.reset;
		// reversed depth with an infinite far plane: FSR wants the planes swapped
		d.cameraNear = FLT_MAX; d.cameraFar = f.near_z; d.cameraFovAngleVertical = f.fov_y; d.viewSpaceToMetersFactor = 1.0f;
		err = dispatch(&ctx, &d.header);
		return err == FFX_API_RETURN_OK;
	}
	void destroy(ffxContext c) { if (c && destroy_ctx) destroy_ctx(&c, nullptr); }
};
