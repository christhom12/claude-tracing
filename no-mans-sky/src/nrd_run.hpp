// Runs NVIDIA's RELAX / REBLUR (NRD 4.18, third_party/nrd) for bounce light and reflections together. NRD only describes its passes; images,
// pipelines, descriptors and barriers are made here. It wants to know the camera when its passes are written down, but the camera of this very
// frame only exists on the graphics card: NRD is told of a camera that never turns, and shaders/nrd.hlsl (PATCH) puts the real one into its constants.
#pragma once
#include "scene.hpp"
#include "NRD.h"
#pragma comment(lib, "third_party\\nrd\\lib\\NRD.lib")
#pragma comment(lib, "third_party\\nrd\\lib\\ShaderMakeBlob.lib")

static VkFormat nrd_format(nrd::Format f)
{
	using F = nrd::Format;
	switch (f)
	{
	case F::R8_UNORM: return VK_FORMAT_R8_UNORM; case F::R8_SNORM: return VK_FORMAT_R8_SNORM; case F::R8_UINT: return VK_FORMAT_R8_UINT; case F::R8_SINT: return VK_FORMAT_R8_SINT;
	case F::RG8_UNORM: return VK_FORMAT_R8G8_UNORM; case F::RG8_SNORM: return VK_FORMAT_R8G8_SNORM; case F::RG8_UINT: return VK_FORMAT_R8G8_UINT; case F::RG8_SINT: return VK_FORMAT_R8G8_SINT;
	case F::RGBA8_UNORM: return VK_FORMAT_R8G8B8A8_UNORM; case F::RGBA8_SNORM: return VK_FORMAT_R8G8B8A8_SNORM; case F::RGBA8_UINT: return VK_FORMAT_R8G8B8A8_UINT; case F::RGBA8_SINT: return VK_FORMAT_R8G8B8A8_SINT;
	case F::R16_UNORM: return VK_FORMAT_R16_UNORM; case F::R16_SNORM: return VK_FORMAT_R16_SNORM; case F::R16_UINT: return VK_FORMAT_R16_UINT; case F::R16_SINT: return VK_FORMAT_R16_SINT; case F::R16_SFLOAT: return VK_FORMAT_R16_SFLOAT;
	case F::RG16_UNORM: return VK_FORMAT_R16G16_UNORM; case F::RG16_SNORM: return VK_FORMAT_R16G16_SNORM; case F::RG16_UINT: return VK_FORMAT_R16G16_UINT; case F::RG16_SINT: return VK_FORMAT_R16G16_SINT; case F::RG16_SFLOAT: return VK_FORMAT_R16G16_SFLOAT;
	case F::RGBA16_UNORM: return VK_FORMAT_R16G16B16A16_UNORM; case F::RGBA16_SNORM: return VK_FORMAT_R16G16B16A16_SNORM; case F::RGBA16_UINT: return VK_FORMAT_R16G16B16A16_UINT; case F::RGBA16_SINT: return VK_FORMAT_R16G16B16A16_SINT; case F::RGBA16_SFLOAT: return VK_FORMAT_R16G16B16A16_SFLOAT;
	case F::R32_UINT: return VK_FORMAT_R32_UINT; case F::R32_SINT: return VK_FORMAT_R32_SINT; case F::R32_SFLOAT: return VK_FORMAT_R32_SFLOAT;
	case F::RG32_UINT: return VK_FORMAT_R32G32_UINT; case F::RG32_SINT: return VK_FORMAT_R32G32_SINT; case F::RG32_SFLOAT: return VK_FORMAT_R32G32_SFLOAT;
	case F::RGBA32_UINT: return VK_FORMAT_R32G32B32A32_UINT; case F::RGBA32_SINT: return VK_FORMAT_R32G32B32A32_SINT; case F::RGBA32_SFLOAT: return VK_FORMAT_R32G32B32A32_SFLOAT;
	case F::R10_G10_B10_A2_UNORM: return VK_FORMAT_A2B10G10R10_UNORM_PACK32; case F::R10_G10_B10_A2_UINT: return VK_FORMAT_A2B10G10R10_UINT_PACK32; case F::R11_G11_B10_UFLOAT: return VK_FORMAT_B10G11R11_UFLOAT_PACK32;
	default: return VK_FORMAT_UNDEFINED;
	}
}
static constexpr uint32_t NRD_MAX = 64;
static struct
{
	nrd::Instance *inst; int kind; uint32_t w, h, frame, stride; bool failed, fresh, split;
	std::vector<VkPipeline> pipe; std::vector<VkPipelineLayout> lay; std::vector<VkDescriptorSetLayout> l0, l1; VkSampler smp[4]; uint32_t n_smp;
	std::vector<gimg> perm, trans; gimg viewz, nr, mv, in_d, in_s, out_d, out_s; gbuf up, cb; VkDescriptorPool pool[RING];
} nr;

