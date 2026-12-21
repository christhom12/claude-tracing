// Finds the frames where the picture breaks for a moment: p1_watch.hlsl measures each one, those unlike the ones before go into the
// log together with what the upscaler was given. Included by rr.hpp.
#pragma once
#include "p1_watch_cs.h"
struct watch_facts { uint64_t frame = 0; float dt = 0, jx = 0, jy = 0, step = 0, turn = 0; bool reset = false, gi = false, mask = false; int gap = 0, slot = 0, held = 0; uint32_t flags = 0; uint64_t depth = 0, color = 0; };
static struct
{
	ID3D12RootSignature *rs = nullptr; ID3D12PipelineState *pso = nullptr; ID3D12Resource *sum = nullptr, *zero = nullptr, *read = nullptr; const uint32_t *ptr = nullptr;
	bool dead = false; watch_facts f[4]; uint64_t seen = 0; float usual[6] = {}; uint32_t n = 0, odd = 0, odd_run = 0, lines = 0; std::string last; watch_facts usual_f;
} watch;

static void watch_release() { for (IUnknown *o : { (IUnknown *)watch.rs, (IUnknown *)watch.pso, (IUnknown *)watch.sum, (IUnknown *)watch.zero, (IUnknown *)watch.read }) if (o) o->Release(); watch.rs = nullptr; watch.pso = nullptr; watch.sum = watch.zero = watch.read = nullptr; watch.ptr = nullptr; watch.seen = 0; watch.n = 0; for (auto &x : watch.f) x = {}; }
static bool watch_init(ID3D12Device *dev)
{
	D3D12_DESCRIPTOR_RANGE r = {}; r.RangeType = D3D12_DESCRIPTOR_RANGE_TYPE_SRV; r.NumDescriptors = 4;
	D3D12_ROOT_PARAMETER p[3] = {}; p[0].ParameterType = D3D12_ROOT_PARAMETER_TYPE_32BIT_CONSTANTS; p[0].Constants.Num32BitValues = 2;
	p[1].ParameterType = D3D12_ROOT_PARAMETER_TYPE_DESCRIPTOR_TABLE; p[1].DescriptorTable.NumDescriptorRanges = 1; p[1].DescriptorTable.pDescriptorRanges = &r; p[2].ParameterType = D3D12_ROOT_PARAMETER_TYPE_UAV;
	D3D12_ROOT_SIGNATURE_DESC d = {}; d.NumParameters = 3; d.pParameters = p; ID3DBlob *b = nullptr, *e = nullptr;
	if (FAILED(D3D12SerializeRootSignature(&d, D3D_ROOT_SIGNATURE_VERSION_1, &b, &e))) return false;
	HRESULT hr = dev->CreateRootSignature(0, b->GetBufferPointer(), b->GetBufferSize(), IID_PPV_ARGS(&watch.rs)); b->Release(); if (FAILED(hr)) return false;
	D3D12_COMPUTE_PIPELINE_STATE_DESC pd = {}; pd.pRootSignature = watch.rs; pd.CS = { g_cs_watch, sizeof(g_cs_watch) };
	if (FAILED(dev->CreateComputePipelineState(&pd, IID_PPV_ARGS(&watch.pso)))) return false;
	const auto buf = [&](D3D12_HEAP_TYPE t, D3D12_RESOURCE_STATES s, UINT64 size, ID3D12Resource **o) {
		D3D12_HEAP_PROPERTIES hp = {}; hp.Type = t; D3D12_RESOURCE_DESC bd = {}; bd.Dimension = D3D12_RESOURCE_DIMENSION_BUFFER; bd.Width = size; bd.Height = bd.DepthOrArraySize = bd.MipLevels = 1; bd.SampleDesc.Count = 1; bd.Layout = D3D12_TEXTURE_LAYOUT_ROW_MAJOR;
		if (t == D3D12_HEAP_TYPE_DEFAULT) bd.Flags = D3D12_RESOURCE_FLAG_ALLOW_UNORDERED_ACCESS; return SUCCEEDED(dev->CreateCommittedResource(&hp, D3D12_HEAP_FLAG_NONE, &bd, s, nullptr, IID_PPV_ARGS(o))); };
	void *m = nullptr;
	if (!buf(D3D12_HEAP_TYPE_DEFAULT, D3D12_RESOURCE_STATE_COMMON, 64, &watch.sum) || !buf(D3D12_HEAP_TYPE_UPLOAD, D3D12_RESOURCE_STATE_GENERIC_READ, 64, &watch.zero) || !buf(D3D12_HEAP_TYPE_READBACK, D3D12_RESOURCE_STATE_COPY_DEST, 256, &watch.read)) return false;
	if (FAILED(watch.zero->Map(0, nullptr, &m))) return false; memset(m, 0, 64); watch.zero->Unmap(0, nullptr);
	if (FAILED(watch.read->Map(0, nullptr, &m))) return false; watch.ptr = static_cast<const uint32_t *>(m);
	return true;
}
static void watch_judge(const watch_facts &f, const uint32_t *v)
{
	const float N = 160 * 96.0f, now[6] = { v[0] / 4096.0f / N, v[1] / 4096.0f / N, v[2] / 1024.0f / N - 24, v[3] / 1024.0f / N - 24, v[4] / N, v[5] / 1024.0f / N };
	char b[480]; snprintf(b, sizeof(b), "frame %llu: grain in %.3f out %.3f, stops in %.2f out %.2f, uncovered %.1f%%, motion %.2f px, broken %u | dt %.1f, jitter %.3f %.3f, moved %.3f m %.2f deg, slot %d%s%s%s%s, gap %d, guides %x, depth %llx, picture %llx",
		static_cast<unsigned long long>(f.frame), now[0], now[1], now[2], now[3], now[4] * 100, now[5], v[6], f.dt, f.jx, f.jy, f.step, f.turn, f.slot, f.held ? ", camera kept" : "", f.reset ? ", RESET" : "", f.gi ? "" : ", no GI", f.mask ? "" : ", no mask", f.gap, f.flags,
		static_cast<unsigned long long>(f.depth & 0xffffff), static_cast<unsigned long long>(f.color & 0xffffff));
	const float *u = watch.usual;
	const bool odd = watch.n > 8 && (now[0] > u[0] * 1.2f + 0.004f || now[1] > u[1] * 1.2f + 0.004f || std::fabs(now[2] - u[2]) > 0.25f || std::fabs(now[3] - u[3]) > 0.25f || now[4] > u[4] + 0.15f || now[5] > u[5] * 2 + 3 || v[6] > 40);
	const bool other = watch.n > 8 && (f.flags != watch.usual_f.flags || f.gi != watch.usual_f.gi || f.mask != watch.usual_f.mask);   // something the upscaler got before is missing, or new
	if (odd || other || f.reset || f.gap > 1)
	{
		++watch.odd; ++watch.odd_run;
		if (watch.lines < 60 && watch.odd_run <= 3) { ++watch.lines; if (watch.odd_run == 1) logf("[watch] before %s", watch.last.c_str()); logf("[watch] ODD %s", b); }
		if (watch.odd_run < 12) return;   // a new scene: from now on that is usual
		watch.n = 0;
	}
	else if (watch.odd_run) { if (watch.lines < 60) { ++watch.lines; logf("[watch] after %u %s", watch.odd_run, b); } }
	watch.odd_run = 0; watch.last = b; watch.usual_f = f;
	const float k = watch.n++ ? 0.15f : 1.0f; for (int i = 0; i < 6; ++i) watch.usual[i] += (now[i] - watch.usual[i]) * k;
}
// After the upscaler. in, out (both at the render size), mv, unc are in the COMMON state. cpu/gpu: 4 free places in the bound heap
static void watch_run(ID3D12Device *dev, ID3D12GraphicsCommandList *l, ID3D12DescriptorHeap *heap, UINT at, UINT inc, UINT w, UINT h, ID3D12Resource *in, ID3D12Resource *out, ID3D12Resource *mv, ID3D12Resource *unc, const watch_facts &f)
{
	if (watch.dead) return;
	if (!watch.pso && !watch_init(dev)) { watch.dead = true; logf("[watch] Off."); return; }
	for (uint64_t n = watch.seen + 1; n + 3 <= f.frame && watch.ptr; ++n)   // finished by now
	{
		if (n + 8 < f.frame) { n = f.frame - 8; }
		const watch_facts &o = watch.f[n & 3]; watch.seen = n; if (o.frame == n) watch_judge(o, watch.ptr + (n & 3) * 16);
	}
	const UINT k = static_cast<UINT>(f.frame & 3); watch.f[k] = f;
	D3D12_CPU_DESCRIPTOR_HANDLE c = heap->GetCPUDescriptorHandleForHeapStart(); c.ptr += SIZE_T(at) * inc; D3D12_GPU_DESCRIPTOR_HANDLE g = heap->GetGPUDescriptorHandleForHeapStart(); g.ptr += UINT64(at) * inc;
	ID3D12Resource *t[4] = { in, out, mv, unc }; D3D12_RESOURCE_BARRIER b[5] = {};
	const auto go = [](ID3D12Resource *r, D3D12_RESOURCE_STATES from, D3D12_RESOURCE_STATES to) { D3D12_RESOURCE_BARRIER x = {}; x.Transition = { r, D3D12_RESOURCE_BARRIER_ALL_SUBRESOURCES, from, to }; return x; };
	const auto C = D3D12_RESOURCE_STATE_COMMON, R = D3D12_RESOURCE_STATE_NON_PIXEL_SHADER_RESOURCE, U = D3D12_RESOURCE_STATE_UNORDERED_ACCESS, CS = D3D12_RESOURCE_STATE_COPY_SOURCE, CD = D3D12_RESOURCE_STATE_COPY_DEST;
	for (int i = 0; i < 4; ++i) { D3D12_SHADER_RESOURCE_VIEW_DESC s = {}; s.Format = t[i]->GetDesc().Format; s.ViewDimension = D3D12_SRV_DIMENSION_TEXTURE2D; s.Shader4ComponentMapping = D3D12_DEFAULT_SHADER_4_COMPONENT_MAPPING; s.Texture2D.MipLevels = 1; dev->CreateShaderResourceView(t[i], &s, c); c.ptr += inc; b[i] = go(t[i], C, R); }
	b[4] = go(watch.sum, C, CD); l->ResourceBarrier(5, b); l->CopyBufferRegion(watch.sum, 0, watch.zero, 0, 64); b[4] = go(watch.sum, CD, U); l->ResourceBarrier(1, &b[4]);
	const uint32_t size[2] = { w, h };
	l->SetDescriptorHeaps(1, &heap); l->SetComputeRootSignature(watch.rs); l->SetPipelineState(watch.pso); l->SetComputeRoot32BitConstants(0, 2, size, 0); l->SetComputeRootDescriptorTable(1, g); l->SetComputeRootUnorderedAccessView(2, watch.sum->GetGPUVirtualAddress());
	l->Dispatch(20, 12, 1);
	b[4] = go(watch.sum, U, CS); l->ResourceBarrier(1, &b[4]); l->CopyBufferRegion(watch.read, k * 64, watch.sum, 0, 64);
	for (int i = 0; i < 4; ++i) b[i] = go(t[i], R, C); b[4] = go(watch.sum, CS, C); l->ResourceBarrier(5, b);
}
static void watch_report() { if (watch.odd) logf("[watch] lately: %u odd frames", watch.odd); watch.odd = watch.lines = 0; }
