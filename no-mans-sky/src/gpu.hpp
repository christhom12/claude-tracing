// Our own Vulkan work: memory, images, one descriptor layout for every pass, pipelines. Straight Vulkan, not ReShade's wrappers (see rt_build.hpp).
#pragma once
#include "gen/inst_spv.h"
#include "gen/origin_spv.h"
#include "gen/water_spv.h"
#include "gen/omm_spv.h"
#include "gen/skin_spv.h"
#include "gen/measure_spv.h"
#include "gen/trace_spv.h"
#include "gen/temporal_spv.h"
#include "gen/blur_spv.h"
#include "gen/apply_ao_spv.h"
#include "gen/apply_sun_spv.h"
#include "gen/lamp_KEEP_spv.h"
#include "gen/lamp_TRACE_spv.h"
#include "gen/lamp_APPLY_spv.h"
#include "gen/vol_MARCH_spv.h"
#include "gen/vol_TEMPORAL_spv.h"
#include "gen/vol_BLUR_spv.h"
#include "gen/vol_APPLY_spv.h"
#include "gen/plants_ADD_spv.h"
#include "gen/plants_EMIT_spv.h"
#include "gen/gi_STORE_spv.h"
#include "gen/gi_RESOLVE_spv.h"
#include "gen/gi_INITIAL_spv.h"
#include "gen/gi_TEMPORAL_spv.h"
#include "gen/gi_SPATIAL_spv.h"
#include "gen/gi_SHIFT_spv.h"
#include "gen/gi_COMBINE_spv.h"
#include "gen/gi_DUP_spv.h"
#include "gen/gi_REFLECT_spv.h"
#include "gen/gi_GATHER_spv.h"
#include "gen/gi_SMOOTH_spv.h"
#include "gen/gi_ADD_spv.h"
#include "gen/nrd_PREP_spv.h"
#include "gen/nrd_GUIDE_spv.h"
#include "gen/nrd_PATCH_spv.h"
#include "gen/nrd_UNPACK_spv.h"
#include "gen/nrd_RRIN_spv.h"
#include "gen/gi_SHINE_spv.h"
#include "gen/fog_FOG_spv.h"
#include "gen/fog_SHADE_spv.h"
#include "gen/fog_SMOKE_spv.h"
#include "gen/fog_CARRY_spv.h"
#include "gen/fog_CELLS__spv.h"
#include "gen/fog_ROWS_spv.h"
#include "gen/fog_SUM_spv.h"

static bool vk_load(VkDevice d)
{
	const auto get = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(g_vk_lib, "vkGetDeviceProcAddr"));
	if (!get) return false;
	// anew for every device: the functions belong to it
#define LOAD(f) f = reinterpret_cast<PFN_##f>(strstr(#f, "PhysicalDevice") || !strcmp(#f, "vkCreateDevice") || !strncmp(#f, "vkEnumerate", 11) ? nullptr : get(d, #f));
	VK_ALL(LOAD)
#undef LOAD
	vkGetPhysicalDeviceMemoryProperties = reinterpret_cast<PFN_vkGetPhysicalDeviceMemoryProperties>(GetProcAddress(g_vk_lib, "vkGetPhysicalDeviceMemoryProperties"));
	return vkCreateBuffer && vkCmdBuildAccelerationStructuresKHR && vkCreateAccelerationStructureKHR && vkGetAccelerationStructureDeviceAddressKHR && vkQueueSubmit && vkCreateFence && vkGetPhysicalDeviceMemoryProperties;
}

struct gbuf { VkBuffer b = nullptr; VkDeviceMemory m = nullptr; uint64_t addr = 0, size = 0; uint8_t *p = nullptr; };
struct gimg { VkImage i; VkDeviceMemory m; VkImageView v; };
static struct { VkDevice dev; VkPhysicalDevice pd; VkPhysicalDeviceMemoryProperties mem; uint64_t used; } gpu;

