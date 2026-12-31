//! A stand-in for ReShade: objects with virtual tables like its own, and the exported functions.
#![allow(dead_code)]
use claude_tracing::reshade::{Exports, Obj};
use std::cell::RefCell;
use std::collections::HashMap;
use std::ffi::{CStr, c_char, c_void};

pub fn exports() -> Exports {
    Exports { register_addon: register, unregister_addon: unregister, register_event: on_event, register_overlay: overlay, get_config, set_config, imgui_table: imgui }
}
thread_local! {
    pub static EVENTS: RefCell<HashMap<u32, *const c_void>> = RefCell::default();
    pub static INI: RefCell<HashMap<String, String>> = RefCell::default();
    pub static WINDOW: std::cell::Cell<Option<extern "C" fn(Obj)>> = const { std::cell::Cell::new(None) };
    pub static SHOWN: RefCell<Vec<String>> = RefCell::default();
    pub static SIZE_SHOWN: std::cell::Cell<(u32, u32)> = const { std::cell::Cell::new((5120, 2160)) };
    pub static PRESS: RefCell<String> = RefCell::default();
    /// Whether the slider for bounces is moved when it is drawn.
    pub static MOVE: std::cell::Cell<bool> = const { std::cell::Cell::new(true) };
    pub static KEY: RefCell<u32> = const { RefCell::new(0) };
}
pub fn s(p: *const c_char) -> String {
    unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned()
}

#[repr(C)]
pub struct Mock {
    pub table: *const *const c_void,
    pub private: u64,
    pub device: Obj,
}
pub extern "system" fn get_private(o: Obj, _: *const u8, v: *mut u64) {
    unsafe { *v = (*o.0.cast::<Mock>()).private }
}
pub extern "system" fn set_private(o: Obj, _: *const u8, v: u64) {
    unsafe { (*o.0.cast::<Mock>()).private = v }
}
pub extern "system" fn get_device(o: Obj) -> Obj {
    unsafe { (*o.0.cast::<Mock>()).device }
}
pub extern "system" fn vulkan(_: Obj) -> u32 {
    0x20000
}
pub extern "system" fn property(_: Obj, what: u32, to: *mut u32) -> bool {
    unsafe { *to = if what == 3 { 0x10de } else { 0x2c02 } }
    true
}
pub extern "system" fn size(_: Obj, w: *mut u32, h: *mut u32) {
    unsafe { (*w, *h) = SIZE_SHOWN.get() }
}
pub extern "system" fn key(_: Obj, k: u32) -> bool {
    KEY.with_borrow(|x| *x == k)
}
pub extern "system" fn wrong_slot() {
    panic!("a method the add-on shouldn't call");
}
pub fn object(slots: &[(usize, *const c_void)], device: Obj) -> Obj {
    let mut table = vec![wrong_slot as extern "system" fn() as *const c_void; 81];
    table[1] = get_private as extern "system" fn(_, _, _) as _;
    table[2] = set_private as extern "system" fn(_, _, _) as _;
    table[3] = get_device as extern "system" fn(_) -> _ as _;
    slots.iter().for_each(|&(i, f)| table[i] = f);
    Obj(Box::into_raw(Box::new(Mock { table: table.leak().as_ptr(), private: 0, device })).cast())
}

pub extern "C" fn register(_: *mut c_void, version: u32) -> bool {
    version == 20
}
pub extern "C" fn unregister(_: *mut c_void) {}
pub extern "C" fn on_event(ev: u32, f: *const c_void) {
    assert!(EVENTS.with_borrow_mut(|e| e.insert(ev, f)).is_none());
}
pub extern "C" fn overlay(_: *const c_char, f: extern "C" fn(Obj)) {
    WINDOW.set(Some(f));
}
pub extern "C" fn get_config(_: *mut c_void, _: *mut c_void, section: *const c_char, k: *const c_char, to: *mut c_char, n: *mut usize) -> bool {
    assert_eq!(s(section), "CLAUDETRACING");
    INI.with_borrow(|i| i.get(&s(k)).is_some_and(|v| unsafe {
        assert!(v.len() < *n);
        to.copy_from_nonoverlapping(v.as_ptr().cast(), v.len());
        *to.add(v.len()) = 0;
        true
    }))
}
pub extern "C" fn set_config(_: *mut c_void, _: *mut c_void, _: *const c_char, k: *const c_char, v: *const c_char) {
    INI.with_borrow_mut(|i| i.insert(s(k), s(v)));
}
pub extern "C" fn text(t: *const c_char, _: *const c_char) {
    SHOWN.with_borrow_mut(|x| x.push(s(t)));
}
pub extern "C" fn button(label: *const c_char, _: *const f32) -> bool {
    PRESS.with_borrow(|p| !p.is_empty() && s(label) == *p)
}
pub extern "C" fn no() -> bool {
    false
}
pub extern "C" fn yes() -> bool {
    true
}
pub extern "C" fn slide_int(label: *const c_char, v: *mut i32, _: i32, hi: i32, _: *const c_char, _: i32) -> bool {
    let bounces = MOVE.get() && s(label) == "Bounces";
    if bounces {
        unsafe { *v = hi }
    }
    bounces
}
pub extern "C" fn imgui(version: u32) -> *const *const c_void {
    assert_eq!(version, 19250);
    let mut t = vec![no as extern "C" fn() -> bool as *const c_void; 421];
    t[103] = text as extern "C" fn(_, _) as _;
    t[111] = button as extern "C" fn(_, _) -> _ as _;
    t[149] = slide_int as extern "C" fn(_, _, _, _, _, _) -> _ as _;
    t[188] = yes as extern "C" fn() -> bool as _;
    t.leak().as_ptr()
}

macro_rules! send {
    ($ev:ident, ($($t:ty),*) $(-> $r:ty)?, $($a:expr),*) => {{
        let f = EVENTS.with_borrow(|e| e[&event::$ev]);
        unsafe { std::mem::transmute::<*const c_void, extern "C" fn($($t),*) $(-> $r)?>(f)($($a),*) }
    }};
}

