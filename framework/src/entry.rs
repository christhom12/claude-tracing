//! Windows: the DLL's entry, finding ReShade in the process, and noticing RenoDX.
use crate::{HOST, log, profile, reshade::Exports};
use std::ffi::c_void;
use std::path::PathBuf;
use std::sync::atomic::Ordering::Relaxed;
use windows::Win32::Foundation::{HMODULE, MAX_PATH};
use windows::Win32::System::{LibraryLoader::*, ProcessStatus::K32EnumProcessModules, Threading::GetCurrentProcess};
use windows::core::{PCSTR, s};

fn modules() -> Vec<HMODULE> {
    let mut list = vec![HMODULE::default(); 2048];
    let mut bytes = 0;
    // SAFETY: the size given is the list's. The K32 variant can be called from DllMain.
    let ok = unsafe { K32EnumProcessModules(GetCurrentProcess(), list.as_mut_ptr(), size_of_val(&list[..]) as u32, &mut bytes) }.as_bool();
    list.truncate(if ok { bytes as usize / size_of::<HMODULE>() } else { 0 });
    list
}
fn path(m: Option<HMODULE>) -> PathBuf {
    let mut b = [0u16; 4 * MAX_PATH as usize];
    let n = unsafe { GetModuleFileNameW(m, &mut b) } as usize;
    PathBuf::from(String::from_utf16_lossy(&b[..n]))
}
fn file_name(m: Option<HMODULE>) -> String {
    path(m).file_name().unwrap_or_default().to_string_lossy().into_owned()
}

fn exports() -> Option<Exports> {
    let has = |m: &HMODULE, name: PCSTR| unsafe { GetProcAddress(*m, name) };
    let m = modules().into_iter().find(|m| has(m, s!("ReShadeRegisterAddon")).is_some() && has(m, s!("ReShadeUnregisterAddon")).is_some())?;
    // SAFETY: the signatures are those of reshade.hpp.
    macro_rules! get { ($n:literal) => { unsafe { std::mem::transmute(GetProcAddress(m, s!($n))?) } } }
    Some(Exports {
        register_addon: get!("ReShadeRegisterAddon"),
        unregister_addon: get!("ReShadeUnregisterAddon"),
        register_event: get!("ReShadeRegisterEvent"),
        register_overlay: get!("ReShadeRegisterOverlay"),
        get_config: get!("ReShadeGetConfigValue"),
        set_config: get!("ReShadeSetConfigValue"),
        imgui_table: get!("ReShadeGetImGuiFunctionTable"),
    })
}

/// Add-ons load in any order, so this looks once a second until RenoDX is found.
pub fn check_mods() {
    let Some(h) = HOST.get() else { return };
    if !h.renodx.load(Relaxed) && modules().into_iter().any(|m| profile::is_renodx(&file_name(Some(m)))) {
        h.renodx.store(true, Relaxed);
        log("[mods] RenoDX is loaded: HDR output and tonemapping are left to it.");
    }
}

#[unsafe(no_mangle)]
extern "system" fn DllMain(module: HMODULE, reason: u32, _: *mut c_void) -> i32 {
    match reason {
        1 => {
            let dir = path(Some(module)).parent().map(PathBuf::from).unwrap_or_default();
            exports().is_some_and(|e| crate::start(module.0, e, dir, &file_name(None))) as i32
        }
        0 => {
            crate::stop();
            1
        }
        _ => 1,
    }
}
