//! Ray tracing in the game's own Vulkan device.
//!
//! Vulkan only gives what was asked for when the device was made, and no game here asks for ray queries. So the game's
//! request is widened on its way to the driver (`widen`; hook.rs brings it here), and later the renderer is put on that
//! device (`attach`). What the game asked for stays exactly as it was, and its structures are put back afterwards.
use crate::device::request;
use crate::render::{FEATURES, Renderer};
use ash::{ext, khr, vk};
use std::ffi::{CStr, CString, c_char, c_void};
use std::mem::offset_of;
use std::sync::{RwLock, atomic::{AtomicU32, Ordering::Relaxed}};
use wgpu::hal::vulkan as hal;

#[derive(Clone)]
pub struct Loader {
    entry: ash::Entry,
    pub instance: vk::Instance,
}
// Games can make several instances one after the other, and even load Vulkan anew for them: always the newest.
static LOOK_UP: RwLock<Option<vk::PFN_vkGetInstanceProcAddr>> = RwLock::new(None);
static LOOK_UP_DEVICE: RwLock<Option<vk::PFN_vkGetDeviceProcAddr>> = RwLock::new(None);
/// `vkSomething` for `vkSomethingKHR` and the other way round.
fn other_name(name: &CStr) -> Option<CString> {
    let n = name.to_bytes();
    CString::new(n.strip_suffix(b"KHR").map_or_else(|| [n, b"KHR"].concat(), <[u8]>::to_vec)).ok()
}
/// The graphics library goes by the driver's version. The game may have asked for an older one, and then functions exist
/// under one name only: the plain one, or the one of the extension they came from. A missing one would end the game.
unsafe extern "system" fn look_up(instance: vk::Instance, name: *const c_char) -> vk::PFN_vkVoidFunction {
    let get = (*LOOK_UP.read().ok()?)?;
    // SAFETY: the loader's own function, with the caller's arguments.
    unsafe {
        let name = CStr::from_ptr(name);
        let found = get(instance, name.as_ptr()).or_else(|| get(instance, other_name(name)?.as_ptr()));
        if name == c"vkGetPhysicalDeviceProperties" {
            *PROPERTIES.write().ok()? = Some(std::mem::transmute::<unsafe extern "system" fn(), vk::PFN_vkGetPhysicalDeviceProperties>(found?));
            return Some(std::mem::transmute::<vk::PFN_vkGetPhysicalDeviceProperties, unsafe extern "system" fn()>(properties));
        }
        if name.to_bytes().starts_with(b"vkGetPhysicalDeviceProperties2") {
            *PROPERTIES_2.write().ok()? = Some(std::mem::transmute::<unsafe extern "system" fn(), vk::PFN_vkGetPhysicalDeviceProperties2>(found?));
            return Some(std::mem::transmute::<vk::PFN_vkGetPhysicalDeviceProperties2, unsafe extern "system" fn()>(properties_2));
        }
        if name == c"vkGetDeviceProcAddr" {
            *LOOK_UP_DEVICE.write().ok()? = Some(std::mem::transmute::<unsafe extern "system" fn(), vk::PFN_vkGetDeviceProcAddr>(found?));
            return Some(std::mem::transmute::<vk::PFN_vkGetDeviceProcAddr, unsafe extern "system" fn()>(look_up_device));
        }
        found
    }
}
unsafe extern "system" fn look_up_device(device: vk::Device, name: *const c_char) -> vk::PFN_vkVoidFunction {
    let get = (*LOOK_UP_DEVICE.read().ok()?)?;
    // SAFETY: as above.
    unsafe { get(device, name).or_else(|| get(device, other_name(CStr::from_ptr(name))?.as_ptr())) }
}
/// The Vulkan version the game's device was made for. The library goes by what the driver could do, so it is told this.
static VERSION: AtomicU32 = AtomicU32::new(vk::API_VERSION_1_1);
static PROPERTIES: RwLock<Option<vk::PFN_vkGetPhysicalDeviceProperties>> = RwLock::new(None);
static PROPERTIES_2: RwLock<Option<vk::PFN_vkGetPhysicalDeviceProperties2>> = RwLock::new(None);
unsafe extern "system" fn properties(card: vk::PhysicalDevice, out: *mut vk::PhysicalDeviceProperties) {
    if let Some(get) = PROPERTIES.read().ok().and_then(|p| *p) {
        // SAFETY: the loader's own function, with the caller's arguments.
        unsafe {
            get(card, out);
            (*out).api_version = (*out).api_version.min(VERSION.load(Relaxed));
        }
    }
}
unsafe extern "system" fn properties_2(card: vk::PhysicalDevice, out: *mut vk::PhysicalDeviceProperties2<'_>) {
    if let Some(get) = PROPERTIES_2.read().ok().and_then(|p| *p) {
        // SAFETY: as above.
        unsafe {
            get(card, out);
            (*out).properties.api_version = (*out).properties.api_version.min(VERSION.load(Relaxed));
        }
    }
}
impl Loader {
    /// # Safety
    /// `get` is `vkGetInstanceProcAddr` of the loader that made `instance`.
    pub unsafe fn new(get: vk::PFN_vkGetInstanceProcAddr, instance: vk::Instance) -> Self {
        *LOOK_UP.write().unwrap_or_else(|e| e.into_inner()) = Some(get);
        // SAFETY: `look_up` behaves as the loader's.
        Self { entry: unsafe { ash::Entry::from_static_fn(ash::StaticFn { get_instance_proc_addr: look_up }) }, instance }
    }
}
/// What `attach` needs to know about the device.
#[derive(Clone)]
pub struct Widened {
    pub physical: vk::PhysicalDevice,
    extensions: Vec<&'static CStr>,
    pub family: u32,
    version: u32,
}

