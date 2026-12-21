// Runs one of NVIDIA's RELAX / REBLUR denoisers (NRD, third_party/nrd) on a D3D12 command list: GI or occlusion. NRD only describes
// its passes; the textures, pipelines, descriptors and barriers are made here. Own textures rest in the UAV state
// between frames. Not thread-safe: the caller holds its lock.
#pragma once
#include "NRD.h"
#include "p1_nrd_prep_cs.h"
#include "p1_light_apply_cs.h"

static DXGI_FORMAT nrd_format(nrd::Format f)
{
	using F = nrd::Format;
	switch (f)
	{
	case F::R8_UNORM: return DXGI_FORMAT_R8_UNORM; case F::R8_SNORM: return DXGI_FORMAT_R8_SNORM;
	case F::R8_UINT: return DXGI_FORMAT_R8_UINT; case F::R8_SINT: return DXGI_FORMAT_R8_SINT;
	case F::RG8_UNORM: return DXGI_FORMAT_R8G8_UNORM; case F::RG8_SNORM: return DXGI_FORMAT_R8G8_SNORM;
	case F::RG8_UINT: return DXGI_FORMAT_R8G8_UINT; case F::RG8_SINT: return DXGI_FORMAT_R8G8_SINT;
	case F::RGBA8_UNORM: return DXGI_FORMAT_R8G8B8A8_UNORM; case F::RGBA8_SNORM: return DXGI_FORMAT_R8G8B8A8_SNORM;
	case F::RGBA8_UINT: return DXGI_FORMAT_R8G8B8A8_UINT; case F::RGBA8_SINT: return DXGI_FORMAT_R8G8B8A8_SINT;
	case F::R16_UNORM: return DXGI_FORMAT_R16_UNORM; case F::R16_SNORM: return DXGI_FORMAT_R16_SNORM;
	case F::R16_UINT: return DXGI_FORMAT_R16_UINT; case F::R16_SINT: return DXGI_FORMAT_R16_SINT; case F::R16_SFLOAT: return DXGI_FORMAT_R16_FLOAT;
	case F::RG16_UNORM: return DXGI_FORMAT_R16G16_UNORM; case F::RG16_SNORM: return DXGI_FORMAT_R16G16_SNORM;
	case F::RG16_UINT: return DXGI_FORMAT_R16G16_UINT; case F::RG16_SINT: return DXGI_FORMAT_R16G16_SINT; case F::RG16_SFLOAT: return DXGI_FORMAT_R16G16_FLOAT;
	case F::RGBA16_UNORM: return DXGI_FORMAT_R16G16B16A16_UNORM; case F::RGBA16_SNORM: return DXGI_FORMAT_R16G16B16A16_SNORM;
	case F::RGBA16_UINT: return DXGI_FORMAT_R16G16B16A16_UINT; case F::RGBA16_SINT: return DXGI_FORMAT_R16G16B16A16_SINT; case F::RGBA16_SFLOAT: return DXGI_FORMAT_R16G16B16A16_FLOAT;
	case F::R32_UINT: return DXGI_FORMAT_R32_UINT; case F::R32_SINT: return DXGI_FORMAT_R32_SINT; case F::R32_SFLOAT: return DXGI_FORMAT_R32_FLOAT;
	case F::RG32_UINT: return DXGI_FORMAT_R32G32_UINT; case F::RG32_SINT: return DXGI_FORMAT_R32G32_SINT; case F::RG32_SFLOAT: return DXGI_FORMAT_R32G32_FLOAT;
	case F::RGBA32_UINT: return DXGI_FORMAT_R32G32B32A32_UINT; case F::RGBA32_SINT: return DXGI_FORMAT_R32G32B32A32_SINT; case F::RGBA32_SFLOAT: return DXGI_FORMAT_R32G32B32A32_FLOAT;
	case F::R10_G10_B10_A2_UNORM: return DXGI_FORMAT_R10G10B10A2_UNORM; case F::R10_G10_B10_A2_UINT: return DXGI_FORMAT_R10G10B10A2_UINT;
	case F::R11_G11_B10_UFLOAT: return DXGI_FORMAT_R11G11B10_FLOAT;
	default: return DXGI_FORMAT_UNKNOWN;
	}
}

