//! The part of ReShade's add-on API (version 20) that the framework uses.
//!
//! ReShade hands out C++ objects, so methods are called through their virtual tables. The slot numbers and struct
//! layouts below were read from ReShade's own headers with clang's Microsoft-ABI layout dump (see README, "Bindings").
//! Methods that return a struct are left out on purpose: the Microsoft ABI returns those in a way Rust can't express.
use std::ffi::{CStr, CString, c_char, c_void};
use std::sync::OnceLock;

pub const API_VERSION: u32 = 20;
pub const IMGUI_VERSION: u32 = 19250;

/// Numbers of the events (`addon_event`).
pub mod event {
    pub const INIT_DEVICE: u32 = 0;
    pub const DESTROY_DEVICE: u32 = 1;
    pub const INIT_COMMAND_LIST: u32 = 2;
    pub const DESTROY_COMMAND_LIST: u32 = 3;
    pub const DESTROY_SWAPCHAIN: u32 = 8;
    pub const INIT_RESOURCE: u32 = 14;
    pub const CREATE_RESOURCE: u32 = 15;
    pub const DESTROY_RESOURCE: u32 = 16;
    pub const INIT_RESOURCE_VIEW: u32 = 17;
    pub const DESTROY_RESOURCE_VIEW: u32 = 19;
    pub const MAP_BUFFER_REGION: u32 = 20;
    pub const UNMAP_BUFFER_REGION: u32 = 21;
    pub const INIT_PIPELINE: u32 = 26;
    pub const DESTROY_PIPELINE: u32 = 28;
    pub const COPY_DESCRIPTOR_TABLES: u32 = 32;
    pub const UPDATE_DESCRIPTOR_TABLES: u32 = 33;
    pub const BARRIER: u32 = 38;
    pub const BEGIN_RENDER_PASS: u32 = 39;
    pub const BIND_RENDER_TARGETS: u32 = 41;
    pub const BIND_PIPELINE: u32 = 42;
    pub const PUSH_CONSTANTS: u32 = 46;
    pub const PUSH_DESCRIPTORS: u32 = 47;
    pub const BIND_DESCRIPTOR_TABLES: u32 = 48;
    pub const BIND_INDEX_BUFFER: u32 = 49;
    pub const BIND_VERTEX_BUFFERS: u32 = 50;
    pub const DRAW: u32 = 52;
    pub const DRAW_INDEXED: u32 = 53;
    pub const DISPATCH: u32 = 54;
    pub const DRAW_OR_DISPATCH_INDIRECT: u32 = 55;
    pub const RESET_COMMAND_LIST: u32 = 70;
    pub const EXECUTE_COMMAND_LIST: u32 = 72;
    pub const EXECUTE_SECONDARY: u32 = 73;
    pub const PRESENT: u32 = 74;
    pub const RESHADE_PRESENT: u32 = 75;
}

pub mod usage {
    pub const DEPTH_STENCIL: u32 = 0x30;
    pub const VERTEX_BUFFER: u32 = 0x1;
    pub const INDEX_BUFFER: u32 = 0x2;
    pub const RENDER_TARGET: u32 = 0x4;
    pub const DEPTH_WRITE: u32 = 0x10;
    pub const DEPTH_READ: u32 = 0x20;
    pub const COPY_SOURCE: u32 = 0x800;
    pub const PRESENT: u32 = 0x8000_0804;
    pub const SHADER_RESOURCE: u32 = 0xC0;
    pub const UNORDERED_ACCESS: u32 = 0x8;
}

