// NVIDIA's neural rendering (DLSS 5, NGX feature 18) on FC6's picture, before the upscaler or after it. NVIDIA has published no
// headers for it: the parameter names are those in nvngx_dlssnr.dll, what they do was measured (tests/test_nr.cpp) or is
// described by the OptiScaler NR and RenoDX projects (no code of theirs is used).
// The model is loaded by NVIDIA's driver, which takes only NVIDIA's signed file and, for that one, only RTX 50 cards. The file isn't
// ours to give away: it comes with games that use it and goes into fc6_rtgi_ngx\.
#pragma once
#include "nvsdk_ngx.h"
#include "p1_nr_meter_cs.h"
#include "p1_nr_encode_cs.h"
#include "p1_nr_compose_cs.h"
#include "p1_nr_undo_cs.h"
static const UINT NR_PASSES = 4;
struct nr_pass { int style = 0; float intensity = 1, structure = 1, tone = 0, skin = -1; int automask = 1;
	bool operator==(const nr_pass &o) const { return style == o.style && intensity == o.intensity && structure == o.structure && tone == o.tone && skin == o.skin && automask == o.automask; } };
struct nr_settings { int passes = 1, preset = 0; float scale = 1, strength = 1, colour = 1, most = 2, white = 1; int view = 0; nr_pass p[NR_PASSES]; };
struct nr_frame { ID3D12Resource *depth, *mv, *mask; UINT gw, gh; float dt_ms; bool reset; };   // all readable; gw x gh: size of depth and motion

struct nr_runner
{
	struct feature { NVSDK_NGX_Handle *h = nullptr; NVSDK_NGX_Parameter *pp = nullptr; bool fresh = true; };
	ID3D12Device *dev = nullptr; ID3D12RootSignature *rs = nullptr; ID3D12PipelineState *pso[4] = {}; ID3D12DescriptorHeap *heap = nullptr; UINT inc = 0;
	feature f[NR_PASSES]; UINT n = 0, w = 0, h = 0, mw = 0, mh = 0; int preset = 0;
	ID3D12Resource *seen = nullptr, *ans[2] = {}, *out = nullptr, *meter = nullptr; bool first = true;
	std::string error; UINT code = 0;
	static const UINT RING = 8, D = 6, SETS = 4;
	typedef std::function<void(IUnknown *)> keep_fn;

