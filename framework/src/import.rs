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

/// ReShade's number of a texture's format, as the library's. None: can't be used here.
pub fn format(number: u32) -> Option<wgpu::TextureFormat> {
    use wgpu::TextureFormat as F;
    Some(match number {
        10 => F::Rgba16Float,
        24 => F::Rgb10a2Unorm,
        28 | 27 => F::Rgba8Unorm,
        29 => F::Rgba8UnormSrgb,
        87 | 90 => F::Bgra8Unorm,
        91 => F::Bgra8UnormSrgb,
        // Depth, also where the game made it without a type to see it both ways.
        40 | 39 => F::Depth32Float,
        20 | 19 => F::Depth32FloatStencil8,
        45 | 44 => F::Depth24PlusStencil8,
        55 | 53 => F::Depth16Unorm,
        _ => return None,
    })
}
/// A texture of the game's: its picture, which must be in the state of a render target, or its depth, which must be
/// readable by shaders. Both are to be left that way (`Renderer::give_back`).
///
/// # Safety
/// `raw` is a VkImage or ID3D12Resource of the renderer's device, of this size and format, with one level, one layer and
/// one sample, in the state said above. It must outlive the work that uses it.
pub unsafe fn texture(r: &Renderer, raw: u64, (width, height): (u32, u32), format: wgpu::TextureFormat) -> Option<wgpu::Texture> {
    use wgpu::{TextureUsages as T, TextureUses as S};
    let far = format.is_depth_stencil_format();
    if format == wgpu::TextureFormat::Depth32FloatStencil8 && !r.device.features().contains(wgpu::Features::DEPTH32FLOAT_STENCIL8) {
        return None;
    }
    let size = wgpu::Extent3d { width, height, depth_or_array_layers: 1 };
    let dimension = wgpu::TextureDimension::D2;
    let usage = if far { T::TEXTURE_BINDING } else { T::RENDER_ATTACHMENT | T::COPY_SRC };
    let desc = wgpu::TextureDescriptor { label: None, size, mip_level_count: 1, sample_count: 1, dimension, format, usage, view_formats: &[], texture_binding_view_dimension: None };
    let state = if far { S::RESOURCE } else { S::COLOR_TARGET };
    // SAFETY: the caller's promise.
    unsafe {
        if let Some(d) = r.device.as_hal::<hal::api::Vulkan>() {
            use ash::vk::{self, Handle};
            let uses = if far { S::RESOURCE } else { S::COLOR_TARGET | S::COPY_SRC };
            let inner = hal::TextureDescriptor {
                label: None, size, mip_level_count: 1, sample_count: 1, dimension, format, usage: uses, memory_flags: hal::MemoryFlags::empty(), texture_binding_view_dimension: None, view_formats: vec![],
            };
            let t = d.texture_from_raw(vk::Image::from_raw(raw), &inner, Some(Box::new(|| ())), hal::vulkan::TextureMemory::External);
            drop(d);
            return Some(r.device.create_texture_from_hal::<hal::api::Vulkan>(t, &desc, state, true));
        }
        #[cfg(windows)]
        if r.device.as_hal::<hal::api::Dx12>().is_some() {
            use windows::{Win32::Graphics::Direct3D12::ID3D12Resource, core::Interface};
            let raw = raw as *mut std::ffi::c_void;
            let t = hal::dx12::Device::texture_from_raw(ID3D12Resource::from_raw_borrowed(&raw)?.clone(), format, dimension, size, 1, 1, None);
            return Some(r.device.create_texture_from_hal::<hal::api::Dx12>(t, &desc, state, true));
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
