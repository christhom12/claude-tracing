//! The game's own buffers and textures, for use by the renderer without a copy on the way and without owning them.
use crate::render::Renderer;
use wgpu::{BufferUsages, hal};

/// A buffer of the game's, to copy from.
///
/// # Safety
/// `raw` is a VkBuffer or ID3D12Resource of the renderer's device, at least `size` bytes long, that may be copied from. On
/// Vulkan the game must not destroy it before the work that uses it is done; on Direct3D 12 it is kept alive by itself.
pub unsafe fn buffer(r: &Renderer, raw: u64, size: u64) -> Option<wgpu::Buffer> {
    let desc = wgpu::BufferDescriptor { label: None, size, usage: BufferUsages::COPY_SRC, mapped_at_creation: false };
    // SAFETY: the caller's promise.
    unsafe {
        if r.device.as_hal::<hal::api::Vulkan>().is_some() {
            use ash::vk::{self, Handle};
            let b = hal::vulkan::Buffer::from_raw_externally_owned(vk::Buffer::from_raw(raw), Box::new(|| ()));
            return Some(r.device.create_buffer_from_hal::<hal::api::Vulkan>(b, &desc));
        }
        #[cfg(windows)]
        if r.device.as_hal::<hal::api::Dx12>().is_some() {
            use windows::{Win32::Graphics::Direct3D12::ID3D12Resource, core::Interface};
            let raw = raw as *mut std::ffi::c_void;
            let b = hal::dx12::Device::buffer_from_raw(ID3D12Resource::from_raw_borrowed(&raw)?.clone(), size, None);
            return Some(r.device.create_buffer_from_hal::<hal::api::Dx12>(b, &desc));
        }
    }
    None
}

/// Whatever the game wrote before is to be seen by what follows. The library doesn't know of the game's writes, and on
/// Vulkan would not wait for them. Direct3D 12 does this by itself between submissions.
/// To be handed in ahead of the work that reads what the game wrote, or after what the game is to read.
pub fn between(r: &Renderer) -> Option<wgpu::CommandBuffer> {
    let mut encoder = r.device.create_command_encoder(&Default::default());
    // SAFETY: a barrier alone in its list; the library keeps no state of it.
    unsafe {
        let Some(device) = r.device.as_hal::<hal::api::Vulkan>() else { return None };
        encoder.as_hal_mut::<hal::api::Vulkan, _, _>(|e| {
            use ash::vk;
            let Some(e) = e else { return };
            let all = [vk::MemoryBarrier::default().src_access_mask(vk::AccessFlags::MEMORY_WRITE).dst_access_mask(vk::AccessFlags::MEMORY_READ | vk::AccessFlags::MEMORY_WRITE)];
            device.raw_device().cmd_pipeline_barrier(e.raw_handle(), vk::PipelineStageFlags::ALL_COMMANDS, vk::PipelineStageFlags::ALL_COMMANDS, vk::DependencyFlags::empty(), &all, &[], &[]);
        });
    }
    Some(encoder.finish())
}