pub mod stage {
    pub const VERTEX: u32 = 0x8;
    pub const PIXEL: u32 = 0x80;
    pub const COMPUTE: u32 = 0x800;
    /// Descriptors and constants are bound by `shader_stage`, which counts otherwise than `pipeline_stage` above.
    pub const SHADER_COMPUTE: u32 = 0x20;
    pub const SHADER_GRAPHICS: u32 = 0xDF;
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum GraphicsApi {
    D3d12,
    Vulkan,
    Other,
}

pub mod kind {
    pub const BUFFER: u32 = 1;
    pub const TEXTURE_3D: u32 = 4;
    pub const SURFACE: u32 = 5;
}

/// `resource_desc`: 48 bytes. The middle is a union of a texture and a buffer.
#[repr(C, align(8))]
#[derive(Clone, Copy, Debug, Default)]
pub struct ResourceDesc {
    pub kind: u32,
    _pad: u32,
    pub width: u32,
    pub height: u32,
    pub depth_or_layers: u16,
    pub levels: u16,
    pub format: u32,
    pub samples: u16,
    _pad2: [u16; 3],
    pub heap: u32,
    pub usage: u32,
    pub flags: u32,
    _pad3: u32,
}

impl ResourceDesc {
    pub fn texture(kind: u32, width: u32, height: u32, depth_or_layers: u16, format: u32, usage: u32) -> Self {
        Self { kind, width, height, depth_or_layers, levels: 1, format, samples: 1, heap: 1, usage, ..Default::default() }
    }
    pub fn buffer(size: u64, heap: u32, usage: u32) -> Self {
        Self { kind: kind::BUFFER, width: size as u32, height: (size >> 32) as u32, heap, usage, ..Default::default() }
    }
    pub fn buffer_size(&self) -> u64 {
        self.width as u64 | (self.height as u64) << 32
    }
}

#[repr(C)]
pub struct PipelineSubobject {
    pub kind: u32,
    pub count: u32,
    pub data: *const c_void,
}
pub mod subobject {
    pub const VERTEX_SHADER: u32 = 1;
    pub const PIXEL_SHADER: u32 = 5;
    pub const COMPUTE_SHADER: u32 = 6;
    pub const INPUT_LAYOUT: u32 = 7;
    pub const TOPOLOGY: u32 = 12;
}

#[repr(C)]
pub struct ShaderDesc {
    pub code: *const u8,
    pub code_size: usize,
    pub entry_point: *const c_char,
    pub spec_constants: u32,
    pub spec_constant_ids: *const u32,
    pub spec_constant_values: *const u32,
}

pub mod descriptor {
    pub const SAMPLER_AND_VIEW: u32 = 1;
}
/// `descriptor_table_update`
#[repr(C)]
pub struct TableUpdate {
    pub table: u64,
    pub binding: u32,
    pub array_offset: u32,
    pub count: u32,
    pub kind: u32,
    /// An array of `count` views, `SamplerAndView` or `BufferRange`, by `kind`.
    pub descriptors: *const c_void,
}
/// `descriptor_table_copy`
#[repr(C)]
pub struct TableCopy {
    pub source: u64,
    pub source_binding: u32,
    pub source_array: u32,
    pub dest: u64,
    pub dest_binding: u32,
    pub dest_array: u32,
    pub count: u32,
}
#[repr(C)]
pub struct SamplerAndView {
    pub sampler: u64,
    pub view: u64,
}
#[repr(C)]
pub struct BufferRange {
    pub buffer: u64,
    pub offset: u64,
    pub size: u64,
}

/// `input_element`: one part of a vertex.
#[repr(C)]
pub struct InputElement {
    pub location: u32,
    pub semantic: *const c_char,
    pub semantic_index: u32,
    pub format: u32,
    pub buffer: u32,
    pub offset: u32,
    pub stride: u32,
    /// 0: one per vertex. Otherwise one per so many instances.
    pub per_instances: u32,
}

/// Shared by colour targets and depth: both are 32 bytes and begin with the view.
#[repr(C)]
pub struct RenderPassTarget {
    pub view: u64,
    _rest: [u32; 6],
}

const _: () = {
    assert!(size_of::<ResourceDesc>() == 48 && std::mem::offset_of!(ResourceDesc, format) == 20);
    assert!(std::mem::offset_of!(ResourceDesc, heap) == 32 && std::mem::offset_of!(ResourceDesc, usage) == 36);
    assert!(size_of::<PipelineSubobject>() == 16 && size_of::<ShaderDesc>() == 48 && size_of::<InputElement>() == 40 && size_of::<RenderPassTarget>() == 32);
    assert!(size_of::<TableUpdate>() == 32 && size_of::<TableCopy>() == 40 && size_of::<BufferRange>() == 24 && size_of::<SamplerAndView>() == 16);
};

/// Any object of ReShade's: a pointer to a pointer to its virtual table.
#[repr(transparent)]
#[derive(Clone, Copy, PartialEq, Eq, Hash)]
pub struct Obj(pub *mut *const *const c_void);

macro_rules! vcall {
    ($obj:expr, $slot:expr, fn($($t:ty),*) -> $r:ty $(, $a:expr)*) => {{
        // SAFETY: the caller vouches for the object; slot and signature come from the layout dump.
        unsafe {
            let f: extern "system" fn(Obj $(, $t)*) -> $r = std::mem::transmute(*(*$obj.0).add($slot));
            f($obj $(, $a)*)
        }
    }};
}

const OUR_DATA: [u8; 16] = *b"ClaudeTracing\x01\x00\x00";

impl Obj {
    /// The API's own object: VkDevice, ID3D12Device and so on.
    pub fn native(self) -> u64 {
        vcall!(self, 0, fn() -> u64)
    }
    pub fn get_private(self) -> u64 {
        let mut v = 0u64;
        vcall!(self, 1, fn(*const u8, *mut u64) -> (), OUR_DATA.as_ptr(), &mut v);
        v
    }
    pub fn set_private(self, v: u64) {
        vcall!(self, 2, fn(*const u8, u64) -> (), OUR_DATA.as_ptr(), v)
    }
    /// Of a command list, queue, swap chain or effect runtime (not of a device).
    pub fn device(self) -> Obj {
        vcall!(self, 3, fn() -> Obj)
    }
    /// Of a device.
    pub fn api(self) -> GraphicsApi {
        match vcall!(self, 3, fn() -> u32) {
            0xc000 => GraphicsApi::D3d12,
            0x20000 => GraphicsApi::Vulkan,
            _ => GraphicsApi::Other,
        }
    }
    /// Of a device: (vendor, device) as PCI numbers.
    pub fn gpu_ids(self) -> (u32, u32) {
        let (mut v, mut d) = (0u32, 0u32);
        vcall!(self, 40, fn(u32, *mut c_void) -> bool, 3, (&raw mut v).cast());
        vcall!(self, 40, fn(u32, *mut c_void) -> bool, 4, (&raw mut d).cast());
        (v, d)
    }
    /// Of a device: the heap a table's binding lies in, and its place there. For Direct3D 12.
    pub fn heap_place(self, table: u64, binding: u32, array: u32) -> (u64, u32) {
        let (mut heap, mut place) = (0u64, 0u32);
        vcall!(self, 27, fn(u64, u32, u32, *mut u64, *mut u32) -> (), table, binding, array, &mut heap, &mut place);
        (heap, place)
    }
    /// Of a swap chain: the texture that is shown next. A struct is returned through a hidden pointer after the object.
    pub fn back_buffer(self) -> u64 {
        let now = vcall!(self, 7, fn() -> u32);
        let mut handle = 0u64;
        vcall!(self, 5, fn(*mut u64, u32) -> *mut u64, &mut handle, now);
        handle
    }
    /// Of a swap chain: 1 sRGB, 2 scRGB, 3 HDR10.
    pub fn color_space(self) -> u32 {
        vcall!(self, 9, fn() -> u32)
    }
    /// Of a queue: can it draw? Some games show their pictures from one that only computes.
    pub fn draws(self) -> bool {
        const GRAPHICS: u32 = 1;
        vcall!(self, 4, fn() -> u32) & GRAPHICS != 0
    }
    /// Of a queue: ReShade's own command list on it.
    pub fn immediate(self) -> Option<Obj> {
        Some(vcall!(self, 7, fn() -> Obj)).filter(|o| !o.0.is_null())
    }
    /// Of a queue: hands in what is in that list.
    pub fn flush(self) {
        vcall!(self, 6, fn() -> ())
    }
    /// Of a command list.
    pub fn barrier(self, resources: &[u64], old: &[u32], new: &[u32]) {
        assert!(resources.len() == old.len() && old.len() == new.len());
        vcall!(self, 4, fn(u32, *const u64, *const u32, *const u32) -> (), resources.len() as u32, resources.as_ptr(), old.as_ptr(), new.as_ptr())
    }
    /// Of an effect runtime: the size of the picture.
    pub fn screen_size(self, w: &mut u32, h: &mut u32) {
        vcall!(self, 11, fn(*mut u32, *mut u32) -> (), w, h)
    }
    /// Of an effect runtime.
    pub fn key_pressed(self, vk: u32) -> bool {
        vcall!(self, 13, fn(u32) -> bool, vk)
    }
}

type Name = *const c_char;
/// ReShade's exported functions.
#[derive(Clone, Copy)]
pub struct Exports {
    pub register_addon: extern "C" fn(*mut c_void, u32) -> bool,
    pub unregister_addon: extern "C" fn(*mut c_void),
    pub register_event: extern "C" fn(u32, *const c_void),
    pub register_overlay: extern "C" fn(Name, extern "C" fn(Obj)),
    pub get_config: extern "C" fn(*mut c_void, *mut c_void, Name, Name, *mut c_char, *mut usize) -> bool,
    pub set_config: extern "C" fn(*mut c_void, *mut c_void, Name, Name, Name),
    pub imgui_table: extern "C" fn(u32) -> *const *const c_void,
}

pub struct Api {
    pub f: Exports,
    module: usize,
    pub imgui: Option<crate::imgui::Ui>,
}
static API: OnceLock<Api> = OnceLock::new();

pub fn api() -> Option<&'static Api> {
    API.get()
}