// Everything goes; with a device that still lives only when the card is done with it.
static void nrd_drop(bool alive)
{
	if (nr.inst) nrd::DestroyInstance(*nr.inst);
	if (alive)
	{
		for (auto p : nr.pipe) if (p) vkDestroyPipeline(gpu.dev, p, nullptr);
		for (auto p : nr.lay) if (p) vkDestroyPipelineLayout(gpu.dev, p, nullptr);
		for (auto *v : { &nr.l0, &nr.l1 }) for (auto p : *v) if (p) vkDestroyDescriptorSetLayout(gpu.dev, p, nullptr);
		for (auto p : nr.smp) if (p) vkDestroySampler(gpu.dev, p, nullptr);
		for (auto p : nr.pool) if (p) vkDestroyDescriptorPool(gpu.dev, p, nullptr);
		for (auto *v : { &nr.perm, &nr.trans }) for (gimg &g : *v) img_free(g);
		for (gimg *g : { &nr.viewz, &nr.nr, &nr.mv, &nr.in_d, &nr.in_s, &nr.out_d, &nr.out_s }) img_free(*g);
		buf_free(nr.up); buf_free(nr.cb);
	}
	nr = {};
}
static bool nrd_fail(const char *why) { logf("[denoiser] %s does not run here: %s. Our own takes its place.", cfg.denoiser == 1 ? "RELAX" : "REBLUR", why); const int k = cfg.denoiser; const uint32_t w = nr.w, h = nr.h; nrd_drop(true); nr.failed = true; nr.kind = k; nr.w = w; nr.h = h; return false; }
static bool nrd_make(uint32_t w, uint32_t h, int kind)      // 1 RELAX, 2 REBLUR
{
	if (nr.kind == kind && nr.w == w && nr.h == h) return !nr.failed;
	if (nr.inst) { vkDeviceWaitIdle(gpu.dev); } nrd_drop(true); nr.kind = kind; nr.w = w; nr.h = h;
	const nrd::LibraryDesc *const lib = nrd::GetLibraryDesc(); if (!lib) return nrd_fail("no library");
	const nrd::DenoiserDesc dd = { 1, kind == 1 ? nrd::Denoiser::RELAX_DIFFUSE_SPECULAR : nrd::Denoiser::REBLUR_DIFFUSE_SPECULAR }; nrd::InstanceCreationDesc ic = {}; ic.denoisers = &dd; ic.denoisersNum = 1;
	if (nrd::CreateInstance(ic, nr.inst) != nrd::Result::SUCCESS) { nr.inst = nullptr; return nrd_fail("it could not be made"); }
	const nrd::InstanceDesc &id = *nrd::GetInstanceDesc(*nr.inst); const auto &so = lib->spirvBindingOffsets;
	nr.split = id.constantBufferAndSamplersSpaceIndex != id.resourcesSpaceIndex; nr.n_smp = std::min(id.samplersNum, 4u);
	if (id.constantBufferAndSamplersSpaceIndex > 1 || id.resourcesSpaceIndex > 1) return nrd_fail("unknown layout");
	for (uint32_t i = 0; i < nr.n_smp; ++i)
	{
		auto s = vk_struct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO); s.addressModeU = s.addressModeV = s.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE; s.maxLod = 16;
		if (id.samplers[i] != nrd::Sampler::NEAREST_CLAMP) s.magFilter = s.minFilter = VK_FILTER_LINEAR;
		if (vkCreateSampler(gpu.dev, &s, nullptr, &nr.smp[i]) < 0) return nrd_fail("samplers");
	}
	nr.pipe.assign(id.pipelinesNum, nullptr); nr.lay.assign(id.pipelinesNum, nullptr); nr.l0.assign(id.pipelinesNum, nullptr); nr.l1.assign(id.pipelinesNum, nullptr);
	for (uint32_t i = 0; i < id.pipelinesNum; ++i)
	{
		const nrd::PipelineDesc &p = id.pipelines[i]; std::vector<VkDescriptorSetLayoutBinding> b, r;
		const auto add = [](std::vector<VkDescriptorSetLayoutBinding> &to, uint32_t at, VkDescriptorType t, const VkSampler *s) { VkDescriptorSetLayoutBinding x{}; x.binding = at; x.descriptorType = t; x.descriptorCount = 1; x.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT; x.pImmutableSamplers = s; to.push_back(x); };
		add(b, so.constantBufferOffset + id.constantBufferRegisterIndex, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, nullptr);
		for (uint32_t k = 0; k < nr.n_smp; ++k) add(b, so.samplerOffset + id.samplersBaseRegisterIndex + k, VK_DESCRIPTOR_TYPE_SAMPLER, &nr.smp[k]);
		auto &rr = nr.split ? r : b;
		for (uint32_t j = 0; j < p.resourceRangesNum; ++j) for (uint32_t k = 0; k < p.resourceRanges[j].descriptorsNum; ++k)
		{
			const bool ro = p.resourceRanges[j].descriptorType == nrd::DescriptorType::TEXTURE;
			add(rr, (ro ? so.textureOffset : so.storageTextureAndBufferOffset) + id.resourcesBaseRegisterIndex + k, ro ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, nullptr);
		}
		auto lc = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO); lc.bindingCount = static_cast<uint32_t>(b.size()); lc.pBindings = b.data();
		if (vkCreateDescriptorSetLayout(gpu.dev, &lc, nullptr, &nr.l0[i]) < 0) return nrd_fail("layouts");
		lc.bindingCount = static_cast<uint32_t>(r.size()); lc.pBindings = r.data(); if (nr.split && vkCreateDescriptorSetLayout(gpu.dev, &lc, nullptr, &nr.l1[i]) < 0) return nrd_fail("layouts");
		const bool first = id.constantBufferAndSamplersSpaceIndex <= id.resourcesSpaceIndex; const VkDescriptorSetLayout ls[2] = { first || !nr.split ? nr.l0[i] : nr.l1[i], first ? nr.l1[i] : nr.l0[i] };
		auto pc = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO); pc.setLayoutCount = nr.split ? 2 : 1; pc.pSetLayouts = ls; if (vkCreatePipelineLayout(gpu.dev, &pc, nullptr, &nr.lay[i]) < 0) return nrd_fail("layouts");
		auto mc = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO); mc.codeSize = static_cast<size_t>(p.computeShaderSPIRV.size); mc.pCode = static_cast<const uint32_t *>(p.computeShaderSPIRV.bytecode);
		VkShaderModule m; if (!mc.pCode || vkCreateShaderModule(gpu.dev, &mc, nullptr, &m) < 0) return nrd_fail("shaders");
		auto cc = vk_struct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO); cc.stage = vk_struct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
		cc.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cc.stage.module = m; cc.stage.pName = id.shaderEntryPoint; cc.layout = nr.lay[i];
		const VkResult res = vkCreateComputePipelines(gpu.dev, nullptr, 1, &cc, nullptr, &nr.pipe[i]); vkDestroyShaderModule(gpu.dev, m, nullptr); if (res < 0) return nrd_fail("pipelines");
	}
	const auto pool = [&](std::vector<gimg> &v, const nrd::TextureDesc *d, uint32_t n) { v.assign(n, {}); for (uint32_t i = 0; i < n; ++i) { const uint32_t f = std::max<uint32_t>(1, d[i].downsampleFactor); if (!img_make(v[i], (w + f - 1) / f, (h + f - 1) / f, nrd_format(d[i].format))) return false; } return true; };
	const VkFormat h4 = VK_FORMAT_R16G16B16A16_SFLOAT;
	if (!pool(nr.perm, id.permanentPool, id.permanentPoolSize) || !pool(nr.trans, id.transientPool, id.transientPoolSize) || !img_make(nr.viewz, w, h, VK_FORMAT_R32_SFLOAT) || !img_make(nr.nr, w, h, VK_FORMAT_A2B10G10R10_UNORM_PACK32) || !img_make(nr.mv, w, h, VK_FORMAT_R16G16_SFLOAT)
		|| !img_make(nr.in_d, w, h, h4) || !img_make(nr.in_s, w, h, h4) || !img_make(nr.out_d, w, h, h4) || !img_make(nr.out_s, w, h, h4)) return nrd_fail("no memory");
	nr.stride = (std::max(id.constantBufferMaxDataSize, 1u) + 511) & ~511u;
	if (!buf_make(nr.up, static_cast<uint64_t>(nr.stride) * NRD_MAX * RING, MEM_UP, 0) || !buf_make(nr.cb, static_cast<uint64_t>(nr.stride) * NRD_MAX, MEM_GPU, VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT)) return nrd_fail("no memory");
	const VkDescriptorPoolSize ps[4] = { { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, NRD_MAX }, { VK_DESCRIPTOR_TYPE_SAMPLER, NRD_MAX * 4 }, { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, NRD_MAX * 24 }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, NRD_MAX * 16 } };
	auto dp = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO); dp.maxSets = NRD_MAX * 2; dp.poolSizeCount = 4; dp.pPoolSizes = ps;
	for (VkDescriptorPool &p : nr.pool) if (vkCreateDescriptorPool(gpu.dev, &dp, nullptr, &p) < 0) return nrd_fail("descriptors");
	nr.fresh = true; logf("[denoiser] %s, %ux%u.", kind == 1 ? "RELAX" : "REBLUR", w, h);
	return true;
}
// New images: into the one layout they stay in.
static void nrd_first(VkCommandBuffer cb)
{
	if (!nr.fresh) return;
	std::vector<const gimg *> all; for (const auto *v : { &nr.perm, &nr.trans }) for (const gimg &g : *v) all.push_back(&g); for (const gimg *g : { &nr.viewz, &nr.nr, &nr.mv, &nr.in_d, &nr.in_s, &nr.out_d, &nr.out_s }) all.push_back(g);
	const VkClearColorValue zero{}; const VkImageSubresourceRange r{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
	for (const gimg *g : all) { img_barrier(cb, g->i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL); vkCmdClearColorImage(cb, g->i, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &r); }
	full_barrier(cb);
}
// in_d, in_s, viewz, nr and mv are filled. patch(n): our pass that puts the camera into n blocks of constants in nr.cb.
template <class F> static bool nrd_run(VkCommandBuffer cb, uint32_t ring, float fx_, float fy_, float ms, bool reset, F &&patch)
{
	nrd::CommonSettings cs = {}; const float P_[16] = { fx_, 0, 0, 0, 0, fy_, 0, 0, 0, 0, 0, 1, 0, 0, 0.1f, 0 };      // left-handed, reversed depth without an end, columns
	memcpy(cs.viewToClipMatrix, P_, 64); memcpy(cs.viewToClipMatrixPrev, P_, 64); for (int i = 0; i < 4; ++i) cs.worldToViewMatrix[i * 5] = cs.worldToViewMatrixPrev[i * 5] = 1;
	cs.resourceSize[0] = cs.resourceSizePrev[0] = cs.rectSize[0] = cs.rectSizePrev[0] = static_cast<uint16_t>(nr.w); cs.resourceSize[1] = cs.resourceSizePrev[1] = cs.rectSize[1] = cs.rectSizePrev[1] = static_cast<uint16_t>(nr.h);
	cs.timeDeltaBetweenFrames = ms; cs.denoisingRange = 50000; cs.frameIndex = nr.frame++; cs.accumulationMode = nr.fresh || reset ? nrd::AccumulationMode::CLEAR_AND_RESTART : nrd::AccumulationMode::CONTINUE; nr.fresh = false;
	const nrd::Identifier one = 1; const nrd::DispatchDesc *dd = nullptr; uint32_t dn = 0; const uint32_t hist = static_cast<uint32_t>(cfg.history);
	nrd::RelaxSettings rx = {}; nrd::ReblurSettings rb = {}; rx.enableAntiFirefly = rb.enableAntiFirefly = true;
	rx.diffuseMaxAccumulatedFrameNum = rx.specularMaxAccumulatedFrameNum = std::min(hist, 60u); rb.maxAccumulatedFrameNum = std::min(hist, 60u); rx.atrousIterationNum = static_cast<uint32_t>(std::clamp(cfg.gi_blur, 2, 5)); rb.maxBlurRadius = 6.0f * cfg.gi_blur;
	if (nrd::SetCommonSettings(*nr.inst, cs) != nrd::Result::SUCCESS || nrd::SetDenoiserSettings(*nr.inst, one, nr.kind == 1 ? static_cast<const void *>(&rx) : &rb) != nrd::Result::SUCCESS || nrd::GetComputeDispatches(*nr.inst, &one, 1, dd, dn) != nrd::Result::SUCCESS || !dn || dn > NRD_MAX) { nr.failed = true; logf("[denoiser] Refused its settings: our own takes its place."); return false; }
	const nrd::InstanceDesc &id = *nrd::GetInstanceDesc(*nr.inst); const auto &so = nrd::GetLibraryDesc()->spirvBindingOffsets; std::vector<uint32_t> block(dn); uint32_t n = 0;
	for (uint32_t i = 0; i < dn; ++i)
	{
		if (!i || !dd[i].constantBufferDataMatchesPreviousDispatch) ++n;
		block[i] = n - 1; if (dd[i].constantBufferData) memcpy(nr.up.p + (static_cast<uint64_t>(ring) * NRD_MAX + n - 1) * nr.stride, dd[i].constantBufferData, std::min(dd[i].constantBufferDataSize, nr.stride));
	}
	full_barrier(cb); const VkBufferCopy c{ static_cast<uint64_t>(ring) * NRD_MAX * nr.stride, 0, static_cast<uint64_t>(n) * nr.stride }; vkCmdCopyBuffer(cb, nr.up.b, nr.cb.b, 1, &c); full_barrier(cb);
	patch(n); full_barrier(cb);
	vkResetDescriptorPool(gpu.dev, nr.pool[ring], 0);
	for (uint32_t i = 0; i < dn; ++i)
	{
		const nrd::DispatchDesc &d = dd[i]; const nrd::PipelineDesc &p = id.pipelines[d.pipelineIndex]; VkDescriptorSet s[2] = {}; const VkDescriptorSetLayout ls[2] = { nr.l0[d.pipelineIndex], nr.l1[d.pipelineIndex] };
		auto da = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO); da.descriptorPool = nr.pool[ring]; da.descriptorSetCount = nr.split ? 2 : 1; da.pSetLayouts = ls;
		if (vkAllocateDescriptorSets(gpu.dev, &da, s) < 0) { nr.failed = true; logf("[denoiser] Out of descriptors: our own takes its place."); return false; }
		std::vector<VkWriteDescriptorSet> w; VkDescriptorImageInfo ii[64]; VkDescriptorBufferInfo bi{ nr.cb.b, static_cast<uint64_t>(block[i]) * nr.stride, nr.stride };
		const auto add = [&](VkDescriptorSet set, uint32_t b, VkDescriptorType t) -> VkWriteDescriptorSet & { auto x = vk_struct<VkWriteDescriptorSet>(VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET); x.dstSet = set; x.dstBinding = b; x.descriptorCount = 1; x.descriptorType = t; w.push_back(x); return w.back(); };
		add(s[0], so.constantBufferOffset + id.constantBufferRegisterIndex, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER).pBufferInfo = &bi;
		uint32_t at = 0;
		for (uint32_t j = 0; j < p.resourceRangesNum; ++j) for (uint32_t k = 0; k < p.resourceRanges[j].descriptorsNum && at < d.resourcesNum && at < 64; ++k, ++at)
		{
			const nrd::ResourceDesc &r = d.resources[at]; const gimg *t = nullptr; using R = nrd::ResourceType;
			switch (r.type)
			{
			case R::IN_MV: t = &nr.mv; break; case R::IN_NORMAL_ROUGHNESS: t = &nr.nr; break; case R::IN_VIEWZ: t = &nr.viewz; break;
			case R::IN_DIFF_RADIANCE_HITDIST: t = &nr.in_d; break; case R::IN_SPEC_RADIANCE_HITDIST: t = &nr.in_s; break; case R::OUT_DIFF_RADIANCE_HITDIST: t = &nr.out_d; break; case R::OUT_SPEC_RADIANCE_HITDIST: t = &nr.out_s; break;
			case R::TRANSIENT_POOL: t = &nr.trans[r.indexInPool]; break; case R::PERMANENT_POOL: t = &nr.perm[r.indexInPool]; break; default: break;
			}
			if (!t) { nr.failed = true; logf("[denoiser] Asked for an unknown image (%u): our own takes its place.", static_cast<uint32_t>(r.type)); return false; }
			const bool ro = p.resourceRanges[j].descriptorType == nrd::DescriptorType::TEXTURE; ii[at] = { nullptr, t->v, VK_IMAGE_LAYOUT_GENERAL };
			add(nr.split ? s[1] : s[0], (ro ? so.textureOffset : so.storageTextureAndBufferOffset) + id.resourcesBaseRegisterIndex + k, ro ? VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE : VK_DESCRIPTOR_TYPE_STORAGE_IMAGE).pImageInfo = &ii[at];
		}
		vkUpdateDescriptorSets(gpu.dev, static_cast<uint32_t>(w.size()), w.data(), 0, nullptr);
		if (nr.split && id.constantBufferAndSamplersSpaceIndex > id.resourcesSpaceIndex) std::swap(s[0], s[1]);
		vkCmdBindPipeline(cb, VK_PIPELINE_BIND_POINT_COMPUTE, nr.pipe[d.pipelineIndex]); vkCmdBindDescriptorSets(cb, VK_PIPELINE_BIND_POINT_COMPUTE, nr.lay[d.pipelineIndex], 0, nr.split ? 2 : 1, s, 0, nullptr);
		vkCmdDispatch(cb, d.gridWidth, d.gridHeight, 1); full_barrier(cb);
	}
	return true;
}
