// AMD FSR Ray Regeneration (the FidelityFX API's denoiser, third_party/ffx): the GI and the ambient occlusion in one go,
// with DLSS or FSR behind it. Runs on Radeon RX 9000 and newer; the API lists no version on anything else, and RELAX takes
// over then. The DLL is loaded from <game bin>\fc6_rtgi_ffx\ only when it is chosen (or picked for a Radeon).
#pragma once
#include "ffx_denoiser.h"
#include "p1_rreg_prep_cs.h"

struct rreg_frame
{
	ID3D12Resource *depth, *normal, *mv, *albedo;   // readable (SRV)
	ID3D12Resource *entmv, *gi, *ao;                // UAV state; gi / ao null = that signal isn't there
	const float *inv_proj, *inv_view, *prev_inv_view;   // row-major, column vectors
	float w2v[16], v2c[16], prev_w2v[16];           // v2c without jitter
	float pos[3], prev_pos[3], jitter[2]; bool reset;
};

struct rreg_runner
{
	static constexpr D3D12_RESOURCE_STATES SR = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, UA = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
	static constexpr UINT RING = 4, SET = 9;
	ID3D12Device *dev = nullptr; ffxContext ctx = nullptr;
	ID3D12RootSignature *rs = nullptr; ID3D12PipelineState *pso = nullptr; ID3D12DescriptorHeap *heap = nullptr;
	ID3D12Resource *lin = nullptr, *mv3 = nullptr, *nrm = nullptr, *alb = nullptr, *out_gi = nullptr, *out_ao = nullptr;   // rest in the UAV state
	UINT w = 0, h = 0, inc = 0, signals = 0, index = 0; uint32_t err = 0; const char *error = ""; char version[64] = "";

