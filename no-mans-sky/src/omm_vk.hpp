// VK_EXT_opacity_micromap: what src/gen/vk_rt.h only names. Written after the Vulkan specification (1.3, extension revision 2).
// An opacity micromap says, for small triangles inside each triangle of a mesh, whether a texture cuts them away: rays then only ask the texture where it's unsure.
#pragma once
typedef struct VkMicromapEXT_T *VkMicromapEXT;
enum VkMicromapTypeEXT : int32_t { VK_MICROMAP_TYPE_OPACITY_MICROMAP_EXT = 0 };
enum : uint32_t { VK_BUILD_MICROMAP_PREFER_FAST_TRACE_BIT_EXT = 1, VK_BUILD_MICROMAP_MODE_BUILD_EXT = 0, VK_OPACITY_MICROMAP_FORMAT_4_STATE_EXT = 2 };
enum : uint32_t { OMM_INSTANCE_FORCE_2_STATE = 0x10, OMM_INSTANCE_DISABLE = 0x20 };
struct VkMicromapUsageEXT { uint32_t count, subdivisionLevel, format; };
struct VkMicromapBuildInfoEXT
{
	VkStructureType sType; const void *pNext; VkMicromapTypeEXT type; VkFlags flags; uint32_t mode; VkMicromapEXT dstMicromap;
	uint32_t usageCountsCount; const VkMicromapUsageEXT *pUsageCounts; const VkMicromapUsageEXT *const *ppUsageCounts;
	VkDeviceOrHostAddressConstKHR data; VkDeviceOrHostAddressKHR scratchData; VkDeviceOrHostAddressConstKHR triangleArray; VkDeviceSize triangleArrayStride;
};
struct VkMicromapCreateInfoEXT { VkStructureType sType; const void *pNext; VkFlags createFlags; VkBuffer buffer; VkDeviceSize offset, size; VkMicromapTypeEXT type; VkDeviceAddress deviceAddress; };
struct VkMicromapBuildSizesInfoEXT { VkStructureType sType; const void *pNext; VkDeviceSize micromapSize, buildScratchSize; VkBool32 discardable; };
struct VkMicromapTriangleEXT { uint32_t dataOffset; uint16_t subdivisionLevel, format; };
struct VkAccelerationStructureTrianglesOpacityMicromapEXT
{
	VkStructureType sType; void *pNext; VkIndexType indexType; VkDeviceOrHostAddressConstKHR indexBuffer; VkDeviceSize indexStride; uint32_t baseTriangle;
	uint32_t usageCountsCount; const VkMicromapUsageEXT *pUsageCounts; const VkMicromapUsageEXT *const *ppUsageCounts; VkMicromapEXT micromap;
};
static_assert(sizeof(VkMicromapTriangleEXT) == 8 && sizeof(VkMicromapBuildInfoEXT) == 96 && sizeof(VkAccelerationStructureTrianglesOpacityMicromapEXT) == 72);
static struct
{
	VkResult (__stdcall *create)(VkDevice, const VkMicromapCreateInfoEXT *, const VkAllocationCallbacks *, VkMicromapEXT *);
	void (__stdcall *destroy)(VkDevice, VkMicromapEXT, const VkAllocationCallbacks *);
	void (__stdcall *build)(VkCommandBuffer, uint32_t, const VkMicromapBuildInfoEXT *);
	void (__stdcall *sizes)(VkDevice, VkAccelerationStructureBuildTypeKHR, const VkMicromapBuildInfoEXT *, VkMicromapBuildSizesInfoEXT *);
} vkomm;
static bool vkomm_load(VkDevice d)
{
	vkomm = {}; const auto get = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(g_vk_lib, "vkGetDeviceProcAddr")); if (!get) return false;
	vkomm.create = reinterpret_cast<decltype(vkomm.create)>(get(d, "vkCreateMicromapEXT")); vkomm.destroy = reinterpret_cast<decltype(vkomm.destroy)>(get(d, "vkDestroyMicromapEXT"));
	vkomm.build = reinterpret_cast<decltype(vkomm.build)>(get(d, "vkCmdBuildMicromapsEXT")); vkomm.sizes = reinterpret_cast<decltype(vkomm.sizes)>(get(d, "vkGetMicromapBuildSizesEXT"));
	if (vkomm.create && vkomm.destroy && vkomm.build && vkomm.sizes) return true;
	vkomm = {}; return false;
}