/// Registers the add-on. False when ReShade doesn't take this API version.
pub fn connect(module: *mut c_void, f: Exports) -> bool {
    if !(f.register_addon)(module, API_VERSION) {
        return false;
    }
    let imgui = crate::imgui::Ui::new((f.imgui_table)(IMGUI_VERSION));
    API.set(Api { f, module: module as usize, imgui }).is_ok()
}

impl Api {
    pub fn on(&self, ev: u32, callback: *const c_void) {
        (self.f.register_event)(ev, callback)
    }
    pub fn get_config(&self, section: &str, key: &str) -> Option<String> {
        let (s, k) = (CString::new(section).ok()?, CString::new(key).ok()?);
        let mut buf = [0 as c_char; 64];
        let mut n = buf.len() - 1;
        let found = (self.f.get_config)(self.module as _, std::ptr::null_mut(), s.as_ptr(), k.as_ptr(), buf.as_mut_ptr(), &mut n);
        // SAFETY: the last byte is never written, so there is always a terminator.
        found.then(|| unsafe { CStr::from_ptr(buf.as_ptr()) }.to_string_lossy().into_owned())
    }
    pub fn set_config(&self, section: &str, key: &str, value: &str) {
        if let (Ok(s), Ok(k), Ok(v)) = (CString::new(section), CString::new(key), CString::new(value)) {
            (self.f.set_config)(self.module as _, std::ptr::null_mut(), s.as_ptr(), k.as_ptr(), v.as_ptr())
        }
    }
    pub fn disconnect(&self) {
        (self.f.unregister_addon)(self.module as _)
    }
}
