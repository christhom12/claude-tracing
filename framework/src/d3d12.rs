//! The renderer on the game's own Direct3D 12 device. Ray tracing needs nothing special there: a device can do what its
//! card can do.
use crate::device::{describe, features, request};
use crate::render::{FEATURES, Renderer};
use std::ffi::c_void;
use wgpu::hal::api::Dx12;
use windows::Win32::Graphics::Direct3D12::{ID3D12CommandQueue, ID3D12Device};
use windows::core::Interface;

/// # Safety
/// `device` and `queue` are the game's ID3D12Device and one of its drawing queues.
pub unsafe fn attach(device: *mut c_void, queue: *mut c_void, dxc: Option<String>) -> Result<(Renderer, String), String> {
    // Our own references: the game's stay as they are.
    let (device, queue) = unsafe { (ID3D12Device::from_raw_borrowed(&device).cloned(), ID3D12CommandQueue::from_raw_borrowed(&queue).cloned()) };
    let (device, queue) = (device.ok_or("no device")?, queue.ok_or("no queue")?);
    let card = unsafe { device.GetAdapterLuid() };
    let instance = wgpu::Instance::new(wgpu::InstanceDescriptor { backends: wgpu::Backends::DX12, ..describe(dxc) });
    for adapter in pollster::block_on(instance.enumerate_adapters(wgpu::Backends::DX12)) {
        let Some(hal) = (unsafe { adapter.as_hal::<Dx12>() }) else { continue };
        if !unsafe { hal.raw_adapter().GetDesc2() }.is_ok_and(|d| d.AdapterLuid == card) {
            continue;
        }
        let info = adapter.get_info();
        let name = format!("{} (Direct3D 12, driver {})", info.name, info.driver_info);
        if !adapter.features().contains(FEATURES) {
            return Err(format!("{name} has no ray queries, or dxcompiler.dll (1.8 or newer) isn't next to the add-on"));
        }
        let limits = adapter.limits();
        let asked = features(adapter.features());
        let open = unsafe { hal.device_from_raw(device, queue, asked, &limits, &wgpu::MemoryHints::MemoryUsage) }.map_err(|e| e.to_string())?;
        drop(hal);
        let (device, queue) = unsafe { adapter.create_device_from_hal(open, &request(asked, limits)) }.map_err(|e| e.to_string())?;
        return Ok((Renderer::new(device, queue), name));
    }
    Err("the game's card wasn't found among the Direct3D 12 cards".into())
}
