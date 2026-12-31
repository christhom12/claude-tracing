//! Where the renderer gets its device from: one of its own (tests, the PC check), or the game's.
use crate::render::{FEATURES, Renderer};

pub(crate) fn describe(dxc: Option<String>) -> wgpu::InstanceDescriptor {
    let mut d = wgpu::InstanceDescriptor::new_without_display_handle();
    if let Some(dxc_path) = dxc {
        d.backend_options.dx12.shader_compiler = wgpu::Dx12Compiler::DynamicDxc { dxc_path };
    }
    d
}
/// What is asked for on this card: what is needed, and what is useful where it exists.
pub(crate) fn features(there: wgpu::Features) -> wgpu::Features {
    FEATURES | (there & wgpu::Features::DEPTH32FLOAT_STENCIL8)
}
pub(crate) fn request(features: wgpu::Features, limits: wgpu::Limits) -> wgpu::DeviceDescriptor<'static> {
    wgpu::DeviceDescriptor {
        label: Some("Claude Tracing"),
        required_features: features,
        required_limits: limits,
        // SAFETY: the renderer keeps to wgpu's rules for ray queries: structures are built before they are used, and complete.
        experimental_features: unsafe { wgpu::ExperimentalFeatures::enabled() },
        ..Default::default()
    }
}

/// A device of its own. `software`: Microsoft's software card instead of the real one.
pub fn own(dx12: bool, software: bool, dxc: Option<String>) -> Result<(Renderer, String), String> {
    let instance = wgpu::Instance::new(wgpu::InstanceDescriptor { backends: if dx12 { wgpu::Backends::DX12 } else { wgpu::Backends::VULKAN }, ..describe(dxc) });
    let options = wgpu::RequestAdapterOptions { power_preference: wgpu::PowerPreference::HighPerformance, force_fallback_adapter: software, ..Default::default() };
    let adapter = pollster::block_on(instance.request_adapter(&options)).map_err(|e| e.to_string())?;
    let info = adapter.get_info();
    let name = format!("{} ({:?}, driver {})", info.name, info.backend, info.driver_info);
    if !adapter.features().contains(FEATURES) {
        return Err(format!("{name} has no ray queries"));
    }
    let (device, queue) = pollster::block_on(adapter.request_device(&request(features(adapter.features()), adapter.limits()))).map_err(|e| e.to_string())?;
    Ok((Renderer::new(device, queue), name))
}