fn library(l: &Loader, version: u32) -> Result<hal::Instance, String> {
    VERSION.store(version, Relaxed);
    // SAFETY: the instance is the game's and outlives this; the callback keeps wgpu from destroying it.
    unsafe {
        let raw = ash::Instance::load(l.entry.static_fn(), l.instance);
        hal::Instance::from_raw(
            l.entry.clone(), raw, version, 0, None, vec![khr::get_physical_device_properties2::NAME], wgpu::InstanceFlags::empty(),
            Default::default(), false, wgpu::wgt::VulkanSwapchainKind::Native, None, Some(Box::new(|| ())),
        )
    }
    .map_err(|e| e.to_string())
}

// ---- feature structures: a header of 16 bytes, then nothing but switches of 4 bytes ----------------------------------
struct Known {
    kind: vk::StructureType,
    switches: usize,
    /// Vulkan 1.1 to 1.3 gather many of them in one structure, and a device may be given only one of the two forms.
    home: Option<(vk::StructureType, usize)>,
}
macro_rules! known {
    ($($kind:ident $t:ident .. $last:ident $(in $home:ident $h:ident.$first:ident)?;)*) => { &[$(Known {
        kind: vk::StructureType::$kind, switches: (offset_of!(vk::$t, $last) - 16) / 4 + 1,
        home: known!(@home $($home $h.$first)?),
    }),*] };
    (@home) => { None };
    (@home $home:ident $h:ident.$first:ident) => { Some((vk::StructureType::$home, (offset_of!(vk::$h, $first) - 16) / 4)) };
}
static KNOWN: &[Known] = known! {
    PHYSICAL_DEVICE_ACCELERATION_STRUCTURE_FEATURES_KHR PhysicalDeviceAccelerationStructureFeaturesKHR .. descriptor_binding_acceleration_structure_update_after_bind;
    PHYSICAL_DEVICE_RAY_QUERY_FEATURES_KHR PhysicalDeviceRayQueryFeaturesKHR .. ray_query;
    PHYSICAL_DEVICE_BUFFER_DEVICE_ADDRESS_FEATURES PhysicalDeviceBufferDeviceAddressFeatures .. buffer_device_address_multi_device
        in PHYSICAL_DEVICE_VULKAN_1_2_FEATURES PhysicalDeviceVulkan12Features.buffer_device_address;
    PHYSICAL_DEVICE_TIMELINE_SEMAPHORE_FEATURES PhysicalDeviceTimelineSemaphoreFeatures .. timeline_semaphore
        in PHYSICAL_DEVICE_VULKAN_1_2_FEATURES PhysicalDeviceVulkan12Features.timeline_semaphore;
    PHYSICAL_DEVICE_DESCRIPTOR_INDEXING_FEATURES PhysicalDeviceDescriptorIndexingFeatures .. runtime_descriptor_array
        in PHYSICAL_DEVICE_VULKAN_1_2_FEATURES PhysicalDeviceVulkan12Features.shader_input_attachment_array_dynamic_indexing;
    PHYSICAL_DEVICE_SHADER_FLOAT16_INT8_FEATURES PhysicalDeviceShaderFloat16Int8Features .. shader_int8
        in PHYSICAL_DEVICE_VULKAN_1_2_FEATURES PhysicalDeviceVulkan12Features.shader_float16;
    PHYSICAL_DEVICE_VULKAN_MEMORY_MODEL_FEATURES PhysicalDeviceVulkanMemoryModelFeatures .. vulkan_memory_model_availability_visibility_chains
        in PHYSICAL_DEVICE_VULKAN_1_2_FEATURES PhysicalDeviceVulkan12Features.vulkan_memory_model;
    PHYSICAL_DEVICE_ZERO_INITIALIZE_WORKGROUP_MEMORY_FEATURES PhysicalDeviceZeroInitializeWorkgroupMemoryFeatures .. shader_zero_initialize_workgroup_memory
        in PHYSICAL_DEVICE_VULKAN_1_3_FEATURES PhysicalDeviceVulkan13Features.shader_zero_initialize_workgroup_memory;
    PHYSICAL_DEVICE_MAINTENANCE_4_FEATURES PhysicalDeviceMaintenance4Features .. maintenance4
        in PHYSICAL_DEVICE_VULKAN_1_3_FEATURES PhysicalDeviceVulkan13Features.maintenance4;
    PHYSICAL_DEVICE_SHADER_INTEGER_DOT_PRODUCT_FEATURES PhysicalDeviceShaderIntegerDotProductFeatures .. shader_integer_dot_product
        in PHYSICAL_DEVICE_VULKAN_1_3_FEATURES PhysicalDeviceVulkan13Features.shader_integer_dot_product;
    PHYSICAL_DEVICE_SUBGROUP_SIZE_CONTROL_FEATURES PhysicalDeviceSubgroupSizeControlFeatures .. compute_full_subgroups
        in PHYSICAL_DEVICE_VULKAN_1_3_FEATURES PhysicalDeviceVulkan13Features.subgroup_size_control;
};