static int mem_type(uint32_t bits, VkFlags want, VkFlags like)
{
	for (int pass = 0; pass < 2; ++pass)
		for (uint32_t i = 0; i < gpu.mem.memoryTypeCount; ++i)
		{
			const VkFlags f = gpu.mem.memoryTypes[i].propertyFlags;
			if ((bits >> i & 1) && (f & want) == want && (pass || (f & like) == like)) return static_cast<int>(i);
		}
	return -1;
}
enum { MEM_GPU, MEM_UP, MEM_BACK };
static void buf_free(gbuf &r)
{
	if (r.b) vkDestroyBuffer(gpu.dev, r.b, nullptr);
	if (r.m) { vkFreeMemory(gpu.dev, r.m, nullptr); gpu.used -= r.size; }
	r = {};
}
static bool buf_make(gbuf &r, uint64_t size, int where, VkFlags usage)
{
	r = {}; r.size = size;
	auto ci = vk_struct<VkBufferCreateInfo>(VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO); ci.size = size;
	ci.usage = usage | VK_BUFFER_USAGE_STORAGE_BUFFER_BIT | VK_BUFFER_USAGE_TRANSFER_SRC_BIT | VK_BUFFER_USAGE_TRANSFER_DST_BIT | VK_BUFFER_USAGE_SHADER_DEVICE_ADDRESS_BIT;
	if (vkCreateBuffer(gpu.dev, &ci, nullptr, &r.b) < 0) { r = {}; return false; }
	VkMemoryRequirements q; vkGetBufferMemoryRequirements(gpu.dev, r.b, &q);
	auto fl = vk_struct<VkMemoryAllocateFlagsInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_FLAGS_INFO); fl.flags = VK_MEMORY_ALLOCATE_DEVICE_ADDRESS_BIT;
	auto ai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO); ai.pNext = &fl; ai.allocationSize = q.size;
	const VkFlags host = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
	const int t = where == MEM_GPU ? mem_type(q.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0) : mem_type(q.memoryTypeBits, host, where == MEM_BACK ? VK_MEMORY_PROPERTY_HOST_CACHED_BIT : 0);
	ai.memoryTypeIndex = static_cast<uint32_t>(std::max(t, 0));
	if (t < 0 || vkAllocateMemory(gpu.dev, &ai, nullptr, &r.m) < 0) { r.m = nullptr; buf_free(r); return false; }
	gpu.used += size;
	if (vkBindBufferMemory(gpu.dev, r.b, r.m, 0) < 0) { buf_free(r); return false; }
	if (where != MEM_GPU) { void *p = nullptr; if (vkMapMemory(gpu.dev, r.m, 0, VK_WHOLE_SIZE, 0, &p) < 0) { buf_free(r); return false; } r.p = static_cast<uint8_t *>(p); }
	auto bi = vk_struct<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO); bi.buffer = r.b; r.addr = vkGetBufferDeviceAddress(gpu.dev, &bi);
	return true;
}
static void img_free(gimg &r)
{
	if (r.v) vkDestroyImageView(gpu.dev, r.v, nullptr);
	if (r.i) vkDestroyImage(gpu.dev, r.i, nullptr);
	if (r.m) vkFreeMemory(gpu.dev, r.m, nullptr);
	r = {};
}
static bool img_make(gimg &r, uint32_t w, uint32_t h, VkFormat f)
{
	r = {};
	auto c = vk_struct<VkImageCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO); c.imageType = VK_IMAGE_TYPE_2D; c.format = f; c.extent = { w, h, 1 }; c.mipLevels = c.arrayLayers = 1; c.samples = VK_SAMPLE_COUNT_1_BIT;
	c.usage = VK_IMAGE_USAGE_STORAGE_BIT | VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT;
	if (vkCreateImage(gpu.dev, &c, nullptr, &r.i) < 0) { r.i = nullptr; return false; }
	VkMemoryRequirements q; vkGetImageMemoryRequirements(gpu.dev, r.i, &q);
	auto ai = vk_struct<VkMemoryAllocateInfo>(VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO); ai.allocationSize = q.size;
	const int t = mem_type(q.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0); ai.memoryTypeIndex = static_cast<uint32_t>(std::max(t, 0));
	if (t < 0 || vkAllocateMemory(gpu.dev, &ai, nullptr, &r.m) < 0) { r.m = nullptr; img_free(r); return false; }
	auto v = vk_struct<VkImageViewCreateInfo>(VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO); v.image = r.i; v.viewType = VK_IMAGE_VIEW_TYPE_2D; v.format = f;
	v.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT; v.subresourceRange.levelCount = v.subresourceRange.layerCount = 1;
	if (vkBindImageMemory(gpu.dev, r.i, r.m, 0) < 0 || vkCreateImageView(gpu.dev, &v, nullptr, &r.v) < 0) { r.v = nullptr; img_free(r); return false; }
	return true;
}