	// The version this GPU and driver can run; false = none.
	static bool offered(fsr_runner &f, const std::wstring &folder, ID3D12Device *dev, char *name, size_t n, uint64_t *id = nullptr)
	{
		if (!f.load(folder)) return false;
		static const HMODULE dll = LoadLibraryExW((folder + L"\\amd_fidelityfx_denoiser_dx12.dll").c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
		if (!dll) return false;
		uint64_t ids[8] = {}, c = 8; const char *names[8] = {};
		ffxQueryDescGetVersions q = {}; q.header.type = FFX_API_QUERY_DESC_TYPE_GET_VERSIONS;
		q.createDescType = FFX_API_CREATE_CONTEXT_DESC_TYPE_DENOISER; q.device = dev; q.outputCount = &c; q.versionIds = ids; q.versionNames = names;
		if (f.query(nullptr, &q.header) != FFX_API_RETURN_OK || c == 0) return false;
		strncpy_s(name, n, names[0] ? names[0] : "?", _TRUNCATE);
		if (id) *id = ids[0];
		return true;
	}
	bool fail(const char *why) { error = why; return false; }
	bool passes(ID3D12Device *device, UINT width, UINT height)   // everything but AMD's part
	{
		dev = device; w = width; h = height;
		D3D12_DESCRIPTOR_RANGE rg[2] = {};
		rg[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg[0].NumDescriptors = 4;
		rg[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; rg[1].NumDescriptors = 5; rg[1].OffsetInDescriptorsFromTableStart = 4;
		D3D12_ROOT_PARAMETER rp[2] = {};
		rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 26;
		rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 2; rp[1].DescriptorTable.pDescriptorRanges = rg;
		D3D12_ROOT_SIGNATURE_DESC rd = {}; rd.NumParameters = 2; rd.pParameters = rp;
		ID3DBlob *b = nullptr, *e = nullptr;
		if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e))) { if (e) e->Release(); return fail("root signature"); }
		const HRESULT hr = dev->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), IID_PPV_ARGS(&rs)); b->Release();
		if (FAILED(hr)) return fail("root signature");
		D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = rs; pd.CS = { g_cs_rreg_prep, sizeof(g_cs_rreg_prep) };
		if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso)))) return fail("pipeline");
		D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; hd.NumDescriptors = RING * SET;
		if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)))) return fail("descriptor heap");
		inc = dev->GetDescriptorHandleIncrementSize(hd.Type);
		const std::pair<ID3D12Resource **, DXGI_FORMAT> t[] = { { &lin, DXGI_FORMAT_R32_FLOAT }, { &mv3, DXGI_FORMAT_R16G16B16A16_FLOAT }, { &nrm, DXGI_FORMAT_R16G16B16A16_UNORM },
			{ &alb, DXGI_FORMAT_R8G8B8A8_UNORM }, { &out_gi, DXGI_FORMAT_R16G16B16A16_FLOAT }, { &out_ao, DXGI_FORMAT_R16_FLOAT } };
		for (const auto &x : t)
		{
			D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC d = {};
			d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = w; d.Height = h; d.DepthOrArraySize = 1; d.MipLevels = 1; d.Format = x.second; d.SampleDesc.Count = 1; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
			if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, UA, nullptr, IID_PPV_ARGS(x.first)))) return fail("textures");
		}
		return true;
	}
	// what: FFX_DENOISER_SIGNAL_INDIRECT_DIFFUSE and / or _AMBIENT_OCCLUSION
	bool create(fsr_runner &f, const std::wstring &folder, ID3D12Device *device, UINT width, UINT height, UINT what)
	{
		uint64_t id = 0;
		if (!offered(f, folder, device, version, sizeof(version), &id)) return fail("it needs a Radeon RX 9000 or newer and a current driver");
		if (!passes(device, width, height)) return false;
		ffxCreateBackendDX12Desc be = {}; be.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_BACKEND_DX12; be.device = dev;
		ffxOverrideVersion ov = {}; ov.header.type = FFX_API_DESC_TYPE_OVERRIDE_VERSION; ov.versionId = id; ov.header.pNext = &be.header;
		ffxCreateContextDescDenoiser c = {}; c.header.type = FFX_API_CREATE_CONTEXT_DESC_TYPE_DENOISER; c.header.pNext = &ov.header;
		c.version = FFX_DENOISER_VERSION; c.maxRenderSize = { w, h }; c.signalFlags = what;
		err = f.create_ctx(&ctx, &c.header, nullptr);
		if (err != FFX_API_RETURN_OK || !ctx) { ctx = nullptr; return fail("AMD's library refused to start it"); }
		signals = what;
		return true;
	}
	void prep(ID3D12GraphicsCommandList *l, UINT64 frame, const rreg_frame &f)
	{
		const UINT at = static_cast<UINT>(frame % RING) * SET;
		D3D12_CPU_DESCRIPTOR_HANDLE c = heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += static_cast<SIZE_T>(at) * inc;
		for (ID3D12Resource *r : { f.depth, f.normal, f.mv, f.albedo })
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC s = {}; s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Format = r->GetDesc().Format; s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; s.Texture2D.MipLevels = 1;
			dev->CreateShaderResourceView(r, &s, c); c.ptr += inc;
		}
		for (ID3D12Resource *r : { f.entmv, lin, mv3, nrm, alb })
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {}; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; u.Format = r ? r->GetDesc().Format : DXGI_FORMAT_R16G16B16A16_FLOAT;
			dev->CreateUnorderedAccessView(r, nullptr, &u, c); c.ptr += inc;
		}
		struct { float ip[16], z[4], row[4]; uint32_t w, h; } rc;
		static_assert(sizeof(rc) == 104, "26 root constants");
		memcpy(rc.ip, f.inv_proj, 64); rc.w = w; rc.h = h;
		const float *pv = f.reset ? f.w2v : f.prev_w2v;
		for (int j = 0; j < 4; ++j) { rc.z[j] = 0; for (int i = 0; i < 4; ++i) rc.z[j] += pv[8 + i] * f.inv_view[i * 4 + j]; rc.row[j] = pv[8 + j]; }
		rc.row[3] = f.entmv ? 1.0f : 0.0f;
		ID3D12DescriptorHeap *heaps[] = { heap }; l->SetDescriptorHeaps(1, heaps);
		l->SetComputeRootSignature(rs); l->SetPipelineState(pso); l->SetComputeRoot32BitConstants(0, 26, &rc, 0);
		D3D12_GPU_DESCRIPTOR_HANDLE gh = heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += static_cast<UINT64>(at) * inc;
		l->SetComputeRootDescriptorTable(1, gh);
		l->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
	}
	bool run(fsr_runner &r, ID3D12GraphicsCommandList *l, UINT64 frame, const rreg_frame &f)
	{
		prep(l, frame, f);
		ID3D12Resource *reads[] = { lin, mv3, nrm, alb, f.gi, f.ao };
		const auto move = [&](D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b)
		{
			D3D12_RESOURCE_BARRIER x[7] = {}; UINT n = 0;
			for (auto *t : reads) if (t) { x[n].Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION; x[n++].Transition = { t, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, a, b }; }
			x[n++].Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
			l->ResourceBarrier(n, x);
		};
		move(UA, SR);
		const uint32_t rd = FFX_API_RESOURCE_STATE_PIXEL_COMPUTE_READ, wr = FFX_API_RESOURCE_STATE_UNORDERED_ACCESS;
		ffxDispatchDescDenoiserAmbientOcclusion da = {}; da.header.type = FFX_API_DISPATCH_DESC_TYPE_DENOISER_AMBIENT_OCCLUSION;
		ffxDispatchDescDenoiserIndirectDiffuse dg = {}; dg.header.type = FFX_API_DISPATCH_DESC_TYPE_DENOISER_INDIRECT_DIFFUSE;
		ffxDispatchDescDenoiser d = {}; d.header.type = FFX_API_DISPATCH_DESC_TYPE_DENOISER;
		ffxDispatchDescHeader *tail = &d.header;
		if (f.gi) { dg.signal.input = ffxApiGetResourceDX12(f.gi, rd); dg.signal.output = ffxApiGetResourceDX12(out_gi, wr); tail->pNext = &dg.header; tail = &dg.header; }
		if (f.ao) { da.signal.input = ffxApiGetResourceDX12(f.ao, rd); da.signal.output = ffxApiGetResourceDX12(out_ao, wr); tail->pNext = &da.header; }
		d.commandList = l;
		d.linearDepth = ffxApiGetResourceDX12(lin, rd); d.motionVectors = ffxApiGetResourceDX12(mv3, rd); d.normals = ffxApiGetResourceDX12(nrm, rd); d.diffuseAlbedo = ffxApiGetResourceDX12(alb, rd);
		d.motionVectorScale = { 1, 1, 1 }; d.jitterOffsets = { f.jitter[0], f.jitter[1] };
		d.cameraPositionDelta = { f.prev_pos[0] - f.pos[0], f.prev_pos[1] - f.pos[1], f.prev_pos[2] - f.pos[2] };
		static_assert(sizeof(d.view) == 64, "4x4 floats");
		float m[16];
		for (int i = 0; i < 16; ++i) m[i] = f.w2v[(i % 4) * 4 + i / 4];   // AMD: row vectors
		memcpy(&d.view, m, 64);
		for (int i = 0; i < 16; ++i) m[i] = f.v2c[(i % 4) * 4 + i / 4];
		memcpy(&d.projection, m, 64);
		d.linearDepthBounds = { 0.01f, 50000.0f }; d.renderSize = { w, h }; d.frameIndex = index++;
		d.flags = f.reset ? FFX_DENOISER_DISPATCH_RESET : 0;
		err = r.dispatch(&ctx, &d.header);
		move(SR, UA);
		return err == FFX_API_RETURN_OK;
	}
	template <class Keep, class KeepCtx> void retire(Keep &&keep, KeepCtx &&keep_ctx)
	{
		if (ctx) keep_ctx(ctx);
		for (IUnknown *p : std::initializer_list<IUnknown *>{ lin, mv3, nrm, alb, out_gi, out_ao, heap, pso, rs }) if (p) keep(p);
		*this = rreg_runner();
	}
};