	bool init(ID3D12Device *d)
	{
		if (rs) return true;
		dev = d;
		D3D12_DESCRIPTOR_RANGE rg[2] = {}; rg[0].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; rg[0].NumDescriptors = 4; rg[1].RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_UAV; rg[1].NumDescriptors = 2; rg[1].OffsetInDescriptorsFromTableStart = 4;
		D3D12_ROOT_PARAMETER rp[2] = {}; rp[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; rp[0].Constants.Num32BitValues = 10; rp[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; rp[1].DescriptorTable = { 2, rg };
		D3D12_STATIC_SAMPLER_DESC sm = {}; sm.Filter = D3D12_FILTER_MIN_MAG_LINEAR_MIP_POINT; sm.AddressU = sm.AddressV = sm.AddressW = D3D12_TEXTURE_ADDRESS_MODE_CLAMP; sm.MaxLOD = 1e9f;
		D3D12_ROOT_SIGNATURE_DESC rd = {}; rd.NumParameters = 2; rd.pParameters = rp; rd.NumStaticSamplers = 1; rd.pStaticSamplers = &sm;
		ID3DBlob *b = nullptr, *e = nullptr; if (FAILED(D3D12SerializeRootSignature(&rd, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e))) { if (e) e->Release(); error = "root signature"; return false; }
		const HRESULT hr = dev->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), IID_PPV_ARGS(&rs)); b->Release(); if (FAILED(hr)) { error = "root signature"; return false; }
		const D3D12_SHADER_BYTECODE cs[4] = { { g_cs_nr_meter, sizeof(g_cs_nr_meter) }, { g_cs_nr_encode, sizeof(g_cs_nr_encode) }, { g_cs_nr_compose, sizeof(g_cs_nr_compose) }, { g_cs_nr_undo, sizeof(g_cs_nr_undo) } };
		for (int i = 0; i < 4; ++i) { D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = rs; pd.CS = cs[i]; if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&pso[i])))) { error = "pipeline"; return false; } }
		D3D12_DESCRIPTOR_HEAP_DESC hd = {}; hd.Type = D3D12_DESCRIPTOR_HEAP_TYPE_CBV_SRV_UAV; hd.Flags = D3D12_DESCRIPTOR_HEAP_FLAG_SHADER_VISIBLE; hd.NumDescriptors = RING * SETS * D;
		inc = dev->GetDescriptorHandleIncrementSize(hd.Type); return SUCCEEDED(dev->CreateDescriptorHeap(&hd, IID_PPV_ARGS(&heap)));
	}
	ID3D12Resource *make(bool buf, UINT tw, UINT th)
	{
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = D3D12_HEAP_TYPE_DEFAULT; D3D12_RESOURCE_DESC d = {}; d.Dimension = buf ? D3D12_RESOURCE_DIMENSION_BUFFER : D3D12_RESOURCE_DIMENSION_TEXTURE2D;
		d.Width = tw; d.Height = th; d.DepthOrArraySize = 1; d.MipLevels = 1; d.Format = buf ? DXGI_FORMAT_UNKNOWN : DXGI_FORMAT_R16G16B16A16_FLOAT; d.SampleDesc.Count = 1; d.Layout = buf ? D3D12_TEXTURE_LAYOUT_ROW_MAJOR : D3D12_TEXTURE_LAYOUT_UNKNOWN; d.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS;
		ID3D12Resource *r = nullptr; dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &d, D3D12_RESOURCE_STATE_COMMON, nullptr, IID_PPV_ARGS(&r)); return r;
	}
	// All of these work live (measured); only the preset, the size and the number of passes need new models.
	static void tune(NVSDK_NGX_Parameter *p, const nr_pass &s)
	{
		p->Set("DLSSNR.Intensity", s.intensity); p->Set("DLSSNR.Style", static_cast<unsigned>(s.style)); p->Set("DLSSNR.LocalStructureStrength", s.structure); p->Set("DLSSNR.LocalToneStrength", s.tone);
		p->Set("DLSSNR.SkinStructureStrength", s.skin); p->Set("DLSSNR.UseAutoMask", s.automask ? 1u : 0u);
	}
	bool fits(UINT pw, UINT ph, const nr_settings &s) const
	{
		if (!n || w != pw || h != ph || mw != side(pw, s.scale) || mh != side(ph, s.scale) || preset != s.preset || n != static_cast<UINT>(s.passes)) return false;
		return true;
	}
	static UINT side(UINT v, float k) { return std::max(64u, static_cast<UINT>(v * k / 2 + 0.5f) * 2); }
	// Records the models' creation in l; run it and wait before the first run(). The old ones must have been given back (retire).
	bool create(ID3D12GraphicsCommandList *l, UINT pw, UINT ph, const nr_settings &s)
	{
		w = pw; h = ph; mw = side(w, s.scale); mh = side(h, s.scale); preset = s.preset; n = 0; error.clear(); code = 0; first = true;
		seen = make(false, mw, mh); ans[0] = make(false, mw, mh); if (s.passes > 1) ans[1] = make(false, mw, mh); out = make(false, w, h); if (!meter) meter = make(true, 16, 1);
		if (!seen || !ans[0] || (s.passes > 1 && !ans[1]) || !out || !meter) { error = "not enough video memory"; return false; }
		for (UINT i = 0; i < static_cast<UINT>(s.passes); ++i)
		{
			feature &x = f[i]; x = feature(); ++n;
			NVSDK_NGX_Result r = NVSDK_NGX_D3D12_GetCapabilityParameters(&x.pp); if (NVSDK_NGX_FAILED(r) || !x.pp) { error = "NGX has no parameters"; code = r; return false; }
			x.pp->Set("DLSSNR.Enabled", 1u); x.pp->Set("DLSSNR.Width", mw); x.pp->Set("DLSSNR.Height", mh); x.pp->Set(NVSDK_NGX_Parameter_CreationNodeMask, 1u); x.pp->Set(NVSDK_NGX_Parameter_VisibilityNodeMask, 1u);
			x.pp->Set("DLSSNR.Hint.Render.Preset", static_cast<unsigned>(s.preset)); x.pp->Set("DLSSNR.UICorrection", 1u); tune(x.pp, s.p[i]);
			for (const char *k : { "DLSSNR.ControlMask", "DLSSNR.UI", "DLSSNR.UIAlpha", "DLSSNR.Backbuffer", "DLSSNR.BidirectionalDistortionField" }) x.pp->Set(k, static_cast<ID3D12Resource *>(nullptr));
			r = NVSDK_NGX_D3D12_CreateFeature(l, static_cast<NVSDK_NGX_Feature>(18), x.pp, &x.h);
			if (NVSDK_NGX_FAILED(r) || !x.h) { code = r; error = r == NVSDK_NGX_Result_FAIL_FeatureNotFound ? "nvngx_dlssnr.dll isn't in fc6_rtgi_ngx, or isn't NVIDIA's signed file" : r == NVSDK_NGX_Result_FAIL_FeatureNotSupported ? "this card or driver doesn't run it (it needs an RTX 50 card)" :
				r == NVSDK_NGX_Result_FAIL_OutOfGPUMemory ? "not enough video memory" : "NVIDIA's driver refused the model"; x.h = nullptr; return false; }
		}
		return true;
	}
	static void barrier(ID3D12GraphicsCommandList *l, ID3D12Resource *r, D3D12_RESOURCE_STATES a, D3D12_RESOURCE_STATES b) { D3D12_RESOURCE_BARRIER x = {}; x.Transition = { r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, a, b }; l->ResourceBarrier(1, &x); }
	void dispatch(ID3D12GraphicsCommandList *l, UINT64 frame, UINT set, int which, const nr_settings &s, float blend, ID3D12Resource *a, ID3D12Resource *b, ID3D12Resource *c, ID3D12Resource *m, ID3D12Resource *o, UINT gx, UINT gy)
	{
		const UINT at = (static_cast<UINT>(frame % RING) * SETS + set) * D; D3D12_CPU_DESCRIPTOR_HANDLE p = heap->GetCPUDescriptorHandleForHeapStart(); p.ptr += static_cast<SIZE_T>(at) * inc;
		D3D12_SHADER_RESOURCE_VIEW_DESC v = {}; v.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; v.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; v.Texture2D.MipLevels = 1;
		for (ID3D12Resource *t : { a, b, c, m }) { v.Format = t ? t->GetDesc().Format : DXGI_FORMAT_R8_UNORM; if (v.Format == DXGI_FORMAT_R16G16B16A16_TYPELESS) v.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; if (v.Format == DXGI_FORMAT_R8_TYPELESS) v.Format = DXGI_FORMAT_R8_UNORM; dev->CreateShaderResourceView(t, &v, p); p.ptr += inc; }
		D3D12_UNORDERED_ACCESS_VIEW_DESC u = {}; u.ViewDimension = D3D12_UAV_DIMENSION_TEXTURE2D; u.Format = DXGI_FORMAT_R16G16B16A16_FLOAT; dev->CreateUnorderedAccessView(o, nullptr, &u, p); p.ptr += inc;
		u = {}; u.ViewDimension = D3D12_UAV_DIMENSION_BUFFER; u.Format = DXGI_FORMAT_R32_TYPELESS; u.Buffer.NumElements = 4; u.Buffer.Flags = D3D12_BUFFER_UAV_FLAG_RAW; dev->CreateUnorderedAccessView(meter, nullptr, &u, p);
		struct { UINT w, h, mw, mh; float s, c, m, e; UINT v; float b; } k = { w, h, mw, mh, s.strength, s.colour, s.most, s.white, static_cast<UINT>(s.view) | (m ? 4u : 0u), blend };
		ID3D12DescriptorHeap *hs[] = { heap }; l->SetDescriptorHeaps(1, hs); l->SetComputeRootSignature(rs); l->SetPipelineState(pso[which]); l->SetComputeRoot32BitConstants(0, 10, &k, 0);
		D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart(); g.ptr += static_cast<UINT64>(at) * inc; l->SetComputeRootDescriptorTable(1, g); l->Dispatch(gx, gy, 1);
		D3D12_RESOURCE_BARRIER x = {}; x.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; l->ResourceBarrier(1, &x);
	}
	// color (readable, w x h) -> out, left readable (SRV); done() puts it back
	bool run(ID3D12GraphicsCommandList *l, UINT64 frame, ID3D12Resource *color, const nr_frame &in, const nr_settings &s)
	{
		const auto C = D3D12_RESOURCE_STATE_COMMON, U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, R = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE;
		barrier(l, meter, C, U); barrier(l, seen, C, U);
		dispatch(l, frame, 0, 0, s, first || in.reset ? 1.0f : 1 - std::exp(-std::min(in.dt_ms, 100.0f) / 1500), color, nullptr, nullptr, nullptr, nullptr, 1, 1);
		dispatch(l, frame, 1, 1, s, 0, color, nullptr, nullptr, nullptr, seen, (mw + 7) / 8, (mh + 7) / 8);
		barrier(l, seen, U, R);
		ID3D12Resource *from = seen; bool ok = true;
		for (UINT i = 0; i < n && ok; ++i)
		{
			ID3D12Resource *to = ans[i & 1]; barrier(l, to, C, U); NVSDK_NGX_Parameter *p = f[i].pp;
			p->Set("DLSSNR.Color", from); p->Set("DLSSNR.Depth", in.depth); p->Set("DLSSNR.MVec", in.mv); p->Set("DLSSNR.Output", to);
			p->Set("DLSSNR.DepthInverted", 1u); p->Set("DLSSNR.Reset", in.reset || f[i].fresh ? 1u : 0u); p->Set("DLSSNR.MVecScaleX", 1.0f); p->Set("DLSSNR.MVecScaleY", 1.0f);
			struct { const char *k; UINT w, h; } const rc[] = { { "Color", mw, mh }, { "Output", mw, mh }, { "Depth", in.gw, in.gh }, { "MVec", in.gw, in.gh } };
			for (const auto &q : rc) { const std::string b = std::string("DLSSNR.") + q.k + "Subrect"; p->Set((b + "BaseX").c_str(), 0u); p->Set((b + "BaseY").c_str(), 0u); p->Set((b + "Width").c_str(), q.w); p->Set((b + "Height").c_str(), q.h); }
			tune(p, s.p[i]);
			const NVSDK_NGX_Result r = NVSDK_NGX_D3D12_EvaluateFeature(l, f[i].h, p, nullptr); f[i].fresh = false;
			if (NVSDK_NGX_FAILED(r)) { ok = false; code = r; error = "the model stopped"; }
			D3D12_RESOURCE_BARRIER x = {}; x.Type = D3D12_RESOURCE_BARRIER_TYPE_UAV; l->ResourceBarrier(1, &x);
			barrier(l, to, U, R); if (from != seen) barrier(l, from, R, C); from = to;
		}
		if (ok) { barrier(l, out, C, U); dispatch(l, frame, 2, 2, s, 0, color, seen, from, in.mask, out, (w + 7) / 8, (h + 7) / 8); barrier(l, out, U, R); first = false; }
		if (from != seen) barrier(l, from, R, C); barrier(l, seen, R, C); barrier(l, meter, U, C); return ok;
	}
	// light (as a UAV, w x h): the picture made from out; was: what run() was given (readable)
	void undo(ID3D12GraphicsCommandList *l, UINT64 frame, ID3D12Resource *was, ID3D12Resource *light, const nr_settings &s)
	{ barrier(l, meter, D3D12_RESOURCE_STATE_COMMON, D3D12_RESOURCE_STATE_UNORDERED_ACCESS); dispatch(l, frame, 3, 3, s, 0, was, out, nullptr, nullptr, light, (w + 7) / 8, (h + 7) / 8); barrier(l, meter, D3D12_RESOURCE_STATE_UNORDERED_ACCESS, D3D12_RESOURCE_STATE_COMMON); }
	void done(ID3D12GraphicsCommandList *l) { barrier(l, out, D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE | D3D12_RESOURCE_STATE_PIXEL_SHADER_RESOURCE, D3D12_RESOURCE_STATE_COMMON); }
	// Gives everything of one size to keep / keep_model, which free it once the GPU is through with it
	void retire(const keep_fn &keep, const std::function<void(NVSDK_NGX_Handle *, NVSDK_NGX_Parameter *)> &keep_model)
	{
		for (feature &x : f) { if (x.h || x.pp) keep_model(x.h, x.pp); x = feature(); }
		for (ID3D12Resource **t : { &seen, &ans[0], &ans[1], &out }) if (*t) { keep(*t); *t = nullptr; } n = 0; w = h = 0;
	}
	void destroy() { if (meter) meter->Release(); if (heap) heap->Release(); for (auto &p : pso) if (p) { p->Release(); p = nullptr; } if (rs) rs->Release(); meter = nullptr; heap = nullptr; rs = nullptr; }
};
