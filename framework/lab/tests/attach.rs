//! The renderer on a Vulkan device that somebody else made: this test plays the game, in the ways games make devices.
//! With VK_INSTANCE_LAYERS=VK_LAYER_KHRONOS_validation every call is checked, and any complaint fails the test.
use ash::{ext, khr, vk};
use claude_tracing::vulkan::{Loader, attach, widen};
use glam::Vec3;
use lab::*;
use std::ffi::{CStr, c_void};
use std::sync::Mutex;

static COMPLAINTS: Mutex<Vec<String>> = Mutex::new(vec![]);
unsafe extern "system" fn complain(_: vk::DebugUtilsMessageSeverityFlagsEXT, _: vk::DebugUtilsMessageTypeFlagsEXT, d: *const vk::DebugUtilsMessengerCallbackDataEXT<'_>, _: *mut c_void) -> vk::Bool32 {
    let text = unsafe { CStr::from_ptr((*d).p_message) }.to_string_lossy().into_owned();
    COMPLAINTS.lock().unwrap().push(text);
    0
}

struct Game {
    loader: Loader,
    instance: ash::Instance,
    debug: Option<(ext::debug_utils::Instance, vk::DebugUtilsMessengerEXT)>,
    physical: vk::PhysicalDevice,
    _entry: ash::Entry,
}
impl Game {
    fn new(version: u32) -> Self {
        unsafe {
            let entry = ash::Entry::load().expect("a Vulkan loader");
            let checked = std::env::var("VK_INSTANCE_LAYERS").is_ok_and(|v| v.contains("validation"));
            let extensions: Vec<_> = checked.then_some(ext::debug_utils::NAME.as_ptr()).into_iter().collect();
            let app = vk::ApplicationInfo::default().api_version(version);
            let instance = entry.create_instance(&vk::InstanceCreateInfo::default().application_info(&app).enabled_extension_names(&extensions), None).unwrap();
            let debug = checked.then(|| {
                let d = ext::debug_utils::Instance::new(&entry, &instance);
                let info = vk::DebugUtilsMessengerCreateInfoEXT::default().message_severity(vk::DebugUtilsMessageSeverityFlagsEXT::ERROR)
                    .message_type(vk::DebugUtilsMessageTypeFlagsEXT::VALIDATION).pfn_user_callback(Some(complain));
                let m = d.create_debug_utils_messenger(&info, None).unwrap();
                (d, m)
            });
            let physical = instance.enumerate_physical_devices().unwrap()[0];
            Self { loader: Loader::new(entry.static_fn().get_instance_proc_addr, instance.handle()), instance, debug, physical, _entry: entry }
        }
    }
    /// Makes the device, renders on it, and checks that the game can go on with it afterwards.
    fn play(&self, info: vk::DeviceCreateInfo) {
        let priority = [1.0];
        let queues = [vk::DeviceQueueCreateInfo::default().queue_family_index(0).queue_priorities(&priority)];
        let info = info.queue_create_infos(&queues);
        unsafe {
            let mut device = vk::Device::null();
            let (r, w) = widen(&self.loader, self.physical, &info, |i| (self.instance.fp_v1_0().create_device)(self.physical, i, std::ptr::null(), &mut device));
            assert_eq!(r, vk::Result::SUCCESS);
            let w = w.expect("ray queries");
            let game = ash::Device::load(self.instance.fp_v1_0(), device);
            let (renderer, name) = attach(&self.loader, &w, device).expect("a renderer");
            println!("{name}");
            // Nothing is lost or made up: a white thing in white light can't be seen.
            let s = Scene::dark(Vec3::new(0., 0., 4.), Vec3::ZERO).with(Mesh::default().ball(Vec3::ZERO, 1.), matt(Vec3::ONE)).sky(Vec3::ONE);
            let p = renderer.render(&s, &preset("Path tracing"), (32, 32), 32);
            let mean = p.iter().sum::<Vec3>() / p.len() as f32;
            assert!((mean - Vec3::ONE).abs().max_element() < 0.01, "{mean}");
            drop(renderer);
            game.device_wait_idle().expect("the game's device still works");
            let fence = game.create_fence(&Default::default(), None).unwrap();
            game.queue_submit(game.get_device_queue(0, 0), &[], fence).unwrap();
            game.wait_for_fences(&[fence], true, 1_000_000_000).unwrap();
            game.destroy_fence(fence, None);
            game.destroy_device(None);
        }
    }
}
impl Drop for Game {
    fn drop(&mut self) {
        unsafe {
            if let Some((d, m)) = &self.debug {
                d.destroy_debug_utils_messenger(*m, None);
            }
            self.instance.destroy_instance(None);
        }
        let c = std::mem::take(&mut *COMPLAINTS.lock().unwrap());
        assert!(c.is_empty(), "{} complaints:\n{}", c.len(), c.join("\n\n"));
    }
}

/// One after the other: they share the list of complaints.
#[test]
fn every_way_a_game_makes_its_device() {
    println!("-- an old game: plain features");
    let old = vk::PhysicalDeviceFeatures::default().sampler_anisotropy(true);
    Game::new(vk::API_VERSION_1_1).play(vk::DeviceCreateInfo::default().enabled_features(&old));

    println!("-- no features at all");
    Game::new(vk::API_VERSION_1_1).play(vk::DeviceCreateInfo::default());

    println!("-- one structure per feature, one of which is wanted too");
    let mut timeline = vk::PhysicalDeviceTimelineSemaphoreFeatures::default();
    let mut two = vk::PhysicalDeviceFeatures2::default().features(old);
    let names = [khr::timeline_semaphore::NAME.as_ptr()];
    Game::new(vk::API_VERSION_1_1).play(vk::DeviceCreateInfo::default().enabled_extension_names(&names).push_next(&mut two).push_next(&mut timeline));
    assert_eq!(timeline.timeline_semaphore, 0, "the game's own structure is as it was");

    println!("-- the gathered structures of Vulkan 1.2 and 1.3");
    let mut v12 = vk::PhysicalDeviceVulkan12Features::default().descriptor_indexing(true);
    let mut v13 = vk::PhysicalDeviceVulkan13Features::default().dynamic_rendering(true);
    let mut two = vk::PhysicalDeviceFeatures2::default().features(old);
    Game::new(vk::API_VERSION_1_3).play(vk::DeviceCreateInfo::default().push_next(&mut two).push_next(&mut v12).push_next(&mut v13));
    assert_eq!((v12.buffer_device_address, v12.timeline_semaphore, v12.descriptor_indexing, v13.maintenance4), (0, 0, 1, 0));
    assert_eq!((two.features.sampler_anisotropy, two.features.shader_int64), (1, 0));
}

/// A driver that says no: the game must still get its device.
#[test]
fn a_refusal_leaves_the_game_alone() {
    let g = Game::new(vk::API_VERSION_1_1);
    let info = vk::DeviceCreateInfo::default();
    let mut asked = vec![];
    let (r, w) = unsafe {
        widen(&g.loader, g.physical, &info, |i| {
            asked.push((*i).enabled_extension_count);
            if asked.len() == 1 { vk::Result::ERROR_FEATURE_NOT_PRESENT } else { vk::Result::SUCCESS }
        })
    };
    assert_eq!(r, vk::Result::SUCCESS);
    assert!(w.is_err_and(|e| e.contains("refused")));
    assert!(asked[0] > 3 && asked[1] == 0, "{asked:?}");
}