struct nrd_frame
{
	ID3D12Resource *depth, *normal, *signal, *mv;   // signal (GI, or the occlusion) in the UAV state, the rest readable (SRV)
	const float *inv_proj;                      // as FC6 rendered (jittered), row-major, column vectors
	float w2v[16], v2c[16];                     // same layout, v2c without jitter
	float jitter[2];                            // pixels: where this frame sampled inside the pixel
	float dt_ms; bool reset;
	float hit_a, hit_b;                         // hit distance scale A + |z| B: the occlusion radius (0 = REBLUR's defaults)
};

struct nrd_runner
{
	static constexpr UINT RING = 4, MAX_DISPATCH = 64;
	static constexpr D3D12_RESOURCE_STATES SR = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
	struct tex { ID3D12Resource *r = nullptr; D3D12_RESOURCE_STATES s = D3D12_RESOURCE_STATE_UNORDERED_ACCESS; };

	ID3D12Device *dev = nullptr;
	nrd::Instance *inst = nullptr;
	int denoiser = 0;                           // 1 RELAX, 2 REBLUR, 3 REBLUR for ambient occlusion
	UINT w = 0, h = 0, inc = 0, per_set = 0, cb_stride = 0, dispatches = 0;
	std::vector<ID3D12RootSignature *> rs; std::vector<ID3D12PipelineState *> pso;
	std::vector<tex> perm, trans;
	tex viewz, nr, in, out, mv;                 // mv: a copy, REBLUR writes into its motion input
	ID3D12DescriptorHeap *heap = nullptr;
	ID3D12Resource *cb = nullptr; uint8_t *cb_ptr = nullptr;
	ID3D12RootSignature *io_rs = nullptr; ID3D12PipelineState *pso_prep = nullptr;
	float pw2v[16] = {}, pv2c[16] = {}, pjit[2] = {}; bool have_prev = false;
	uint32_t frame_index = 0;
	const char *error = "";

