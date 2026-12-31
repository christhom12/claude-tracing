//! The few Dear ImGui calls the window needs, through ReShade's function table for version 19250.
//! The numbers are positions in `imgui_function_table_19250` (reshade_overlay.hpp).
use std::ffi::{CString, c_char, c_int, c_void};
use std::ptr::null;

#[derive(Clone, Copy)]
pub struct Ui(*const *const c_void);
// SAFETY: the table is constant memory of ReShade's; calls are only made from its overlay callback.
unsafe impl Send for Ui {}
unsafe impl Sync for Ui {}

macro_rules! call {
    ($ui:expr, $slot:expr, fn($($t:ty),*) -> $r:ty $(, $a:expr)*) => {{
        // SAFETY: position and signature are those of the table's version, which was checked on creation.
        unsafe { std::mem::transmute::<*const c_void, extern "C" fn($($t),*) -> $r>(*$ui.0.add($slot))($($a),*) }
    }};
}

const ALWAYS_CLAMP: c_int = 0x600;
const DEFAULT_OPEN: c_int = 1 << 5;

fn c(s: &str) -> CString {
    CString::new(s.replace('\0', " ")).unwrap()
}

impl Ui {
    pub fn new(table: *const *const c_void) -> Option<Self> {
        (!table.is_null()).then_some(Self(table))
    }
    pub fn text(&self, s: &str) {
        call!(self, 63, fn(f32) -> (), 0.0);
        let s = c(s);
        call!(self, 103, fn(*const c_char, *const c_char) -> (), s.as_ptr(), null());
        call!(self, 64, fn() -> ());
    }
    pub fn text_colored(&self, rgba: [f32; 4], s: &str) {
        call!(self, 50, fn(c_int, *const f32) -> (), 0, rgba.as_ptr());
        self.text(s);
        call!(self, 51, fn(c_int) -> (), 1);
    }
    pub fn button(&self, label: &str) -> bool {
        let (l, size) = (c(label), [0f32; 2]);
        call!(self, 111, fn(*const c_char, *const f32) -> bool, l.as_ptr(), size.as_ptr())
    }
    pub fn checkbox(&self, label: &str, v: &mut bool) -> bool {
        let l = c(label);
        call!(self, 115, fn(*const c_char, *mut bool) -> bool, l.as_ptr(), v)
    }
    pub fn combo(&self, label: &str, v: &mut i32, choices: &[&str]) -> bool {
        let l = c(label);
        let mut items: Vec<u8> = choices.iter().flat_map(|s| s.bytes().chain([0])).collect();
        items.push(0);
        call!(self, 130, fn(*const c_char, *mut c_int, *const c_char, c_int) -> bool, l.as_ptr(), v, items.as_ptr().cast(), -1)
    }
    pub fn slider(&self, label: &str, v: &mut f32, lo: f32, hi: f32, fmt: &str) -> bool {
        let (l, f) = (c(label), c(fmt));
        call!(self, 144, fn(*const c_char, *mut f32, f32, f32, *const c_char, c_int) -> bool, l.as_ptr(), v, lo, hi, f.as_ptr(), ALWAYS_CLAMP)
    }
    pub fn slider_int(&self, label: &str, v: &mut i32, lo: i32, hi: i32, fmt: &str) -> bool {
        let (l, f) = (c(label), c(fmt));
        call!(self, 149, fn(*const c_char, *mut c_int, c_int, c_int, *const c_char, c_int) -> bool, l.as_ptr(), v, lo, hi, f.as_ptr(), ALWAYS_CLAMP)
    }
    pub fn header(&self, label: &str) -> bool {
        let l = c(label);
        call!(self, 188, fn(*const c_char, c_int) -> bool, l.as_ptr(), DEFAULT_OPEN)
    }
    pub fn tooltip(&self, s: &str) {
        if call!(self, 221, fn() -> bool) {
            self.text(s);
            call!(self, 219, fn() -> ());
        }
    }
    pub fn same_line(&self) {
        call!(self, 81, fn(f32, f32) -> (), 0.0, -1.0)
    }
    pub fn separator(&self) {
        call!(self, 80, fn() -> ())
    }
    pub fn disabled(&self, off: bool, f: impl FnOnce()) {
        call!(self, 279, fn(bool) -> (), off);
        f();
        call!(self, 280, fn() -> ());
    }
}
