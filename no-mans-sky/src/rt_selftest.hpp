// Proof on the game's own device: builds two meshes' worth of scene in hardware acceleration structures, traces 64 rays, checks every answer.
// Instance 7 is a square in front that 16 rays must hit; instance 9 a large one behind for the other 48. Runs once, frees everything.
#pragma once
#include "gen/rt_test_spv.h"
#include "rt_build.hpp"

static std::string rt_selftest(command_queue *q)
{
	device *const dev = q->get_device();
	if (!dev->check_capability(device_caps::ray_tracing)) return "not run: ray tracing is off in this device";
	if (!vkrt_load(dev)) return "FAILED: the driver has no functions for it";
	std::vector<resource> res; std::vector<resource_view> views; pipeline_layout layout{}; pipeline pipe{}; own_list list;
	const auto buffer = [&](uint64_t size, memory_heap heap, resource_usage use, const void *data) -> resource
	{
		resource r{};
		if (!dev->create_resource(resource_desc(size, heap, use), nullptr, resource_usage::general, &r)) return {};
		res.push_back(r);
		if (void *p; data && dev->map_buffer_region(r, 0, size, map_access::write_only, &p)) { memcpy(p, data, size); dev->unmap_buffer_region(r); }
		return r;
	};
	const auto finish = [&](std::string s)
	{
		q->wait_idle();
		list.free();
		for (resource_view v : views) dev->destroy_resource_view(v);
		for (resource r : res) dev->destroy_resource(r);
		if (pipe.handle) dev->destroy_pipeline(pipe);
		if (layout.handle) dev->destroy_pipeline_layout(layout);
		return s;
	};
	const auto structure = [&](const as_input &in, resource_view &view, resource &store) -> resource
	{
		const auto size = as_sizes(in);
		store = buffer(size.accelerationStructureSize, memory_heap::default_, resource_usage::acceleration_structure, nullptr);
		if (!store.handle || !dev->create_resource_view(store, resource_usage::acceleration_structure, resource_view_desc(resource_view_type::acceleration_structure, format::unknown, 0, size.accelerationStructureSize), &view)) return {};
		views.push_back(view);
		return buffer(size.buildScratchSize + g_rt.scratch_align, memory_heap::default_, resource_usage::unordered_access, nullptr);
	};

	// 24 bytes of junk first: a mesh in the middle of a large buffer, like a game's
	const float vtx[6][3] = { { 9, 9, 9 }, { 9, 9, 9 }, { -0.5f, -0.5f, 0 }, { 0.5f, -0.5f, 0 }, { -0.5f, 0.5f, 0 }, { 0.5f, 0.5f, 0 } }; const uint16_t idx[8] = { 3, 3, 0, 1, 2, 2, 1, 3 };
	const resource vb = buffer(sizeof(vtx), memory_heap::upload, resource_usage::shader_resource_non_pixel, vtx), ib = buffer(sizeof(idx), memory_heap::upload, resource_usage::shader_resource_non_pixel, idx);
	if (!vb.handle || !ib.handle) return finish("FAILED: no memory for the mesh");
	const as_input mesh = as_mesh(buffer_address(vb) + 24, 4, 12, VK_FORMAT_R32G32B32_SFLOAT, buffer_address(ib) + 4, 6, VK_INDEX_TYPE_UINT16, true);
	resource_view blas{}, tlas{}; resource blas_mem{}, tlas_mem{};
	const resource s1 = structure(mesh, blas, blas_mem);
	if (!s1.handle) return finish("FAILED: no mesh structure");
	acceleration_structure_instance inst[2] = {};
	for (int i = 0; i < 2; ++i)
	{
		const float s = i ? 4.0f : 1.0f;
		inst[i].transform[0][0] = inst[i].transform[1][1] = inst[i].transform[2][2] = s;
		if (!i) { inst[i].transform[0][3] = -0.5f; inst[i].transform[1][3] = -0.5f; }
		inst[i].transform[2][3] = i ? 5.0f : 2.0f;
		inst[i].custom_index = i ? 9 : 7; inst[i].mask = 0xFF; inst[i].acceleration_structure_gpu_address = dev->get_resource_view_gpu_address(blas);
	}
	const resource is = buffer(sizeof(inst), memory_heap::upload, resource_usage::shader_resource_non_pixel, inst);
	if (!is.handle) return finish("FAILED: no memory for the scene");
	const as_input scene = as_scene(buffer_address(is), 2);
	const resource s2 = structure(scene, tlas, tlas_mem);
	const resource out = buffer(256, memory_heap::default_, resource_usage::unordered_access | resource_usage::copy_source, nullptr), back = buffer(256, memory_heap::readback, resource_usage::copy_dest, nullptr);
	if (!s2.handle || !out.handle || !back.handle) return finish("FAILED: no scene structure");

	const descriptor_range ranges[2] = { { 0, 0, 0, 1, shader_stage::compute, 1, descriptor_type::acceleration_structure }, { 1, 0, 0, 1, shader_stage::compute, 1, descriptor_type::shader_storage_buffer } };
	const pipeline_layout_param param(2, ranges);
	shader_desc sd{}; sd.code = spv_rt_test; sd.code_size = sizeof(spv_rt_test); sd.entry_point = "main";
	const pipeline_subobject so{ pipeline_subobject_type::compute_shader, 1, &sd };
	if (!dev->create_pipeline_layout(1, &param, &layout) || !dev->create_pipeline(layout, 1, &so, &pipe)) return finish("FAILED: the ray query shader was not accepted");
	descriptor_table table{};
	if (!dev->allocate_descriptor_table(layout, 0, &table)) return finish("FAILED: no descriptors");
	const buffer_range br{ out, 0, 256 };
	const descriptor_table_update up[2] = { { table, 0, 0, 1, descriptor_type::acceleration_structure, &tlas }, { table, 1, 0, 1, descriptor_type::shader_storage_buffer, &br } };
	dev->update_descriptor_tables(2, up);

	if (!list.begin(q)) return finish("FAILED: no command list on the queue the game presents with");
	as_build(list.cb, { { &mesh, blas, buffer_address(s1) } });
	list.wait_builds();
	as_build(list.cb, { { &scene, tlas, buffer_address(s2) } });
	list.wait_builds();
	if (!list.submit()) return finish("FAILED: the builds were not accepted");
	command_list *const cl = q->get_immediate_command_list();
	cl->barrier(tlas_mem, resource_usage::acceleration_structure, resource_usage::acceleration_structure | resource_usage::shader_resource_non_pixel);
	cl->bind_pipeline(pipeline_stage::all_compute, pipe);
	cl->bind_descriptor_tables(shader_stage::all_compute, layout, 0, 1, &table);
	cl->dispatch(1, 1, 1);
	cl->barrier(out, resource_usage::unordered_access, resource_usage::copy_source);
	cl->copy_buffer_region(out, 0, back, 0, 256);
	q->flush_immediate_command_list(); q->wait_idle();

	uint32_t got[64] = {}; void *p = nullptr;
	if (dev->map_buffer_region(back, 0, 256, map_access::read_only, &p)) { memcpy(got, p, 256); dev->unmap_buffer_region(back); }
	dev->free_descriptor_table(table);
	int right = 0, front = 0, behind = 0;
	for (int i = 0; i < 64; ++i)
	{
		const bool f = i % 8 < 4 && i / 8 < 4;
		right += got[i] == (f ? 7u : 9u) * 256 + 1; front += got[i] >> 8 == 7; behind += got[i] >> 8 == 9;
	}
	return finish(strf("%s: %d of 64 rays right (%d on the front mesh, %d behind it)", right == 64 ? "PASSED" : "FAILED", right, front, behind));
}