	bool fail(const char *why) { error = why; return false; }
	bool texture(tex &t, DXGI_FORMAT f, UINT tw, UINT th)
	{
		if (f == DXGI_FORMAT_UNKNOWN) return false;
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_TEXTURE2D; d.Width = tw; d.Height = th; d.DepthOrArraySize = 1; d.MipLevels = 1;
		d.Format = f; d.SampleDesc.Count = 1; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		t.s = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
		return SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, t.s, nullptr, IID_PPV_ARGS(&t.r)));
	}
	bool root(const D3D12_ROOT_SIGNATURE_DESC &d, ID3D12RootSignature **out_rs)
	{
		ID3DBlob *b = nullptr, *e = nullptr;
		const HRESULT hr = D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e);
		if (e) e->Release();
		if (FAILED(hr)) return false;
		const bool ok = SUCCEEDED(dev->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), IID_PPV_ARGS(out_rs)));
		b->Release();
		return ok;
	}

	bool create(ID3D12Device *device, UINT width, UINT height, int which)
	{
		dev = device; w = width; h = height; denoiser = which;
		const nrd::LibraryDesc *lib = nrd::GetLibraryDesc();
		if (!lib || lib->versionMajor != NRD_VERSION_MAJOR || lib->versionMinor != NRD_VERSION_MINOR) return fail("NRD library version");
		const nrd::DenoiserDesc dd = { 1, which == 3 ? nrd::Denoiser::REBLUR_DIFFUSE_OCCLUSION : which == 2 ? nrd::Denoiser::REBLUR_DIFFUSE : nrd::Denoiser::RELAX_DIFFUSE };
		nrd::InstanceCreationDesc ic = {}; ic.denoisers = &dd; ic.denoisersNum = 1;
		if (nrd::CreateInstance(ic, inst) != nrd::Result::SUCCESS) { inst = nullptr; return fail("NRD CreateInstance"); }
		const nrd::InstanceDesc &id = *nrd::GetInstanceDesc(*inst);
		inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);

		std::vector<D3D12_STATIC_SAMPLER_DESC> sam(id.samplersNum);
		for (uint32_t i = 0; i < id.samplersNum; ++i)
		{
			sam[i] = {};
			sam[i].Filter = id.samplers[i] == nrd::Sampler::NEAREST_CLAMP ? D3D12_FILTER_MIN_MAG_MIP_POINT : D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT;
			sam[i].AddressU = sam[i].AddressV = sam[i].AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP;
			sam[i].MaxLOD = D3D12_FLOAT32_MAX;
			sam[i].ShaderRegister = id.samplersBaseRegisterIndex + i; sam[i].RegisterSpace = id.constantBufferAndSamplersSpaceIndex;
		}
		per_set = 8;
		rs.assign(id.pipelinesNum, nullptr); pso.assign(id.pipelinesNum, nullptr);
		for (uint32_t i = 0; i < id.pipelinesNum; ++i)
		{
			const nrd::PipelineDesc &p = id.pipelines[i];
			std::vector<D3D12_DESCRIPTOR_RANGE> rg(p.resourceRangesNum);
			UINT total = 0;
			for (uint32_t j = 0; j < p.resourceRangesNum; ++j)
			{
				rg[j] = {};
				rg[j].RangeType = p.resourceRanges[j].descriptorType == nrd::DescriptorType::TEXTURE ? D3D12_DESCRIPTOR_RANGE_TYPE_SRV : D3D12_DESCRIPTOR_RANGE_TYPE_UAV;
				rg[j].NumDescriptors = p.resourceRanges[j].descriptorsNum;
				rg[j].BaseShaderRegister = id.resourcesBaseRegisterIndex; rg[j].RegisterSpace = id.resourcesSpaceIndex;
				rg[j].OffsetInDescriptorsFromTableStart = total;
				total += rg[j].NumDescriptors;
			}
			per_set = std::max(per_set, total);
			D3D12_ROOT_PARAMETER rp[2] = {};
			rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_CBV;
			rp[0].Descriptor.ShaderRegister = id.constantBufferRegisterIndex; rp[0].Descriptor.RegisterSpace = id.constantBufferAndSamplersSpaceIndex;
			rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE;
			rp[1].DescriptorTable.NumDescriptorRanges = static_cast<UINT>(rg.size()); rp[1].DescriptorTable.pDescriptorRanges = rg.data();
			D3D12_ROOT_SIGNATURE_DESC rd = {};
			rd.NumParameters = 2; rd.pParameters = rp; rd.NumStaticSamplers = static_cast<UINT>(sam.size()); rd.pStaticSamplers = sam.data();
			if (!root(rd, &rs[i])) return fail("NRD root signature");
			D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = rs[i]; pd.CS = { p.computeShaderDXIL.bytecode, static_cast<SIZE_T>(p.computeShaderDXIL.size) };
			if (!p.computeShaderDXIL.bytecode || FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso[i])))) return fail("NRD pipeline");
		}
		{
			D3D12_DESCRIPTOR_RANGE rg[2] = {};
			rg[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg[0].NumDescriptors = 3;
			rg[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; rg[1].NumDescriptors = 5; rg[1].OffsetInDescriptorsFromTableStart = 3;
			D3D12_ROOT_PARAMETER rp[2] = {};
			rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 24;
			rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 2; rp[1].DescriptorTable.pDescriptorRanges = rg;
			D3D12_ROOT_SIGNATURE_DESC rd = {}; rd.NumParameters = 2; rd.pParameters = rp;
			if (!root(rd, &io_rs)) return fail("root signature");
			D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = io_rs; pd.CS = { g_cs_nrd_prep, sizeof(g_cs_nrd_prep) };
			if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso_prep)))) return fail("prep pipeline");
			per_set = std::max(per_set, 8u);
		}
		const auto pool = [&](std::vector<tex> &v, const nrd::TextureDesc *d, uint32_t n)
		{
			v.assign(n, tex());
			for (uint32_t i = 0; i < n; ++i)
			{
				const UINT f = std::max<UINT>(1, d[i].downsampleFactor);
				if (!texture(v[i], nrd_format(d[i].format), (w + f - 1) / f, (h + f - 1) / f)) return false;
			}
			return true;
		};
		if (!pool(perm, id.permanentPool, id.permanentPoolSize) || !pool(trans, id.transientPool, id.transientPoolSize)) return fail("pool textures");
		const DXGI_FORMAT sf = which == 3 ? DXGI_FORMAT_R16_UNORM : DXGI_FORMAT_R16G16B16A16_FLOAT;
		if (!texture(viewz, DXGI_FORMAT_R32_FLOAT, w, h) || !texture(nr, DXGI_FORMAT_R10G10B10A2_UNORM, w, h) || !texture(mv, DXGI_FORMAT_R16G16_FLOAT, w, h) ||
			!texture(in, sf, w, h) || !texture(out, sf, w, h)) return fail("textures");
		D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE;
		hd.NumDescriptors = RING * (MAX_DISPATCH + 2) * per_set;
		if (FAILED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)))) return fail("descriptor heap");
		cb_stride = (std::max(id.constantBufferMaxDataSize, 1u) + 255) & ~255u;
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_UPLOAD;
		D3D12_RESOURCE_DESC d = {};
		d.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; d.Width = static_cast<UINT64>(cb_stride) * RING * MAX_DISPATCH; d.Height = 1; d.DepthOrArraySize = 1; d.MipLevels = 1;
		d.SampleDesc.Count = 1; d.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		if (FAILED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_GENERIC_READ, nullptr, IID_PPV_ARGS(&cb)))) return fail("constant buffer");
		const D3D12_RANGE none = { 0, 0 };
		if (FAILED(cb->Map(0, &none, reinterpret_cast<void **>(&cb_ptr)))) return fail("constant buffer map");
		return true;
	}

	D3D12_CPU_DESCRIPTOR_HANDLE cpu(UINT slot, UINT set) const { auto a = heap->GetCPUDescriptorHandleForHeapStart(); a.ptr += static_cast<SIZE_T>(slot * (MAX_DISPATCH + 2) + set) * per_set * inc; return a; }
	D3D12_GPU_DESCRIPTOR_HANDLE gpu(UINT slot, UINT set) const { auto a = heap->GetGPUDescriptorHandleForHeapStart(); a.ptr += static_cast<UINT64>(slot * (MAX_DISPATCH + 2) + set) * per_set * inc; return a; }
	void view(ID3D12Resource *r, bool uav, D3D12_CPU_DESCRIPTOR_HANDLE &at) const
	{
		const DXGI_FORMAT f = r ? r->GetDesc().Format : DXGI_FORMAT_R32_FLOAT;
		if (uav)
		{
			D3D12_UNORDERED_ACCESS_VIEW_DESC u = {}; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; u.Format = f;
			dev->CreateUnorderedAccessView(r, nullptr, &u, at);
		}
		else
		{
			D3D12_SHADER_RESOURCE_VIEW_DESC s = {}; s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Format = f;
			s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; s.Texture2D.MipLevels = 1;
			dev->CreateShaderResourceView(r, &s, at);
		}
		at.ptr += inc;
	}
	static void transpose(const float *m, float *o) { for (int i = 0; i < 16; ++i) o[i] = m[(i % 4) * 4 + i / 4]; }

	static nrd::ReblurHitDistanceParameters hit_params(const nrd_frame &f)
	{
		nrd::ReblurHitDistanceParameters p;
		if (f.hit_a > 0) { p.A = f.hit_a; p.B = f.hit_b; p.C = 1.0f; }
		return p;
	}
	void io_pass(ID3D12GraphicsCommandList *l, UINT k, UINT set, const nrd_frame &f, ID3D12PipelineState *p, uint32_t mode,
		std::initializer_list<ID3D12Resource *> srv, std::initializer_list<ID3D12Resource *> uavs)
	{
		D3D12_CPU_DESCRIPTOR_HANDLE c = cpu(k, set);
		for (auto *t : srv) view(t, false, c);
		for (auto *u : uavs) view(u, true, c);
		struct { float ip[16]; uint32_t mode; float range; uint32_t w, h; float hd[4]; } rc;
		static_assert(sizeof(rc) == 96, "24 root constants");
		const nrd::ReblurHitDistanceParameters hp = hit_params(f);
		memcpy(rc.ip, f.inv_proj, 64); rc.mode = mode; rc.range = RANGE; rc.w = w; rc.h = h;
		rc.hd[0] = hp.A; rc.hd[1] = hp.B; rc.hd[2] = hp.C; rc.hd[3] = 0;
		l->SetComputeRootSignature(io_rs); l->SetPipelineState(p);
		l->SetComputeRoot32BitConstants(0, 24, &rc, 0);
		l->SetComputeRootDescriptorTable(1, gpu(k, set));
		l->Dispatch((w + 7) / 8, (h + 7) / 8, 1);
	}
	static constexpr float RANGE = 50000.0f;

	// Denoises f.signal into out.r (UAV state, NRD's packing). Sets its own heap, root signatures and pipelines.
	// false = NRD refused, nothing recorded worth using.
	bool run(ID3D12GraphicsCommandList *l, UINT64 frame, const nrd_frame &f)
	{
		const UINT k = static_cast<UINT>(frame % RING);
		ID3D12DescriptorHeap *heaps[] = { heap };
		l->SetDescriptorHeaps(1, heaps);
		D3D12_RESOURCE_BARRIER uav = {}; uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		l->ResourceBarrier(1, &uav);

		nrd::CommonSettings cs = {};
		transpose(f.v2c, cs.viewToClipMatrix); transpose(f.w2v, cs.worldToViewMatrix);
		const bool cont = have_prev && !f.reset;
		transpose(cont ? pv2c : f.v2c, cs.viewToClipMatrixPrev); transpose(cont ? pw2v : f.w2v, cs.worldToViewMatrixPrev);
		cs.motionVectorScale[0] = 1.0f / w; cs.motionVectorScale[1] = 1.0f / h; cs.motionVectorScale[2] = 0;
		for (int i = 0; i < 2; ++i)
		{
			cs.cameraJitter[i] = std::min(0.5f, std::max(-0.5f, f.jitter[i]));
			cs.cameraJitterPrev[i] = cont ? pjit[i] : cs.cameraJitter[i];
			pjit[i] = cs.cameraJitter[i];
		}
		cs.resourceSize[0] = cs.resourceSizePrev[0] = cs.rectSize[0] = cs.rectSizePrev[0] = static_cast<uint16_t>(w);
		cs.resourceSize[1] = cs.resourceSizePrev[1] = cs.rectSize[1] = cs.rectSizePrev[1] = static_cast<uint16_t>(h);
		cs.timeDeltaBetweenFrames = f.dt_ms; cs.denoisingRange = RANGE;
		cs.frameIndex = frame_index++;
		cs.accumulationMode = cont ? nrd::AccumulationMode::CONTINUE : nrd::AccumulationMode::CLEAR_AND_RESTART;
		memcpy(pw2v, f.w2v, 64); memcpy(pv2c, f.v2c, 64); have_prev = true;
		const nrd::Identifier one = 1;
		const nrd::DispatchDesc *dd = nullptr; uint32_t dn = 0;
		bool ok = nrd::SetCommonSettings(*inst, cs) == nrd::Result::SUCCESS;
		if (!ok) error = "NRD common settings";
		if (ok)
		{
			nrd::RelaxSettings rx = {}; nrd::ReblurSettings rb = {};
			rx.enableAntiFirefly = true; rb.enableAntiFirefly = true; rb.hitDistanceParameters = hit_params(f);
			ok = nrd::SetDenoiserSettings(*inst, one, denoiser != 1 ? static_cast<const void *>(&rb) : &rx) == nrd::Result::SUCCESS &&
				nrd::GetComputeDispatches(*inst, &one, 1, dd, dn) == nrd::Result::SUCCESS && dn != 0 && dn <= MAX_DISPATCH;
			if (!ok) error = "NRD dispatches";
		}
		dispatches = dn;
		if (!ok)
		{
			have_prev = false;
			return false;
		}
		io_pass(l, k, 0, f, pso_prep, static_cast<uint32_t>(denoiser), { f.depth, f.normal, f.mv }, { f.signal, viewz.r, nr.r, in.r, mv.r });

		UINT64 cb_at = 0;
		std::vector<D3D12_RESOURCE_BARRIER> b;
		const auto need = [&](tex &t, D3D12_RESOURCE_STATES s)
		{
			if (t.s == s) return;
			D3D12_RESOURCE_BARRIER x = {}; x.Type = D3D12_RESOURCE_BARRIER_TYPE_TRANSITION;
			x.Transition = { t.r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, t.s, s };
			t.s = s; b.push_back(x);
		};
		for (uint32_t i = 0; i < dn; ++i)
		{
			const nrd::DispatchDesc &d = dd[i];
			b.assign(1, uav);
			D3D12_CPU_DESCRIPTOR_HANDLE c = cpu(k, 2 + i);
			for (uint32_t j = 0; j < d.resourcesNum; ++j)
			{
				const nrd::ResourceDesc &r = d.resources[j];
				tex *t = nullptr;
				switch (r.type)
				{
				case nrd::ResourceType::IN_MV: t = &mv; break;
				case nrd::ResourceType::IN_NORMAL_ROUGHNESS: t = &nr; break;
				case nrd::ResourceType::IN_VIEWZ: t = &viewz; break;
				case nrd::ResourceType::IN_DIFF_HITDIST: case nrd::ResourceType::IN_DIFF_RADIANCE_HITDIST: t = &in; break;
				case nrd::ResourceType::OUT_DIFF_HITDIST: case nrd::ResourceType::OUT_DIFF_RADIANCE_HITDIST: t = &out; break;
				case nrd::ResourceType::TRANSIENT_POOL: t = &trans[r.indexInPool]; break;
				case nrd::ResourceType::PERMANENT_POOL: t = &perm[r.indexInPool]; break;
				default: break;
				}
				const bool u = r.descriptorType == nrd::DescriptorType::STORAGE_TEXTURE;
				if (t) need(*t, u ? D3D12_RESOURCE_STATE_UNORDERED_ACCESS : SR); else error = "NRD asked for an unknown texture";
				view(t ? t->r : nullptr, u, c);
			}
			l->ResourceBarrier(static_cast<UINT>(b.size()), b.data());
			if (i == 0 || !d.constantBufferDataMatchesPreviousDispatch)
			{
				cb_at = static_cast<UINT64>(k * MAX_DISPATCH + i) * cb_stride;
				memcpy(cb_ptr + cb_at, d.constantBufferData, std::min(d.constantBufferDataSize, cb_stride));
			}
			l->SetComputeRootSignature(rs[d.pipelineIndex]); l->SetPipelineState(pso[d.pipelineIndex]);
			l->SetComputeRootConstantBufferView(0, cb->GetGPUVirtualAddress() + cb_at);
			l->SetComputeRootDescriptorTable(1, gpu(k, 2 + i));
			l->Dispatch(d.gridWidth, d.gridHeight, 1);
		}
		b.assign(1, uav);
		const D3D12_RESOURCE_STATES U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS;
		for (auto *v : { &perm, &trans }) for (tex &t : *v) need(t, U);
		for (tex *t : { &viewz, &nr, &in, &out, &mv }) need(*t, U);
		l->ResourceBarrier(static_cast<UINT>(b.size()), b.data());
		return true;
	}

	// Gives every GPU object to `keep` (the GPU may still use them) and forgets them.
	template <class Keep> void retire(Keep &&keep)
	{
		const auto k = [&](auto *&p) { if (p) { keep(static_cast<IUnknown *>(p)); p = nullptr; } };
		for (auto &p : rs) k(p);
		for (auto &p : pso) k(p);
		for (auto *v : { &perm, &trans }) for (tex &t : *v) k(t.r);
		k(viewz.r); k(nr.r); k(in.r); k(out.r); k(mv.r); k(heap);
		if (cb && cb_ptr) cb->Unmap(0, nullptr);
		k(cb); k(io_rs); k(pso_prep);
		if (inst) nrd::DestroyInstance(*inst);
		*this = nrd_runner();
	}
};

