//! Brings the game's `vkCreateDevice` to vulkan.rs. ReShade has no event before a device is made, but it loads add-ons while
//! the game makes its instance, which is earlier. The first 14 bytes of the loader's function become a jump, and are put
//! back while the real one is called. As in the No Man's Sky add-on, where this has worked.
use crate::vulkan::{Loader, Widened, widen};
use ash::vk;
use std::ffi::c_void;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::sync::Mutex;
use windows::Win32::Foundation::HMODULE;
use windows::Win32::System::{
    Diagnostics::Debug::FlushInstructionCache, LibraryLoader::{GetModuleHandleW, GetProcAddress},
    Memory::{PAGE_EXECUTE_READWRITE, PAGE_PROTECTION_FLAGS, VirtualProtect}, Threading::GetCurrentProcess,
};
use windows::core::{PCSTR, s, w};

const N: usize = 14;
#[derive(Clone, Copy)]
struct Hook {
    at: usize,
    old: [u8; N],
    jump: [u8; N],
}
impl Hook {
    fn new(library: HMODULE, name: PCSTR, to: *const c_void) -> Option<Self> {
        let at = unsafe { GetProcAddress(library, name) }? as usize;
        let mut jump = [0xFF, 0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0]; // jmp [the next 8 bytes]
        jump[6..].copy_from_slice(&(to as u64).to_le_bytes());
        // SAFETY: the start of an exported function.
        let h = Self { at, old: unsafe { (at as *const [u8; N]).read_unaligned() }, jump };
        h.write(&h.jump).then_some(h)
    }
    fn write(&self, bytes: &[u8; N]) -> bool {
        let mut was = PAGE_PROTECTION_FLAGS::default();
        // SAFETY: the 14 bytes that `new` read.
        unsafe {
            if VirtualProtect(self.at as _, N, PAGE_EXECUTE_READWRITE, &mut was).is_err() {
                return false;
            }
            (self.at as *mut [u8; N]).write_unaligned(*bytes);
            let _ = VirtualProtect(self.at as _, N, was, &mut was);
            let _ = FlushInstructionCache(GetCurrentProcess(), Some(self.at as _), N);
        }
        true
    }
    /// Someone else may have hooked the same place later; then it is left to them.
    fn remove(&self) {
        if unsafe { (self.at as *const [u8; N]).read_unaligned() } == self.jump {
            self.write(&self.old);
        }
    }
}

struct State {
    hooks: [Option<Hook>; 2],
    look_up: vk::PFN_vkGetInstanceProcAddr,
    instance: vk::Instance,
    made: Option<(vk::Device, Loader, Widened)>,
}
static STATE: Mutex<Option<State>> = Mutex::new(None);

/// The device with ray tracing in it, if the game made one.
pub fn made() -> Option<(vk::Device, Loader, Widened)> {
    STATE.lock().ok()?.as_ref()?.made.clone()
}

unsafe extern "system" fn list_cards(instance: vk::Instance, count: *mut u32, cards: *mut vk::PhysicalDevice) -> vk::Result {
    let mut state = STATE.lock().unwrap_or_else(|e| e.into_inner());
    let Some((s, h)) = state.as_mut().and_then(|s| s.hooks[0].map(|h| (s, h))) else { return vk::Result::ERROR_INITIALIZATION_FAILED };
    s.instance = instance;
    h.write(&h.old);
    // SAFETY: the real function, with the game's arguments.
    let r = unsafe { std::mem::transmute::<usize, vk::PFN_vkEnumeratePhysicalDevices>(h.at)(instance, count, cards) };
    h.write(&h.jump);
    r
}
unsafe extern "system" fn create_device(card: vk::PhysicalDevice, info: *const vk::DeviceCreateInfo<'_>, allocator: *const vk::AllocationCallbacks<'_>, out: *mut vk::Device) -> vk::Result {
    // Making a device can lead back here through a layer, so the lock isn't held meanwhile.
    let (h, look_up, instance) = {
        let state = STATE.lock().unwrap_or_else(|e| e.into_inner());
        let Some(s) = state.as_ref() else { return vk::Result::ERROR_INITIALIZATION_FAILED };
        let Some(h) = s.hooks[1] else { return vk::Result::ERROR_INITIALIZATION_FAILED };
        (h, s.look_up, s.instance)
    };
    h.write(&h.old);
    // SAFETY: the real function.
    let real = unsafe { std::mem::transmute::<usize, vk::PFN_vkCreateDevice>(h.at) };
    let (r, made) = if instance == vk::Instance::null() {
        (unsafe { real(card, info, allocator, out) }, Err("the game's Vulkan instance wasn't seen".to_owned()))
    } else {
        // SAFETY: the game's instance and request. If anything goes wrong on the way, the game still gets its device.
        unsafe {
            let loader = Loader::new(look_up, instance);
            let mut result = None;
            let widened = catch_unwind(AssertUnwindSafe(|| {
                let (r, w) = widen(&loader, card, info, |i| {
                    let r = real(card, i, allocator, out);
                    result = Some(r);
                    r
                });
                (r, w)
            }));
            match widened {
                Ok((r, w)) => (r, w.map(|w| (*out, loader, w))),
                Err(_) => (result.unwrap_or_else(|| real(card, info, allocator, out)), Err("the add-on failed while asking for it".to_owned())),
            }
        }
    };
    h.write(&h.jump);
    match made {
        Ok(m) if r == vk::Result::SUCCESS => {
            crate::log("[rt] Ray tracing is switched on in the game's Vulkan device.");
            if let Some(s) = STATE.lock().unwrap_or_else(|e| e.into_inner()).as_mut() {
                s.made = Some(m);
            }
        }
        Ok(_) => {}
        Err(e) => crate::log(&format!("[rt] The game's Vulkan device has no ray tracing: {e}.")),
    }
    r
}

/// False when the game doesn't use Vulkan.
pub fn install() -> bool {
    let Ok(library) = (unsafe { GetModuleHandleW(w!("vulkan-1.dll")) }) else { return false };
    let Some(look_up) = (unsafe { GetProcAddress(library, s!("vkGetInstanceProcAddr")) }) else { return false };
    let mut state = STATE.lock().unwrap_or_else(|e| e.into_inner());
    // SAFETY: the loader's own function of that name.
    let look_up = unsafe { std::mem::transmute::<unsafe extern "system" fn() -> isize, vk::PFN_vkGetInstanceProcAddr>(look_up) };
    let mut s = State { hooks: [None; 2], look_up, instance: vk::Instance::null(), made: None };
    s.hooks = [
        Hook::new(library, s!("vkEnumeratePhysicalDevices"), list_cards as vk::PFN_vkEnumeratePhysicalDevices as _),
        Hook::new(library, s!("vkCreateDevice"), create_device as vk::PFN_vkCreateDevice as _),
    ];
    let ok = s.hooks.iter().all(Option::is_some);
    if !ok {
        s.hooks.iter().flatten().for_each(Hook::remove);
        s.hooks = [None; 2];
    }
    *state = Some(s);
    ok
}
/// ReShade unloads add-ons and loads them again when a game makes a second device; a jump into nothing would end the game.
pub fn remove() {
    if let Some(s) = STATE.lock().unwrap_or_else(|e| e.into_inner()).as_mut() {
        s.hooks.iter().flatten().for_each(Hook::remove);
        s.hooks = [None; 2];
        s.made = None;
    }
}