// Parts of large blocks: thousands of meshes would be too many allocations.
struct span { uint32_t block = ~0u; uint64_t off = 0, size = 0; explicit operator bool() const { return block != ~0u; } };
struct arena
{
	static constexpr uint64_t BLOCK = 64ull << 20;
	VkFlags usage = 0; struct blk { gbuf b; std::map<uint64_t, uint64_t> free; }; std::vector<blk> blocks;
	uint64_t used = 0;
	span get(uint64_t size, uint64_t limit)
	{
		size = (size + 255) & ~255ull;
		for (uint32_t i = 0; i < blocks.size(); ++i)
			for (auto it = blocks[i].free.begin(); it != blocks[i].free.end(); ++it)
				if (it->second >= size)
				{
					const uint64_t off = it->first, rest = it->second - size;
					blocks[i].free.erase(it);
					if (rest) blocks[i].free[off + size] = rest;
					used += size; return { i, off, size };
				}
		if (gpu.used + std::max(BLOCK, size) > limit) return {};
		blk b; if (!buf_make(b.b, std::max(BLOCK, size), MEM_GPU, usage)) return {};
		b.free[0] = b.b.size; blocks.push_back(std::move(b));
		return get(size, ~0ull);
	}
	void put(span &s)
	{
		if (!s) return;
		auto &f = blocks[s.block].free; used -= s.size;
		auto it = f.emplace(s.off, s.size).first;
		if (const auto n = std::next(it); n != f.end() && it->first + it->second == n->first) { it->second += n->second; f.erase(n); }
		if (it != f.begin()) { const auto p = std::prev(it); if (p->first + p->second == it->first) { p->second += it->second; f.erase(it); } }
		s = {};
	}
	uint64_t addr(const span &s) const { return blocks[s.block].b.addr + s.off; }
	VkBuffer buffer(const span &s) const { return blocks[s.block].b.b; }
	void clear() { for (blk &b : blocks) buf_free(b.b); blocks.clear(); used = 0; }
};

// ---- passes ----
enum pass_id { P_INST, P_SKIN, P_TRACE, P_TEMPORAL, P_BLUR, P_APPLY_AO, P_APPLY_SUN, P_LAMP_KEEP, P_LAMP_TRACE, P_LAMP_APPLY, P_VOL_MARCH, P_VOL_TEMPORAL, P_VOL_BLUR, P_VOL_APPLY, P_PLANT_ADD, P_PLANT_EMIT, P_GI_STORE, P_GI_RESOLVE, P_GI_INITIAL, P_GI_TEMPORAL, P_GI_SPATIAL, P_GI_SHIFT, P_GI_COMBINE, P_GI_DUP, P_GI_REFLECT, P_GI_GATHER, P_GI_SMOOTH, P_GI_ADD, P_NRD_PREP, P_NRD_GUIDE, P_NRD_PATCH, P_NRD_UNPACK, P_MEASURE, P_RR_IN, P_GI_SHINE, P_FOG, P_FOG_SHADE, P_SMOKE, P_GLOW_CARRY, P_GLOW_CELLS, P_GLOW_ROWS, P_GLOW_SUM, P_ORIGIN, P_WATER, P_OMM, P_COUNT };
static constexpr uint32_t RING = 8, SETS = 96, TIMES = 32, SLOT = 512, TEX_SLOTS = 4096;
static struct
{
	VkDescriptorSetLayout l0, l1; VkPipelineLayout layout; VkPipeline pipe[P_COUNT]; VkDescriptorPool pool, pool_tex; VkDescriptorSet sets[RING][SETS], tex_set; VkSampler lin; VkQueryPool time; float tick;
	bool ok;
} px;