// The pass that puts GI and occlusion into the image (p1_light.hlsl).
struct light_pass
{
	ID3D12Device *dev = nullptr; ID3D12RootSignature *rs = nullptr; ID3D12PipelineState *pso = nullptr; ID3D12DescriptorHeap *heap = nullptr; UINT inc = 0;
	bool create(ID3D12Device *device)
	{
		dev = device;
		D3D12_DESCRIPTOR_RANGE rg[2] = {};
		rg[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg[0].NumDescriptors = 1;
		rg[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; rg[1].NumDescriptors = 3; rg[1].OffsetInDescriptorsFromTableStart = 1;
		D3D12_ROOT_PARAMETER rp[2] = {};
		rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 6;
		rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable.NumDescriptorRanges = 2; rp[1].DescriptorTable.pDescriptorRanges = rg;
		D3D12_ROOT_SIGNATURE_DESC rd = {}; rd.NumParameters = 2; rd.pParameters = rp;
		ID3DBlob *b = nullptr, *e = nullptr;
		if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e))) { if (e) e->Release(); return false; }
		HRESULT hr = dev->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), IID_PPV_ARGS(&rs));
		b->Release();
		if (FAILED(hr)) return false;
		D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = rs; pd.CS = { g_cs_light_apply, sizeof(g_cs_light_apply) };
		if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso)))) return false;
		D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; hd.NumDescriptors = nrd_runner::RING * 4;
		inc = dev->GetDescriptorHandleIncrementSize(D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV);
		return SUCCEEDED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)));
	}
	// weight readable (SRV); gi, ao (null = none) and color in the UAV state. mode: 0 raw GI, 1 RELAX, 2 REBLUR, 3 no GI
	void run(ID3D12GraphicsCommandList *l, UINT64 frame, UINT w, UINT h, ID3D12Resource *weight, ID3D12Resource *gi, uint32_t mode,
		ID3D12Resource *ao, float ao_strength, float gi_strength, ID3D12Resource *color)
	{
		const UINT at = static_cast<UINT>(frame % nrd_runner::RING) * 4;
		D3D12_CPU_DESCRIPTOR_HANDLE c = heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += static_cast<SIZE_T>(at) * inc;
		D3D12_SHADER_RESOURCE_VIEW_DESC s = {}; s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Format = weight->GetDesc().Format;
		s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; s.Texture2D.MipLevels = 1;
		dev->CreateShaderResourceView(weight, &s, c); c.ptr += inc;
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {}; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D;
		for (ID3D12Resource *r : { gi, ao, color }) { u.Format = r ? r->GetDesc().Format : DXGI_FORMAT_R16_FLOAT; dev->CreateUnorderedAccessView(r, nullptr, &u, c); c.ptr += inc; }
		struct { uint32_t w, h, mode, has_ao; float as, gs; } rc = { w, h, mode, ao ? 1u : 0u, ao_strength, gi_strength };
		ID3D12DescriptorHeap *heaps[] = { heap }; l->SetDescriptorHeaps(1, heaps);
		l->SetComputeRootSignature(rs); l->SetPipelineState(pso); l->SetComputeRoot32BitConstants(0, 6, &rc, 0);
		D3D12_GPU_DESCRIPTOR_HANDLE gh = heap->GetGPUDescriptorHandleForHeapStart(); gh.ptr += static_cast<UINT64>(at) * inc;
		l->SetComputeRootDescriptorTable(1, gh);
		D3D12_RESOURCE_BARRIER uav = {}; uav.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV;
		l->ResourceBarrier(1, &uav); l->Dispatch((w + 7) / 8, (h + 7) / 8, 1); l->ResourceBarrier(1, &uav);
	}
	void destroy() { if (heap) heap->Release(); if (pso) pso->Release(); if (rs) rs->Release(); *this = light_pass(); }
};
