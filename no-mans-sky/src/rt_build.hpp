// Builds acceleration structures with Vulkan itself. Not through ReShade 6.8: its Vulkan build_acceleration_structure leaves out the offsets into
// vertex, index and instance buffers, and takes the vertex count for the index count when the index offset is 0 (found by the ray test).
// The calls need a command list that ReShade knows: one of the game's, or own_list. ReShade's immediate list isn't registered with its own hooks and crashes.
// Several builds in one call: the driver then runs them side by side.
#pragma once
static struct { VkDevice dev; PFN_vkGetAccelerationStructureBuildSizesKHR sizes; PFN_vkCmdBuildAccelerationStructuresKHR build; PFN_vkGetBufferDeviceAddress address; } vkrt;

static thread_local bool g_own_build = false;   // keeps our builds out of "the game builds ray tracing scenes"

static bool vkrt_load(device *dev)
{
	const VkDevice d = reinterpret_cast<VkDevice>(dev->get_native());
	if (vkrt.dev == d) return vkrt.sizes && vkrt.build && vkrt.address;
	const auto get = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(g_vk_lib, "vkGetDeviceProcAddr"));
	vkrt = { d, reinterpret_cast<PFN_vkGetAccelerationStructureBuildSizesKHR>(get(d, "vkGetAccelerationStructureBuildSizesKHR")),
		reinterpret_cast<PFN_vkCmdBuildAccelerationStructuresKHR>(get(d, "vkCmdBuildAccelerationStructuresKHR")), reinterpret_cast<PFN_vkGetBufferDeviceAddress>(get(d, "vkGetBufferDeviceAddress")) };
	return vkrt.sizes && vkrt.build && vkrt.address;
}
static uint64_t buffer_address(resource r)
{
	auto info = vk_struct<VkBufferDeviceAddressInfo>(VK_STRUCTURE_TYPE_BUFFER_DEVICE_ADDRESS_INFO); info.buffer = reinterpret_cast<VkBuffer>(r.handle);
	return vkrt.address(vkrt.dev, &info);
}
// What one structure is made of: triangles, or (geometryType instances) the scene.
struct as_input { VkAccelerationStructureGeometryKHR g; uint32_t count; bool top; VkFlags flags; };
static as_input as_mesh(uint64_t vertices, uint32_t n_vertices, uint32_t stride, VkFormat f, uint64_t indices, uint32_t n_indices, VkIndexType it, bool opaque)
{
	as_input r{}; r.g = vk_struct<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
	r.g.geometryType = VK_GEOMETRY_TYPE_TRIANGLES_KHR; r.g.flags = opaque ? VK_GEOMETRY_OPAQUE_BIT_KHR : 0;
	auto &t = r.g.geometry.triangles; t = vk_struct<VkAccelerationStructureGeometryTrianglesDataKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_TRIANGLES_DATA_KHR);
	t.vertexFormat = f; t.vertexData.deviceAddress = vertices; t.vertexStride = stride; t.maxVertex = n_vertices - 1; t.indexType = it; t.indexData.deviceAddress = indices;
	r.count = n_indices / 3; r.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
	return r;
}
static as_input as_scene(uint64_t instances, uint32_t n)
{
	as_input r{}; r.g = vk_struct<VkAccelerationStructureGeometryKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_KHR);
	r.g.geometryType = VK_GEOMETRY_TYPE_INSTANCES_KHR; r.top = true;
	auto &t = r.g.geometry.instances; t = vk_struct<VkAccelerationStructureGeometryInstancesDataKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_GEOMETRY_INSTANCES_DATA_KHR);
	t.data.deviceAddress = instances; r.count = n; r.flags = VK_BUILD_ACCELERATION_STRUCTURE_PREFER_FAST_TRACE_BIT_KHR;
	return r;
}
static VkAccelerationStructureBuildGeometryInfoKHR as_info(const as_input &in)
{
	auto b = vk_struct<VkAccelerationStructureBuildGeometryInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_GEOMETRY_INFO_KHR);
	b.type = in.top ? VK_ACCELERATION_STRUCTURE_TYPE_TOP_LEVEL_KHR : VK_ACCELERATION_STRUCTURE_TYPE_BOTTOM_LEVEL_KHR;
	b.flags = in.flags; b.geometryCount = 1; b.pGeometries = &in.g;
	return b;
}
static VkAccelerationStructureBuildSizesInfoKHR as_sizes(const as_input &in)
{
	auto s = vk_struct<VkAccelerationStructureBuildSizesInfoKHR>(VK_STRUCTURE_TYPE_ACCELERATION_STRUCTURE_BUILD_SIZES_INFO_KHR);
	const auto b = as_info(in);
	vkrt.sizes(vkrt.dev, VK_ACCELERATION_STRUCTURE_BUILD_TYPE_DEVICE_KHR, &b, &in.count, &s);
	return s;
}
struct as_job { const as_input *in; resource_view dest; uint64_t scratch; };   // scratch: an address, aligned here
static void as_build(VkCommandBuffer cl, const std::vector<as_job> &jobs)
{
	std::vector<VkAccelerationStructureBuildGeometryInfoKHR> b; std::vector<VkAccelerationStructureBuildRangeInfoKHR> r(jobs.size()); std::vector<const VkAccelerationStructureBuildRangeInfoKHR *> rp;
	for (size_t i = 0; i < jobs.size(); ++i)
	{
		const uint64_t al = g_rt.scratch_align;
		b.push_back(as_info(*jobs[i].in)); b.back().dstAccelerationStructure = reinterpret_cast<VkAccelerationStructureKHR>(jobs[i].dest.handle);
		b.back().scratchData.deviceAddress = (jobs[i].scratch + al - 1) / al * al;
		r[i].primitiveCount = jobs[i].in->count; rp.push_back(&r[i]);
	}
	g_own_build = true;
	vkrt.build(cl, static_cast<uint32_t>(b.size()), b.data(), rp.data());
	g_own_build = false;
}
// A command list of our own, for work that isn't part of the game's frame. Only on the queue the game presents with, inside its present.
struct own_list
{
	VkCommandPool pool = nullptr; VkCommandBuffer cb = nullptr; VkQueue queue = nullptr;
	PFN_vkGetDeviceProcAddr get = nullptr;
	template <class F> F fn(const char *n) const { return reinterpret_cast<F>(get(vkrt.dev, n)); }
	bool begin(command_queue *q)
	{
		get = reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(g_vk_lib, "vkGetDeviceProcAddr"));
		queue = reinterpret_cast<VkQueue>(q->get_native());
		auto pc = vk_struct<VkCommandPoolCreateInfo>(VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO); pc.queueFamilyIndex = g_rt.family; pc.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
		if (!(static_cast<uint32_t>(q->get_type()) & static_cast<uint32_t>(command_queue_type::graphics)) || fn<PFN_vkCreateCommandPool>("vkCreateCommandPool")(vkrt.dev, &pc, nullptr, &pool) < 0) return false;
		auto ai = vk_struct<VkCommandBufferAllocateInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO); ai.commandPool = pool; ai.commandBufferCount = 1;
		auto bi = vk_struct<VkCommandBufferBeginInfo>(VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO); bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
		return fn<PFN_vkAllocateCommandBuffers>("vkAllocateCommandBuffers")(vkrt.dev, &ai, &cb) >= 0 && fn<PFN_vkBeginCommandBuffer>("vkBeginCommandBuffer")(cb, &bi) >= 0;
	}
	// everything before is done, and its structures readable, before anything after
	void wait_builds() const
	{
		auto b = vk_struct<VkMemoryBarrier>(VK_STRUCTURE_TYPE_MEMORY_BARRIER);
		b.srcAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR; b.dstAccessMask = VK_ACCESS_ACCELERATION_STRUCTURE_READ_BIT_KHR | VK_ACCESS_ACCELERATION_STRUCTURE_WRITE_BIT_KHR;
		fn<PFN_vkCmdPipelineBarrier>("vkCmdPipelineBarrier")(cb, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR, VK_PIPELINE_STAGE_ACCELERATION_STRUCTURE_BUILD_BIT_KHR | VK_PIPELINE_STAGE_COMPUTE_SHADER_BIT, 0, 1, &b, 0, nullptr, 0, nullptr);
	}
	bool submit() const
	{
		auto si = vk_struct<VkSubmitInfo>(VK_STRUCTURE_TYPE_SUBMIT_INFO); si.commandBufferCount = 1; si.pCommandBuffers = &cb;
		return fn<PFN_vkEndCommandBuffer>("vkEndCommandBuffer")(cb) >= 0 && fn<PFN_vkQueueSubmit>("vkQueueSubmit")(queue, 1, &si, nullptr) >= 0;
	}
	void free() { if (pool) fn<PFN_vkDestroyCommandPool>("vkDestroyCommandPool")(vkrt.dev, pool, nullptr); pool = nullptr; cb = nullptr; }   // after a wait
};