type Header = vk::BaseOutStructure<'static>;
/// SAFETY: `p` starts a valid chain.
unsafe fn find(mut p: *mut Header, kind: vk::StructureType) -> Option<*mut Header> {
    while let Some(h) = unsafe { p.as_ref() } {
        if h.s_type == kind {
            return Some(p);
        }
        p = h.p_next;
    }
    None
}
fn switch(p: *mut Header, i: usize) -> *mut vk::Bool32 {
    p.cast::<vk::Bool32>().wrapping_add(4 + i)
}

/// Makes the device with `create`, asking for ray queries too if the card has them. If that is refused, or can't be,
/// the game gets exactly what it asked for, and the reason is returned beside it.
///
/// # Safety
/// `info` is a valid request for a device of `physical`, which belongs to `loader.instance`.
pub unsafe fn widen(
    loader: &Loader, physical: vk::PhysicalDevice, info: *const vk::DeviceCreateInfo, mut create: impl FnMut(*const vk::DeviceCreateInfo) -> vk::Result,
) -> (vk::Result, Result<Widened, String>) {
    let game = unsafe { &*info };
    // Which version did the game ask for? Only the gathered structures prove a newer one. Without them 1.1 is always right:
    // what came later is then used by way of extensions.
    let chain = game.p_next as *mut Header;
    let holds = |kind| unsafe { find(chain, kind) }.is_some();
    let version = if holds(vk::StructureType::PHYSICAL_DEVICE_VULKAN_1_3_FEATURES) {
        vk::API_VERSION_1_3
    } else if holds(vk::StructureType::PHYSICAL_DEVICE_VULKAN_1_2_FEATURES) {
        vk::API_VERSION_1_2
    } else {
        vk::API_VERSION_1_1
    };
    let exposed = match library(loader, version).map(|l| l.expose_adapter(physical)) {
        Ok(Some(e)) if e.features.contains(FEATURES) => e,
        Ok(_) => return (create(info), Err("the card or its driver has no ray queries".into())),
        Err(e) => return (create(info), Err(e)),
    };
    let slice = |p: *const *const c_char, n: u32| if p.is_null() { &[] } else { unsafe { std::slice::from_raw_parts(p, n as usize) } };
    let mut names = slice(game.pp_enabled_extension_names, game.enabled_extension_count).to_vec();
    let has = |names: &[*const c_char], e: &CStr| names.iter().any(|n| unsafe { CStr::from_ptr(*n) } == e);
    let mut extensions = exposed.adapter.required_device_extensions(FEATURES);
    // Left out: checks the game would pay for without having asked, and what only matters to showing pictures.
    const NOT: [&CStr; 5] = [ext::robustness2::NAME, ext::image_robustness::NAME, khr::swapchain::NAME, khr::swapchain_mutable_format::NAME, khr::incremental_present::NAME];
    extensions.retain(|e| !NOT.contains(e) || has(&names, e));
    // A game made for Vulkan 1.1 needs these as extensions; one that uses the gathered structures has them built in.
    if version < vk::API_VERSION_1_2 {
        // SAFETY: the game's instance and card.
        let there = unsafe { ash::Instance::load(loader.entry.static_fn(), loader.instance).enumerate_device_extension_properties(physical) }.unwrap_or_default();
        for e in [khr::timeline_semaphore::NAME, khr::buffer_device_address::NAME, khr::spirv_1_4::NAME, khr::shader_float_controls::NAME, ext::descriptor_indexing::NAME] {
            if !extensions.contains(&e) && there.iter().any(|x| x.extension_name_as_c_str() == Ok(e)) {
                extensions.push(e);
            }
        }
    }
    for e in &extensions {
        if !has(&names, e) {
            names.push(e.as_ptr());
        }
    }

    let mut features = exposed.adapter.physical_device_features(&extensions, FEATURES);
    let ours = features.add_to_device_create(vk::DeviceCreateInfo::default());
    let mut my = *game;
    let mut undo: Vec<(*mut vk::Bool32, vk::Bool32)> = vec![];
    let mut on = |p: *mut vk::Bool32| unsafe {
        if *p == 0 {
            undo.push((p, *p));
            *p = 1;
        }
    };
    let mut next = ours.p_next as *mut Header;
    while let Some(h) = unsafe { next.as_mut() } {
        let (at, following) = (next, h.p_next);
        next = following;
        let Some(k) = KNOWN.iter().find(|k| k.kind == h.s_type) else { continue };
        let wanted: Vec<usize> = (0..k.switches).filter(|&i| unsafe { *switch(at, i) } != 0).collect();
        if wanted.is_empty() {
            continue;
        }
        if let Some(g) = unsafe { find(chain, k.kind) } {
            wanted.iter().for_each(|&i| on(switch(g, i)));
        } else if let Some((g, first)) = k.home.and_then(|(kind, first)| Some((unsafe { find(chain, kind) }?, first))) {
            wanted.iter().for_each(|&i| on(switch(g, first + i)));
        } else {
            h.p_next = my.p_next as *mut Header;
            my.p_next = at as *const c_void;
        }
    }
    // The oldest features have a place of their own.
    const OLD: usize = size_of::<vk::PhysicalDeviceFeatures>() / 4;
    const ROBUST: usize = offset_of!(vk::PhysicalDeviceFeatures, robust_buffer_access) / 4;
    let mut old = unsafe { game.p_enabled_features.as_ref() }.copied().unwrap_or_default();
    let place = match unsafe { find(chain, vk::StructureType::PHYSICAL_DEVICE_FEATURES_2) } {
        Some(f) => switch(f, 0),
        None => {
            my.p_enabled_features = &old;
            (&raw mut old).cast()
        }
    };
    let want = ours.p_enabled_features.cast::<vk::Bool32>();
    (0..OLD).filter(|&i| i != ROBUST && unsafe { *want.add(i) } != 0).for_each(|i| on(place.wrapping_add(i)));

    (my.enabled_extension_count, my.pp_enabled_extension_names) = (names.len() as u32, names.as_ptr());
    let result = create(&my);
    for (p, v) in undo {
        unsafe { *p = v };
    }
    if result != vk::Result::SUCCESS {
        return (create(info), Err(format!("the driver refused the device with ray tracing ({result:?}), so the game got the one it asked for")));
    }
    // The queue the game draws with: the first that can.
    // SAFETY: as above.
    let families = unsafe { ash::Instance::load(loader.entry.static_fn(), loader.instance).get_physical_device_queue_family_properties(physical) };
    let queues = unsafe { std::slice::from_raw_parts(game.p_queue_create_infos, game.queue_create_info_count as usize) };
    let family = queues.iter().map(|q| q.queue_family_index).find(|&f| families[f as usize].queue_flags.contains(vk::QueueFlags::GRAPHICS));
    (result, family.map(|family| Widened { physical, extensions, family, version }).ok_or("the game has no queue that draws".into()))
}