enum time_id { T_SCENE, T_TRACE, T_LAMPS, T_AIR, T_GI, T_REFL, T_NOISE, T_FOG, T_SMOKE, T_GLOW, T_WATER, T_COUNT };
static float g_gpu_ms[T_COUNT]; static bool g_time_set[RING][T_COUNT];
static bool passes_make()
{
	px = {}; memset(g_time_set, 0, sizeof(g_time_set)); memset(g_gpu_ms, 0, sizeof(g_gpu_ms));
	std::vector<VkDescriptorSetLayoutBinding> b;
	const auto add = [&b](uint32_t i, VkDescriptorType t, uint32_t n = 1) { VkDescriptorSetLayoutBinding x{}; x.binding = i; x.descriptorType = t; x.descriptorCount = n; x.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT; b.push_back(x); };
	add(0, VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR); add(1, VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER);
	for (uint32_t i : { 2, 3, 4, 18, 19, 20, 21, 22, 23, 24, 25, 26, 34 }) add(i, VK_DESCRIPTOR_TYPE_STORAGE_BUFFER);
	for (uint32_t i = 5; i < 10; ++i) add(i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	for (uint32_t i = 27; i < 34; ++i) add(i, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE);
	for (uint32_t i = 10; i < 13; ++i) add(i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE);
	for (uint32_t i = 35; i < 40; ++i) add(i, VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, i < 38 ? 2 : i == 38 ? 3 : 1);
	add(40, VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE); add(17, VK_DESCRIPTOR_TYPE_SAMPLER);
	const std::vector<VkFlags> part(b.size(), VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT);
	auto fl = vk_struct<VkDescriptorSetLayoutBindingFlagsCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_BINDING_FLAGS_CREATE_INFO); fl.bindingCount = static_cast<uint32_t>(b.size()); fl.pBindingFlags = part.data();
	auto lc = vk_struct<VkDescriptorSetLayoutCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO); lc.pNext = &fl; lc.bindingCount = fl.bindingCount; lc.pBindings = b.data();
	if (vkCreateDescriptorSetLayout(gpu.dev, &lc, nullptr, &px.l0) < 0) return false;
	VkDescriptorSetLayoutBinding tb{}; tb.descriptorType = VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE; tb.descriptorCount = TEX_SLOTS; tb.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT;
	const VkFlags tf = VK_DESCRIPTOR_BINDING_PARTIALLY_BOUND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_AFTER_BIND_BIT | VK_DESCRIPTOR_BINDING_UPDATE_UNUSED_WHILE_PENDING_BIT;
	fl.bindingCount = 1; fl.pBindingFlags = &tf; lc.bindingCount = 1; lc.pBindings = &tb; lc.flags = VK_DESCRIPTOR_SET_LAYOUT_CREATE_UPDATE_AFTER_BIND_POOL_BIT;
	if (vkCreateDescriptorSetLayout(gpu.dev, &lc, nullptr, &px.l1) < 0) return false;
	const VkDescriptorSetLayout ls[2] = { px.l0, px.l1 };
	VkPushConstantRange pr{}; pr.stageFlags = VK_SHADER_STAGE_COMPUTE_BIT; pr.size = 64;
	auto pc = vk_struct<VkPipelineLayoutCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO); pc.setLayoutCount = 2; pc.pSetLayouts = ls; pc.pushConstantRangeCount = 1; pc.pPushConstantRanges = &pr;
	if (vkCreatePipelineLayout(gpu.dev, &pc, nullptr, &px.layout) < 0) return false;
	const struct { const void *p; size_t n; } code[P_COUNT] = { { spv_inst, sizeof(spv_inst) }, { spv_skin, sizeof(spv_skin) }, { spv_trace, sizeof(spv_trace) }, { spv_temporal, sizeof(spv_temporal) }, { spv_blur, sizeof(spv_blur) }, { spv_apply_ao, sizeof(spv_apply_ao) }, { spv_apply_sun, sizeof(spv_apply_sun) },
		{ spv_lamp_KEEP, sizeof(spv_lamp_KEEP) }, { spv_lamp_TRACE, sizeof(spv_lamp_TRACE) }, { spv_lamp_APPLY, sizeof(spv_lamp_APPLY) }, { spv_vol_MARCH, sizeof(spv_vol_MARCH) }, { spv_vol_TEMPORAL, sizeof(spv_vol_TEMPORAL) }, { spv_vol_BLUR, sizeof(spv_vol_BLUR) }, { spv_vol_APPLY, sizeof(spv_vol_APPLY) }, { spv_plants_ADD, sizeof(spv_plants_ADD) }, { spv_plants_EMIT, sizeof(spv_plants_EMIT) },
		{ spv_gi_STORE, sizeof(spv_gi_STORE) }, { spv_gi_RESOLVE, sizeof(spv_gi_RESOLVE) }, { spv_gi_INITIAL, sizeof(spv_gi_INITIAL) }, { spv_gi_TEMPORAL, sizeof(spv_gi_TEMPORAL) }, { spv_gi_SPATIAL, sizeof(spv_gi_SPATIAL) }, { spv_gi_SHIFT, sizeof(spv_gi_SHIFT) }, { spv_gi_COMBINE, sizeof(spv_gi_COMBINE) }, { spv_gi_DUP, sizeof(spv_gi_DUP) }, { spv_gi_REFLECT, sizeof(spv_gi_REFLECT) }, { spv_gi_GATHER, sizeof(spv_gi_GATHER) }, { spv_gi_SMOOTH, sizeof(spv_gi_SMOOTH) }, { spv_gi_ADD, sizeof(spv_gi_ADD) },
		{ spv_nrd_PREP, sizeof(spv_nrd_PREP) }, { spv_nrd_GUIDE, sizeof(spv_nrd_GUIDE) }, { spv_nrd_PATCH, sizeof(spv_nrd_PATCH) }, { spv_nrd_UNPACK, sizeof(spv_nrd_UNPACK) }, { spv_measure, sizeof(spv_measure) }, { spv_nrd_RRIN, sizeof(spv_nrd_RRIN) }, { spv_gi_SHINE, sizeof(spv_gi_SHINE) },
		{ spv_fog_FOG, sizeof(spv_fog_FOG) }, { spv_fog_SHADE, sizeof(spv_fog_SHADE) }, { spv_fog_SMOKE, sizeof(spv_fog_SMOKE) }, { spv_fog_CARRY, sizeof(spv_fog_CARRY) }, { spv_fog_CELLS_, sizeof(spv_fog_CELLS_) }, { spv_fog_ROWS, sizeof(spv_fog_ROWS) }, { spv_fog_SUM, sizeof(spv_fog_SUM) }, { spv_origin, sizeof(spv_origin) }, { spv_water, sizeof(spv_water) }, { spv_omm, sizeof(spv_omm) } };
	for (int i = 0; i < P_COUNT; ++i)
	{
		const std::vector<uint32_t> w(reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(code[i].p)), reinterpret_cast<const uint32_t *>(static_cast<const uint8_t *>(code[i].p) + code[i].n));
		auto mc = vk_struct<VkShaderModuleCreateInfo>(VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO); mc.codeSize = code[i].n; mc.pCode = w.data();
		VkShaderModule m; if (vkCreateShaderModule(gpu.dev, &mc, nullptr, &m) < 0) return false;
		auto cc = vk_struct<VkComputePipelineCreateInfo>(VK_STRUCTURE_TYPE_COMPUTE_PIPELINE_CREATE_INFO); cc.stage = vk_struct<VkPipelineShaderStageCreateInfo>(VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO);
		cc.stage.stage = VK_SHADER_STAGE_COMPUTE_BIT; cc.stage.module = m; cc.stage.pName = "main"; cc.layout = px.layout;
		const VkResult r = vkCreateComputePipelines(gpu.dev, nullptr, 1, &cc, nullptr, &px.pipe[i]);
		vkDestroyShaderModule(gpu.dev, m, nullptr);
		if (r < 0) { logf("[scene] Pass %d was not accepted (%d).", i, static_cast<int>(r)); return false; }
	}
	const uint32_t n = RING * SETS;
	const VkDescriptorPoolSize ps[6] = { { VK_DESCRIPTOR_TYPE_ACCELERATION_STRUCTURE_KHR, n }, { VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER, n }, { VK_DESCRIPTOR_TYPE_STORAGE_BUFFER, n * 13 }, { VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, n * 13 }, { VK_DESCRIPTOR_TYPE_STORAGE_IMAGE, n * 13 }, { VK_DESCRIPTOR_TYPE_SAMPLER, n } };
	auto dp = vk_struct<VkDescriptorPoolCreateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO); dp.maxSets = n; dp.poolSizeCount = 6; dp.pPoolSizes = ps;
	if (vkCreateDescriptorPool(gpu.dev, &dp, nullptr, &px.pool) < 0) return false;
	const VkDescriptorPoolSize pt{ VK_DESCRIPTOR_TYPE_SAMPLED_IMAGE, TEX_SLOTS }; dp.maxSets = 1; dp.poolSizeCount = 1; dp.pPoolSizes = &pt; dp.flags = VK_DESCRIPTOR_POOL_CREATE_UPDATE_AFTER_BIND_BIT;
	if (vkCreateDescriptorPool(gpu.dev, &dp, nullptr, &px.pool_tex) < 0) return false;
	auto da = vk_struct<VkDescriptorSetAllocateInfo>(VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO); da.descriptorPool = px.pool; da.descriptorSetCount = 1; da.pSetLayouts = &px.l0;
	for (auto &r : px.sets) for (VkDescriptorSet &s : r) if (vkAllocateDescriptorSets(gpu.dev, &da, &s) < 0) return false;
	da.descriptorPool = px.pool_tex; da.pSetLayouts = &px.l1; if (vkAllocateDescriptorSets(gpu.dev, &da, &px.tex_set) < 0) return false;
	auto smp = vk_struct<VkSamplerCreateInfo>(VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO); smp.magFilter = smp.minFilter = VK_FILTER_LINEAR; smp.maxLod = 16;   // repeats by default
	// what it costs on the card
	const auto props = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties>(GetProcAddress(g_vk_lib, "vkGetPhysicalDeviceProperties")); VkPhysicalDeviceProperties pp{}; if (props) props(gpu.pd, &pp); px.tick = pp.limits.timestampPeriod;
	auto qp = vk_struct<VkQueryPoolCreateInfo>(VK_STRUCTURE_TYPE_QUERY_POOL_CREATE_INFO); qp.queryType = VK_QUERY_TYPE_TIMESTAMP; qp.queryCount = RING * TIMES;
	if (px.tick <= 0 || vkCreateQueryPool(gpu.dev, &qp, nullptr, &px.time) < 0) px.time = nullptr;
	return px.ok = vkCreateSampler(gpu.dev, &smp, nullptr, &px.lin) >= 0;
}
static void passes_free()
{
	for (VkPipeline &p : px.pipe) if (p) vkDestroyPipeline(gpu.dev, p, nullptr);
	if (px.layout) vkDestroyPipelineLayout(gpu.dev, px.layout, nullptr);
	if (px.pool) vkDestroyDescriptorPool(gpu.dev, px.pool, nullptr);
	if (px.pool_tex) vkDestroyDescriptorPool(gpu.dev, px.pool_tex, nullptr);
	if (px.l0) vkDestroyDescriptorSetLayout(gpu.dev, px.l0, nullptr);
	if (px.l1) vkDestroyDescriptorSetLayout(gpu.dev, px.l1, nullptr);
	if (px.time) vkDestroyQueryPool(gpu.dev, px.time, nullptr);
	if (px.lin) vkDestroySampler(gpu.dev, px.lin, nullptr);
	px = {};
}
static void full_barrier(VkCommandBuffer cb)
{
	auto b = vk_struct<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
	b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
	vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
}
static void img_barrier(VkCommandBuffer cb, VkImage i, VkImageLayout from, VkImageLayout to)
{
	auto b = vk_struct<VkImageMemoryBarrier>(VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER);
	b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT; b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT; b.oldLayout = from; b.newLayout = to;
	b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED; b.image = i; b.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, VK_REMAINING_MIP_LEVELS, 0, VK_REMAINING_ARRAY_LAYERS };
	vkCmdPipelineBarrier(cb, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, nullptr, 0, nullptr, 1, &b);
}

// Times on the card: a start and an end per part, read when the slot comes round again.
static void time_begin(VkCommandBuffer cb, uint32_t ring, int what)
{
	if (!px.time) return;
	const uint32_t q = ring * TIMES + what * 2; uint64_t v[2];
	if (g_time_set[ring][what] && vkGetQueryPoolResults(gpu.dev, px.time, q, 2, 16, v, 8, VK_QUERY_RESULT_64_BIT) == VK_SUCCESS && v[1] > v[0]) g_gpu_ms[what] = g_gpu_ms[what] * 0.95f + 0.05f * static_cast<float>(v[1] - v[0]) * px.tick * 1e-6f;
	vkCmdResetQueryPool(cb, px.time, q, 2); vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, px.time, q); g_time_set[ring][what] = true;
}
static void time_end(VkCommandBuffer cb, uint32_t ring, int what) { if (px.time) vkCmdWriteTimestamp(cb, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, px.time, ring * TIMES + what * 2 + 1); }
