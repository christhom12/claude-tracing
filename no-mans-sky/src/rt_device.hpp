// Switches hardware ray tracing on in the game's Vulkan device and says what the card can do.
// No Man's Sky doesn't ask for it, and Vulkan only gives what was asked for when the device was made. ReShade has no event there, but it loads
// add-ons while the game makes its instance, so before the device: vkCreateDevice of the loader (vulkan-1.dll) is led through rt_create_device.
//   * Only what the card reports as supported is added. If the driver still refuses, the game gets exactly what it asked for.
//   * The hook goes when the add-on is unloaded: games make a device and drop it first, ReShade unloads add-ons then (that crashed FC6).
//   * Decisions follow what a card reports. Its name only tells generations apart that report the same.
#pragma once
#include "gen/vk_rt.h"
#include <algorithm>
#include <cctype>
#include <mutex>
#include <string>
#include <vector>

enum gpu_gen { GEN_UNKNOWN, GEN_NV_OLD, GEN_RTX20, GEN_RTX30, GEN_RTX40, GEN_RTX50, GEN_AMD_OLD, GEN_RX6000, GEN_RX7000, GEN_RX9000, GEN_ARC };
struct rt_caps_t
{
	gpu_gen gen = GEN_UNKNOWN; uint32_t vendor = 0; std::string name;
	bool device_ok = false;        // the device was made with ray tracing by us or by the game
	bool accel = false, query = false, pipeline = false, position_fetch = false, reorder = false, reorder_real = false, micromap = false, maintenance1 = false, textures = false;
	VkPhysicalDevice pd = nullptr;
	bool spheres = false, clusters = false, partitioned = false, coop_vector = false, coop_matrix = false;      // reported only
	uint32_t family = 0;           // the queue family the game draws with
	uint32_t scratch_align = 256, max_instances = 0; uint32_t wave_min = 0, wave_max = 0;
};
static rt_caps_t g_rt;

static const char *gen_name(gpu_gen g)
{
	static const char *const n[] = { "unknown", "GeForce before RTX", "GeForce RTX 20", "GeForce RTX 30", "GeForce RTX 40", "GeForce RTX 50", "Radeon before RX 6000", "Radeon RX 6000 (RDNA 2)", "Radeon RX 7000 (RDNA 3)", "Radeon RX 9000 (RDNA 4)", "Intel Arc" };
	return n[g];
}
// "NVIDIA GeForce RTX 5080" -> 50; workstation and laptop names that don't fit fall back on what the card reports
static gpu_gen gen_of(const rt_caps_t &c)
{
	std::string n = c.name; std::transform(n.begin(), n.end(), n.begin(), [](unsigned char x) { return static_cast<char>(std::toupper(x)); });
	const auto number_after = [&n](const char *key) { const size_t p = n.find(key); return p == std::string::npos ? 0 : atoi(n.c_str() + p + strlen(key)); };
	if (c.vendor == 0x10de)
	{
		if (!c.accel || !c.query) return GEN_NV_OLD;
		const int x = number_after("GEFORCE RTX ") / 1000;
		if (x >= 5) return GEN_RTX50;
		if (x >= 2) return static_cast<gpu_gen>(GEN_RTX20 + x - 2);
		return c.spheres ? GEN_RTX50 : c.reorder_real ? GEN_RTX40 : GEN_RTX30;
	}
	if (c.vendor == 0x1002)
	{
		if (!c.accel || !c.query) return GEN_AMD_OLD;
		const int x = number_after("RX ") / 1000;
		if (x >= 9) return GEN_RX9000;
		if (x >= 7) return GEN_RX7000;
		return x == 6 ? GEN_RX6000 : c.coop_matrix ? GEN_RX7000 : GEN_RX6000;
	}
	return c.vendor == 0x8086 && c.accel ? GEN_ARC : GEN_UNKNOWN;
}
// What the path tracer is going to start with on this card. Every one of these stays an option.
struct rt_profile { const char *rays, *foliage, *upscaler, *denoiser; int light_candidates; };
static rt_profile profile_of(const rt_caps_t &c)
{
	const bool rtx = c.gen >= GEN_RTX20 && c.gen <= GEN_RTX50;
	return {
		!c.query ? "none, the card can't" : c.reorder_real && c.pipeline ? "ray pipelines with shader execution reordering" : "ray queries in compute shaders",
		c.micromap && c.gen >= GEN_RTX40 ? "opacity micromaps" : "any-hit alpha tests",
		rtx ? "DLSS" : "FSR",
		c.gen == GEN_RTX20 || c.gen == GEN_RTX30 || c.gen >= GEN_RTX40 && rtx ? "DLSS Ray Reconstruction" : c.gen == GEN_RX9000 ? "FSR Ray Regeneration or RELAX" : "RELAX",
		c.gen == GEN_RX6000 || c.gen == GEN_RX7000 || c.gen == GEN_ARC || c.gen == GEN_UNKNOWN ? 2 : 4 };
}