/// Puts the renderer on the game's device. Nothing of the game's is destroyed with it.
///
/// # Safety
/// `device` was made by `widen` with this `loader`, and outlives the renderer. Work is only submitted while the game
/// doesn't use its first drawing queue.
pub unsafe fn attach(loader: &Loader, w: &Widened, device: vk::Device) -> Result<(Renderer, String), String> {
    let library = library(loader, w.version)?;
    let exposed = library.expose_adapter(w.physical).ok_or("the card is gone")?;
    let limits = exposed.capabilities.limits.clone();
    let asked = crate::device::features(exposed.features);
    let name = format!("{} (Vulkan, driver {})", exposed.info.name, exposed.info.driver_info);
    unsafe {
        let raw = ash::Device::load(ash::Instance::load(loader.entry.static_fn(), loader.instance).fp_v1_0(), device);
        let open = exposed.adapter
            .device_from_raw(raw, Some(Box::new(|| ())), &w.extensions, asked, &limits, &wgpu::MemoryHints::MemoryUsage, w.family, 0)
            .map_err(|e| e.to_string())?;
        let instance = wgpu::Instance::from_hal::<wgpu::hal::api::Vulkan>(library);
        let adapter = instance.create_adapter_from_hal(exposed);
        let (device, queue) = adapter.create_device_from_hal(open, &request(asked, limits)).map_err(|e| e.to_string())?;
        Ok((Renderer::new(device, queue), name))
    }
}
