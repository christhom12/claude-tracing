//! What only exists on Windows, with this test in the part of the game: the way into `vkCreateDevice`, and a Direct3D 12
//! device that somebody else made.
#![cfg(windows)]
use claude_tracing::{d3d12, hook, render::Renderer};
use glam::Vec3;
use lab::*;
use windows::Win32::Graphics::{Direct3D::D3D_FEATURE_LEVEL_12_0, Direct3D12::*, Dxgi::*};
use windows::core::Interface;

/// Nothing is lost or made up: a white thing in white light can't be seen.
fn renders_right(r: &Renderer) {
    let s = Scene::dark(Vec3::new(0., 0., 4.), Vec3::ZERO).with(Mesh::default().ball(Vec3::ZERO, 1.), matt(Vec3::ONE)).sky(Vec3::ONE);
    let p = r.render(&s, &preset("Path tracing"), (32, 32), 32);
    let mean = p.iter().sum::<Vec3>() / p.len() as f32;
    assert_eq!(r.fault(), None);
    assert!((mean - Vec3::ONE).abs().max_element() < 0.01, "{mean}");
}

#[test]
fn on_the_games_direct3d_device() {
    unsafe {
        let factory: IDXGIFactory4 = CreateDXGIFactory2(Default::default()).unwrap();
        let card: IDXGIAdapter = factory.EnumWarpAdapter().unwrap();
        let mut device: Option<ID3D12Device> = None;
        D3D12CreateDevice(&card, D3D_FEATURE_LEVEL_12_0, &mut device).unwrap();
        let device = device.unwrap();
        let queue: ID3D12CommandQueue = device.CreateCommandQueue(&D3D12_COMMAND_QUEUE_DESC::default()).unwrap();
        for round in 0..2 {
            let (r, name) = d3d12::attach(device.as_raw(), queue.as_raw(), std::env::var("LAB_DXC").ok()).expect("a renderer");
            println!("round {round}: {name}");
            renders_right(&r);
        }
        // The game goes on with its device.
        let fence: ID3D12Fence = device.CreateFence(0, D3D12_FENCE_FLAG_NONE).unwrap();
        queue.Signal(&fence, 1).unwrap();
        assert!(device.GetDeviceRemovedReason().is_ok());
    }
}

/// Needs a Vulkan loader and driver beside it; the workflow brings Mesa's.
#[test]
fn through_the_hook_into_vulkan() {
    use ash::vk;
    if std::env::var("LAB_VULKAN").is_err() {
        println!("skipped: LAB_VULKAN isn't set");
        return;
    }
    unsafe {
        let entry = ash::Entry::load().expect("vulkan-1.dll");
        let app = vk::ApplicationInfo::default().api_version(vk::API_VERSION_1_1);
        for round in 0..2 {
            let instance = entry.create_instance(&vk::InstanceCreateInfo::default().application_info(&app), None).unwrap();
            assert!(hook::install());
            // As a game does it: the loader's exported functions, looked up by name.
            let card = instance.enumerate_physical_devices().unwrap()[0];
            let queues = [vk::DeviceQueueCreateInfo::default().queue_family_index(0).queue_priorities(&[1.0])];
            let device = instance.create_device(card, &vk::DeviceCreateInfo::default().queue_create_infos(&queues), None).unwrap();
            let (made, loader, w) = hook::made().expect("the hook saw the device, and could widen it");
            assert_eq!(made, device.handle());
            let (r, name) = claude_tracing::vulkan::attach(&loader, &w, made).expect("a renderer");
            println!("round {round}: {name}");
            renders_right(&r);
            drop(r);
            device.device_wait_idle().unwrap();
            device.destroy_device(None);
            hook::remove();
            assert!(hook::made().is_none());
            // Without the hook everything is as before.
            let plain = instance.create_device(card, &vk::DeviceCreateInfo::default().queue_create_infos(&queues), None).unwrap();
            plain.destroy_device(None);
            instance.destroy_instance(None);
        }
    }
}