template <class T> static T vk_struct(VkStructureType t) { T s{}; s.sType = t; return s; }
static VkBaseOutStructure *chain_find(const void *p, VkStructureType t)
{
	for (auto s = static_cast<VkBaseOutStructure *>(const_cast<void *>(p)); s; s = s->pNext) if (s->sType == t) return s;
	return nullptr;
}

// ---- the hook: the first 14 bytes of the function become a jump, and are put back while it is called ----
// The Xbox version brings its own vulkan-1.dll, so there can be two in the process: each gets a hook.
static std::recursive_mutex g_hook_m;
struct vk_hook { HMODULE lib; uint8_t *at; uint8_t old[14], jump[14]; PFN_vkCreateDevice fn; };
static vk_hook g_hooks[2] = {};
static HMODULE g_vk_lib = nullptr;     // the loader the game's device came from
static bool hook_write(vk_hook &h, const uint8_t *b)
{
	DWORD old = 0;
	if (!VirtualProtect(h.at, 14, PAGE_EXECUTE_READWRITE, &old)) return false;
	memcpy(h.at, b, 14);
	VirtualProtect(h.at, 14, old, &old);
	FlushInstructionCache(GetCurrentProcess(), h.at, 14);
	return true;
}

static VkResult rt_create_with(const vk_hook &h, VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *al, VkDevice *out)
{
	const HMODULE lib = h.lib;
	const auto props2 = reinterpret_cast<PFN_vkGetPhysicalDeviceProperties2>(GetProcAddress(lib, "vkGetPhysicalDeviceProperties2"));
	const auto feats2 = reinterpret_cast<PFN_vkGetPhysicalDeviceFeatures2>(GetProcAddress(lib, "vkGetPhysicalDeviceFeatures2"));
	const auto families = reinterpret_cast<PFN_vkGetPhysicalDeviceQueueFamilyProperties>(GetProcAddress(lib, "vkGetPhysicalDeviceQueueFamilyProperties"));
	const auto enum_ext = reinterpret_cast<PFN_vkEnumerateDeviceExtensionProperties>(GetProcAddress(lib, "vkEnumerateDeviceExtensionProperties"));
	bool presents = false;
	for (uint32_t i = 0; i < ci->enabledExtensionCount; ++i) presents |= !strcmp(ci->ppEnabledExtensionNames[i], "VK_KHR_swapchain");
	if (!presents || !props2 || !feats2 || !enum_ext || !families) return h.fn(pd, ci, al, out);

	uint32_t n = 0; enum_ext(pd, nullptr, &n, nullptr);
	std::vector<VkExtensionProperties> exts(n); enum_ext(pd, nullptr, &n, exts.data());
	const auto has = [&exts](const char *name) { return std::any_of(exts.begin(), exts.end(), [name](const VkExtensionProperties &e) { return !strcmp(e.extensionName, name); }); };

	// what the card can do; a structure is only asked for if its extension is there
	auto f_as = vk_struct<VkPhysicalDeviceAccelerationStructureFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR);
	auto f_rq = vk_struct<VkPhysicalDeviceRayQueryFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR);
	auto f_rp = vk_struct<VkPhysicalDeviceRayTracingPipelineFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_PIPELINE_FEATURES_KHR);
	auto f_ad = vk_struct<VkPhysicalDeviceBufferDeviceAddressFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES);
	auto f_pf = vk_struct<VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_POSITION_FETCH_FEATURES_KHR);
	auto f_re = vk_struct<VkPhysicalDeviceRayTracingInvocationReorderFeaturesNV>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_FEATURES_NV);
	auto f_mm = vk_struct<VkPhysicalDeviceOpacityMicromapFeaturesEXT>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_OPACITY_MICROMAP_FEATURES_EXT);
	auto f_m1 = vk_struct<VkPhysicalDeviceRayTracingMaintenance1FeaturesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_MAINTENANCE_1_FEATURES_KHR);
	auto f_di = vk_struct<VkPhysicalDeviceDescriptorIndexingFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES);
	auto f2 = vk_struct<VkPhysicalDeviceFeatures2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2);
	struct part { const char *ext; VkBaseOutStructure *s; };
	const auto base = [](auto &s) { return reinterpret_cast<VkBaseOutStructure *>(&s); };
	const part parts[] = { { "VK_KHR_acceleration_structure", base(f_as) }, { "VK_KHR_ray_query", base(f_rq) }, { "VK_KHR_ray_tracing_pipeline", base(f_rp) }, { "VK_KHR_buffer_device_address", base(f_ad) },
		{ "VK_KHR_ray_tracing_position_fetch", base(f_pf) }, { "VK_NV_ray_tracing_invocation_reorder", base(f_re) }, { "VK_EXT_opacity_micromap", base(f_mm) }, { "VK_KHR_ray_tracing_maintenance1", base(f_m1) } };
	for (const part &p : parts) if (has(p.ext)) { p.s->pNext = static_cast<VkBaseOutStructure *>(f2.pNext); f2.pNext = p.s; }
	f_di.pNext = f2.pNext; f2.pNext = &f_di;
	feats2(pd, &f2);
	const VkPhysicalDeviceFeatures f2_can = f2.features;

	auto p2 = vk_struct<VkPhysicalDeviceProperties2>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_PROPERTIES_2);
	auto p_as = vk_struct<VkPhysicalDeviceAccelerationStructurePropertiesKHR>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_PROPERTIES_KHR);
	auto p_re = vk_struct<VkPhysicalDeviceRayTracingInvocationReorderPropertiesNV>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_RAY_TRACING_INVOCATION_REORDER_PROPERTIES_NV);
	auto p_wv = vk_struct<VkPhysicalDeviceSubgroupSizeControlProperties>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_PROPERTIES);
	if (has("VK_KHR_acceleration_structure")) { p_as.pNext = p2.pNext; p2.pNext = &p_as; }
	if (has("VK_NV_ray_tracing_invocation_reorder")) { p_re.pNext = p2.pNext; p2.pNext = &p_re; }
	if (has("VK_EXT_subgroup_size_control")) { p_wv.pNext = p2.pNext; p2.pNext = &p_wv; }
	props2(pd, &p2);

	rt_caps_t c;
	c.vendor = p2.properties.vendorID; c.name = p2.properties.deviceName;
	const bool v12 = p2.properties.apiVersion >= (1u << 22 | 2u << 12);
	c.accel = v12 && f_as.accelerationStructure && f_ad.bufferDeviceAddress && has("VK_KHR_deferred_host_operations");
	c.query = c.accel && f_rq.rayQuery; c.pipeline = c.accel && f_rp.rayTracingPipeline;
	c.position_fetch = c.accel && f_pf.rayTracingPositionFetch; c.reorder = c.pipeline && f_re.rayTracingInvocationReorder;
	c.reorder_real = c.reorder && p_re.rayTracingInvocationReorderReorderingHint == VK_RAY_TRACING_INVOCATION_REORDER_MODE_REORDER_NV;
	c.micromap = c.accel && f_mm.micromap; c.maintenance1 = c.accel && f_m1.rayTracingMaintenance1;
	c.spheres = has("VK_NV_ray_tracing_linear_swept_spheres"); c.clusters = has("VK_NV_cluster_acceleration_structure"); c.partitioned = has("VK_NV_partitioned_acceleration_structure");
	c.coop_vector = has("VK_NV_cooperative_vector"); c.coop_matrix = has("VK_KHR_cooperative_matrix");
	if (p_as.minAccelerationStructureScratchOffsetAlignment) c.scratch_align = p_as.minAccelerationStructureScratchOffsetAlignment;
	c.max_instances = static_cast<uint32_t>(std::min<uint64_t>(p_as.maxInstanceCount, UINT32_MAX)); c.wave_min = p_wv.minSubgroupSize; c.wave_max = p_wv.maxSubgroupSize;
	c.gen = gen_of(c);
	uint32_t nf = 0; families(pd, &nf, nullptr);
	std::vector<VkQueueFamilyProperties> fam(nf); families(pd, &nf, fam.data());
	for (uint32_t i = ci->queueCreateInfoCount; i-- > 0; ) if (fam[ci->pQueueCreateInfos[i].queueFamilyIndex].queueFlags & VK_QUEUE_GRAPHICS_BIT) c.family = ci->pQueueCreateInfos[i].queueFamilyIndex;

	logf("[rt] %s: %s. Wave size %u to %u.", c.name.c_str(), gen_name(c.gen), c.wave_min, c.wave_max);
	logf("[rt] Hardware ray tracing: acceleration structures %d, ray queries %d, ray pipelines %d, position fetch %d, reordering %s, opacity micromaps %d, up to %u instances.",
		c.accel, c.query, c.pipeline, c.position_fetch, c.reorder_real ? "in hardware" : c.reorder ? "accepted but without effect" : "no", c.micromap, c.max_instances);
	logf("[rt] Also there, not used yet: swept spheres %d, cluster structures %d, partitioned scenes %d, cooperative vectors %d, cooperative matrices %d.", c.spheres, c.clusters, c.partitioned, c.coop_vector, c.coop_matrix);
	const rt_profile pr = profile_of(c);
	logf("[rt] Planned start values for this card: %s; leaves by %s; %s; %s; %d light candidates.", pr.rays, pr.foliage, pr.upscaler, pr.denoiser, pr.light_candidates);
	if (!cfg.enable_rt || !c.accel || !c.query || !c.pipeline)   // ReShade only looks for ray tracing if pipelines are on
	{
		logf("[rt] Not added to the game's device: %s.", cfg.enable_rt ? "the card or its driver can't" : "switched off in the settings");
		g_rt = c; return h.fn(pd, ci, al, out);
	}

	// only the parts that will be used
	VkDeviceCreateInfo my = *ci;
	std::vector<const char *> names(ci->ppEnabledExtensionNames, ci->ppEnabledExtensionNames + ci->enabledExtensionCount);
	const auto add = [&names](const char *e) { for (const char *x : names) if (!strcmp(x, e)) return; names.push_back(e); };
	struct saved { VkBool32 *p; VkBool32 v; }; std::vector<saved> undo;
	const auto on = [&undo](VkBool32 &b) { if (!b) { undo.push_back({ &b, b }); b = 1u; } };
	const auto use = [&](auto &mine, VkBool32 std::remove_reference_t<decltype(mine)>::*flag)
	{
		using T = std::remove_reference_t<decltype(mine)>;
		if (VkBaseOutStructure *const game = chain_find(ci->pNext, mine.sType)) { on(reinterpret_cast<T *>(game)->*flag); return; }   // twice in a chain isn't allowed
		const VkStructureType t = mine.sType; mine = T{}; mine.sType = t; mine.*flag = 1u;
		mine.pNext = const_cast<void *>(my.pNext); my.pNext = &mine;
	};
	add("VK_KHR_deferred_host_operations"); add("VK_KHR_acceleration_structure"); add("VK_KHR_ray_query"); add("VK_KHR_ray_tracing_pipeline");
	use(f_as, &VkPhysicalDeviceAccelerationStructureFeaturesKHR::accelerationStructure);
	use(f_rq, &VkPhysicalDeviceRayQueryFeaturesKHR::rayQuery);
	use(f_rp, &VkPhysicalDeviceRayTracingPipelineFeaturesKHR::rayTracingPipeline);
	if (VkBaseOutStructure *const g12 = chain_find(ci->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)) on(reinterpret_cast<VkPhysicalDeviceVulkan12Features *>(g12)->bufferDeviceAddress);
	else use(f_ad, &VkPhysicalDeviceBufferDeviceAddressFeatures::bufferDeviceAddress);
	// for textures in rays (many at once, chosen by the hit) and for writing into the game's lighting
	VkPhysicalDeviceFeatures base_mine{};
	{
		const VkPhysicalDeviceFeatures &can = f2_can;
		auto *const g2 = reinterpret_cast<VkPhysicalDeviceFeatures2 *>(chain_find(ci->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2));
		VkPhysicalDeviceFeatures *f = g2 ? &g2->features : &base_mine;
		if (!g2) { if (ci->pEnabledFeatures) base_mine = *ci->pEnabledFeatures; my.pEnabledFeatures = &base_mine; }
		if (can.shaderInt64) on(f->shaderInt64);
		if (can.shaderStorageImageExtendedFormats) on(f->shaderStorageImageExtendedFormats);
		if (can.shaderStorageImageReadWithoutFormat) on(f->shaderStorageImageReadWithoutFormat);
		if (can.shaderStorageImageWriteWithoutFormat) on(f->shaderStorageImageWriteWithoutFormat);
		c.textures = can.shaderInt64 && can.shaderStorageImageReadWithoutFormat && can.shaderStorageImageWriteWithoutFormat && can.shaderStorageImageExtendedFormats && f_di.shaderSampledImageArrayNonUniformIndexing && f_di.descriptorBindingSampledImageUpdateAfterBind && f_di.descriptorBindingPartiallyBound && f_di.descriptorBindingUpdateUnusedWhilePending;
		if (c.textures)
		{
			if (auto *const v12f = reinterpret_cast<VkPhysicalDeviceVulkan12Features *>(chain_find(ci->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES)))
			{
				on(v12f->descriptorIndexing); on(v12f->shaderSampledImageArrayNonUniformIndexing); on(v12f->descriptorBindingSampledImageUpdateAfterBind); on(v12f->descriptorBindingPartiallyBound); on(v12f->descriptorBindingUpdateUnusedWhilePending);
			}
			else if (auto *const di = reinterpret_cast<VkPhysicalDeviceDescriptorIndexingFeatures *>(chain_find(ci->pNext, VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES)))
			{
				on(di->shaderSampledImageArrayNonUniformIndexing); on(di->descriptorBindingSampledImageUpdateAfterBind); on(di->descriptorBindingPartiallyBound); on(di->descriptorBindingUpdateUnusedWhilePending);
			}
			else
			{
				f_di = vk_struct<VkPhysicalDeviceDescriptorIndexingFeatures>(VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES);
				f_di.shaderSampledImageArrayNonUniformIndexing = f_di.descriptorBindingSampledImageUpdateAfterBind = f_di.descriptorBindingPartiallyBound = f_di.descriptorBindingUpdateUnusedWhilePending = 1u;
				f_di.pNext = const_cast<void *>(my.pNext); my.pNext = &f_di;
			}
		}
	}
	if (c.position_fetch) { add("VK_KHR_ray_tracing_position_fetch"); use(f_pf, &VkPhysicalDeviceRayTracingPositionFetchFeaturesKHR::rayTracingPositionFetch); }
	if (c.maintenance1) { add("VK_KHR_ray_tracing_maintenance1"); use(f_m1, &VkPhysicalDeviceRayTracingMaintenance1FeaturesKHR::rayTracingMaintenance1); }
	if (c.reorder_real) { add("VK_NV_ray_tracing_invocation_reorder"); use(f_re, &VkPhysicalDeviceRayTracingInvocationReorderFeaturesNV::rayTracingInvocationReorder); }
	if (c.micromap) { add("VK_EXT_opacity_micromap"); use(f_mm, &VkPhysicalDeviceOpacityMicromapFeaturesEXT::micromap); }
	if (c.vendor == 0x10DE) for (const char *e : { "VK_NVX_binary_import", "VK_NVX_image_view_handle", "VK_KHR_push_descriptor" }) if (has(e)) add(e);      // for DLSS Ray Reconstruction
	my.enabledExtensionCount = static_cast<uint32_t>(names.size()); my.ppEnabledExtensionNames = names.data();

	c.device_ok = true; c.pd = pd; g_rt = c;   // ReShade tells the add-on about the device before this returns
	const VkResult r = h.fn(pd, &my, al, out);
	for (const saved &u : undo) *u.p = u.v;
	if (r >= 0)
	{
		logf("[rt] Ray tracing is switched on in the game's device (%u extensions added).", my.enabledExtensionCount - ci->enabledExtensionCount);
		return r;
	}
	logf("[rt] The driver refused the device with ray tracing (%d). The game gets the one it asked for.", static_cast<int>(r));
	c.device_ok = false; g_rt = c;
	return h.fn(pd, ci, al, out);
}
template <int I> static VkResult __stdcall rt_create_device(VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *al, VkDevice *out)
{
	std::lock_guard<std::recursive_mutex> lock(g_hook_m);
	vk_hook &h = g_hooks[I];
	hook_write(h, h.old);
	g_vk_lib = h.lib;
	const VkResult r = rt_create_with(h, pd, ci, al, out);
	hook_write(h, h.jump);
	return r;
}
static void rt_hook_install()
{
	HMODULE mods[1024]; DWORD bytes = 0; int n = 0;
	if (!K32EnumProcessModules(GetCurrentProcess(), mods, sizeof(mods), &bytes)) return;
	const PFN_vkCreateDevice to[2] = { &rt_create_device<0>, &rt_create_device<1> };
	for (DWORD i = 0; i < std::min<DWORD>(bytes / sizeof(HMODULE), 1024) && n < 2; ++i)
	{
		wchar_t path[MAX_PATH] = {}; GetModuleFileNameW(mods[i], path, MAX_PATH);
		const wchar_t *const name = wcsrchr(path, L'\\');
		if (!name || _wcsicmp(name + 1, L"vulkan-1.dll")) continue;
		vk_hook &h = g_hooks[n];
		h.lib = mods[i]; h.at = reinterpret_cast<uint8_t *>(GetProcAddress(mods[i], "vkCreateDevice"));
		if (!h.at) continue;
		h.fn = reinterpret_cast<PFN_vkCreateDevice>(h.at);
		const uint8_t jmp[6] = { 0xFF, 0x25, 0, 0, 0, 0 };
		memcpy(h.old, h.at, 14); memcpy(h.jump, jmp, 6); memcpy(h.jump + 6, &to[n], 8);
		if (!hook_write(h, h.jump)) { h = {}; logf("[rt] vkCreateDevice could not be hooked in %ls.", path); continue; }
		logf("[rt] Vulkan loader: %ls", path);
		if (!g_vk_lib) g_vk_lib = h.lib;
		++n;
	}
	if (!n) logf("[rt] No Vulkan loader to hook: no ray tracing.");
}
static void rt_hook_remove()
{
	for (vk_hook &h : g_hooks) { if (h.at && !memcmp(h.at, h.jump, 14)) hook_write(h, h.old); h = {}; }
	g_vk_lib = nullptr;
}
