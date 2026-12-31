//! Runs the whole add-on against a stand-in for ReShade: objects with virtual tables like ReShade's, the exported
//! functions, and one made-up frame. What this can't show is whether the real ReShade and a real game agree.
use claude_tracing::reshade::{BufferRange, Exports, InputElement, Obj, PipelineSubobject, ResourceDesc, ShaderDesc, TableCopy, TableUpdate, event, kind, stage, usage};
use claude_tracing::{capture::crc32, settings, start};
use std::cell::RefCell;
use std::collections::HashMap;
use std::ffi::{CStr, c_char, c_void};
use std::ptr::null;

thread_local! {
    static EVENTS: RefCell<HashMap<u32, *const c_void>> = RefCell::default();
    static INI: RefCell<HashMap<String, String>> = RefCell::default();
    static WINDOW: std::cell::Cell<Option<extern "C" fn(Obj)>> = const { std::cell::Cell::new(None) };
    static SHOWN: RefCell<Vec<String>> = RefCell::default();
    static SIZE: std::cell::Cell<(u32, u32)> = const { std::cell::Cell::new((5120, 2160)) };
    static PRESS: RefCell<String> = RefCell::default();
    static KEY: RefCell<u32> = const { RefCell::new(0) };
}
fn s(p: *const c_char) -> String {
    unsafe { CStr::from_ptr(p) }.to_string_lossy().into_owned()
}

#[repr(C)]
struct Mock {
    table: *const *const c_void,
    private: u64,
    device: Obj,
}
extern "system" fn get_private(o: Obj, _: *const u8, v: *mut u64) {
    unsafe { *v = (*o.0.cast::<Mock>()).private }
}
extern "system" fn set_private(o: Obj, _: *const u8, v: u64) {
    unsafe { (*o.0.cast::<Mock>()).private = v }
}
extern "system" fn get_device(o: Obj) -> Obj {
    unsafe { (*o.0.cast::<Mock>()).device }
}
extern "system" fn vulkan(_: Obj) -> u32 {
    0x20000
}
extern "system" fn property(_: Obj, what: u32, to: *mut u32) -> bool {
    unsafe { *to = if what == 3 { 0x10de } else { 0x2c02 } }
    true
}
extern "system" fn size(_: Obj, w: *mut u32, h: *mut u32) {
    unsafe { (*w, *h) = SIZE.get() }
}
extern "system" fn key(_: Obj, k: u32) -> bool {
    KEY.with_borrow(|x| *x == k)
}
extern "system" fn wrong_slot() {
    panic!("a method the add-on shouldn't call");
}
fn object(slots: &[(usize, *const c_void)], device: Obj) -> Obj {
    let mut table = vec![wrong_slot as extern "system" fn() as *const c_void; 81];
    table[1] = get_private as extern "system" fn(_, _, _) as _;
    table[2] = set_private as extern "system" fn(_, _, _) as _;
    table[3] = get_device as extern "system" fn(_) -> _ as _;
    slots.iter().for_each(|&(i, f)| table[i] = f);
    Obj(Box::into_raw(Box::new(Mock { table: table.leak().as_ptr(), private: 0, device })).cast())
}

extern "C" fn register(_: *mut c_void, version: u32) -> bool {
    version == 20
}
extern "C" fn unregister(_: *mut c_void) {}
extern "C" fn on_event(ev: u32, f: *const c_void) {
    assert!(EVENTS.with_borrow_mut(|e| e.insert(ev, f)).is_none());
}
extern "C" fn overlay(_: *const c_char, f: extern "C" fn(Obj)) {
    WINDOW.set(Some(f));
}
extern "C" fn get_config(_: *mut c_void, _: *mut c_void, section: *const c_char, k: *const c_char, to: *mut c_char, n: *mut usize) -> bool {
    assert_eq!(s(section), "CLAUDETRACING");
    INI.with_borrow(|i| i.get(&s(k)).is_some_and(|v| unsafe {
        assert!(v.len() < *n);
        to.copy_from_nonoverlapping(v.as_ptr().cast(), v.len());
        *to.add(v.len()) = 0;
        true
    }))
}
extern "C" fn set_config(_: *mut c_void, _: *mut c_void, _: *const c_char, k: *const c_char, v: *const c_char) {
    INI.with_borrow_mut(|i| i.insert(s(k), s(v)));
}
extern "C" fn text(t: *const c_char, _: *const c_char) {
    SHOWN.with_borrow_mut(|x| x.push(s(t)));
}
extern "C" fn button(label: *const c_char, _: *const f32) -> bool {
    PRESS.with_borrow(|p| !p.is_empty() && s(label) == *p)
}
extern "C" fn no() -> bool {
    false
}
extern "C" fn yes() -> bool {
    true
}
extern "C" fn slide_int(label: *const c_char, v: *mut i32, _: i32, hi: i32, _: *const c_char, _: i32) -> bool {
    let bounces = s(label) == "Bounces";
    if bounces {
        unsafe { *v = hi }
    }
    bounces
}
extern "C" fn imgui(version: u32) -> *const *const c_void {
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

#[test]
fn a_whole_session() {
    let dir = std::env::temp_dir().join(format!("claudetracing-test-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    INI.with_borrow_mut(|i| i.insert("LogInterval".into(), "1".into()));
    INI.with_borrow_mut(|i| i.insert("SafeSeconds".into(), "1".into()));
    // The last start ended in a crash while the game made its device: ray tracing in it stays off this time.
    INI.with_borrow_mut(|i| i.insert("RtDevice".into(), "1".into()));
    std::fs::write(dir.join("claudetracing_starting.txt"), "the start with ray tracing in its device").unwrap();
    let exports = Exports { register_addon: register, unregister_addon: unregister, register_event: on_event, register_overlay: overlay, get_config, set_config, imgui_table: imgui };
    assert!(start(std::ptr::null_mut(), exports, dir.clone(), "RDR2.exe"));
    assert_eq!(INI.with_borrow(|i| i["RtDevice"].clone()), "0");
    assert!(!dir.join("claudetracing_starting.txt").exists());

    let none = Obj(std::ptr::null_mut());
    let device = object(&[(3, vulkan as extern "system" fn(_) -> _ as _), (40, property as extern "system" fn(_, _, _) -> _ as _)], none);
    let other_device = object(&[(3, vulkan as extern "system" fn(_) -> _ as _), (40, property as extern "system" fn(_, _, _) -> _ as _)], none);
    let runtime = object(&[(11, size as extern "system" fn(_, _, _) as _), (13, key as extern "system" fn(_, _) -> _ as _)], device);
    let (queue, list, foreign) = (object(&[], device), object(&[], device), object(&[], other_device));
    send!(INIT_DEVICE, (Obj), device);
    send!(INIT_DEVICE, (Obj), other_device); // RenoDX's own: must be left alone
    send!(INIT_COMMAND_LIST, (Obj), list);
    send!(INIT_COMMAND_LIST, (Obj), foreign);

    // The game's things. Views are the resource's number + 100.
    let make = |id: u64, d: ResourceDesc| {
        send!(INIT_RESOURCE, (Obj, *const ResourceDesc, *const c_void, u32, u64), device, &d, null(), 0, id);
        send!(INIT_RESOURCE_VIEW, (Obj, u64, u32, *const c_void, u64), device, id, 0, null(), id + 100);
    };
    make(1, ResourceDesc::texture(3, 2560, 1080, 1, 26, usage::RENDER_TARGET));
    make(2, ResourceDesc::texture(3, 2560, 1080, 1, 40, usage::DEPTH_STENCIL));
    make(3, ResourceDesc::texture(kind::TEXTURE_3D, 160, 68, 128, 10, usage::UNORDERED_ACCESS));
    make(4, ResourceDesc::texture(3, 5120, 2160, 1, 24, usage::RENDER_TARGET));
    make(5, ResourceDesc::buffer(65536, 2, 0));
    make(6, ResourceDesc::buffer(1 << 20, 1, 0));
    make(7, ResourceDesc::texture(3, 1280, 540, 1, 10, usage::UNORDERED_ACCESS));

    // A camera in a mapped buffer: 50 degrees, reversed depth without an end, near 0.1.
    let upload = vec![0f32; 16384].leak();
    let sy = 1.0 / 25f32.to_radians().tan();
    for (i, v) in [(0, sy * 2160.0 / 5120.0), (5, sy), (8, 0.0002), (11, 1.0), (14, 0.1)] {
        upload[0x400 / 4 + i] = v;
    }
    let at = upload.as_ptr();
    send!(MAP_BUFFER_REGION, (Obj, u64, u64, u64, u32, *const *const f32), device, 5, 0, u64::MAX, 2, &at);

    let pipeline = |id: u64, shaders: &[(u32, &'static [u8])]| {
        let d: Vec<_> = shaders.iter().map(|s| ShaderDesc { code: s.1.as_ptr(), code_size: s.1.len(), entry_point: null(), spec_constants: 0, spec_constant_ids: null(), spec_constant_values: null() }).collect();
        let mut subs: Vec<_> = shaders.iter().zip(&d).map(|(s, d)| PipelineSubobject { kind: s.0, count: 1, data: (&raw const *d).cast() }).collect();
        let part = |location, format, offset, per_instances| InputElement { location, semantic: c"POSITION".as_ptr(), semantic_index: 0, format, buffer: 0, offset, stride: 32, per_instances };
        let layout = [part(0, 6, 0, 0), part(4, 13, 24, 1)];
        subs.push(PipelineSubobject { kind: 7, count: 2, data: layout.as_ptr().cast() });
        send!(INIT_PIPELINE, (Obj, u64, u32, *const PipelineSubobject, u64), device, 0, subs.len() as u32, subs.as_ptr(), id);
    };
    pipeline(10, &[(1, b"scene vs"), (5, b"scene ps")]);
    pipeline(11, &[(6, b"fog cs")]);
    pipeline(13, &[(6, b"reflections cs")]);
    pipeline(12, &[(1, b"screen vs"), (5, b"tonemap ps")]);

    // Set 900: the constants with an offset per draw, and a texture. Set 901 is a copy of its texture alone.
    let range = BufferRange { buffer: 5, offset: 0, size: 256 };
    let view = 107u64;
    let updates = [
        TableUpdate { table: 900, binding: 0, array_offset: 0, count: 1, kind: 8, descriptors: (&raw const range).cast() },
        TableUpdate { table: 900, binding: 1, array_offset: 0, count: 1, kind: 2, descriptors: (&raw const view).cast() },
    ];
    send!(UPDATE_DESCRIPTOR_TABLES, (Obj, u32, *const TableUpdate) -> bool, device, 2, updates.as_ptr());
    let copy = TableCopy { source: 900, source_binding: 1, source_array: 0, dest: 901, dest_binding: 2, dest_array: 0, count: 1 };
    send!(COPY_DESCRIPTOR_TABLES, (Obj, u32, *const TableCopy) -> bool, device, 1, &copy);
    // Two objects' places at +2048 and +2304: three rows, the position at their ends.
    for (k, x) in [(0, 10.0f32), (1, 20.0)] {
        for (i, v) in [(0, 1.0), (3, x), (5, 1.0), (7, 2.0), (10, 1.0), (11, -30.0)] {
            upload[(2048 + k * 256) / 4 + i] = v;
        }
    }
    let targets = |color: u64, depth: u64| send!(BIND_RENDER_TARGETS, (Obj, u32, *const u64, u64), list, 1, &(color + 100), if depth == 0 { 0 } else { depth + 100 });
    let bind = |stages: u32, p: u64| send!(BIND_PIPELINE, (Obj, u32, u64), list, stages, p);
    let barrier = |r: u64, to: u32| send!(BARRIER, (Obj, u32, *const u64, *const u32, *const u32), list, 1, &r, &0, &to);
    let frame = || {
        send!(RESET_COMMAND_LIST, (Obj), list);
        targets(1, 2);
        bind(0x7FFF_FFFF, 10);
        send!(BIND_INDEX_BUFFER, (Obj, u64, u64, u32), list, 6, 0, 2);
        send!(BIND_VERTEX_BUFFERS, (Obj, u32, u32, *const u64, *const u64, *const u32), list, 0, 1, &6, &4096, &32);
        send!(PUSH_CONSTANTS, (Obj, u32, u64, u32, u32, u32, *const u32), list, stage::SHADER_GRAPHICS, 0, 0, 1, 2, [7u32, 1.5f32.to_bits()].as_ptr());
        for (first, own) in [(0, 2048u32), (300, 2304), (300, 2304)] {
            send!(BIND_DESCRIPTOR_TABLES, (Obj, u32, u64, u32, u32, *const u64, u32, *const u32), list, stage::SHADER_GRAPHICS, 0, 0, 2, [900u64, 901].as_ptr(), 1, &own);
            assert!(!send!(DRAW_INDEXED, (Obj, u32, u32, u32, i32, u32) -> bool, list, 300, 2, first, 0, 0));
        }
        send!(DRAW_OR_DISPATCH_INDIRECT, (Obj, u32, u64, u64, u32, u32) -> bool, list, 2, 6, 0, 7, 20);
        barrier(2, usage::SHADER_RESOURCE);
        barrier(7, usage::UNORDERED_ACCESS);
        bind(stage::COMPUTE, 13);
        send!(DISPATCH, (Obj, u32, u32, u32) -> bool, list, 160, 68, 1);
        barrier(3, usage::UNORDERED_ACCESS);
        bind(stage::COMPUTE, 11);
        send!(DISPATCH, (Obj, u32, u32, u32) -> bool, list, 20, 9, 128);
        barrier(1, usage::SHADER_RESOURCE);
        targets(4, 0);
        bind(stage::VERTEX | stage::PIXEL, 12);
        send!(DRAW, (Obj, u32, u32, u32, u32) -> bool, list, 3, 1, 0, 0);
        send!(DRAW, (Obj, u32, u32, u32, u32) -> bool, foreign, 3, 1, 0, 0); // must not count, nor crash
        send!(EXECUTE_COMMAND_LIST, (Obj, Obj), queue, list);
        send!(RESHADE_PRESENT, (Obj), runtime);
        send!(PRESENT, (Obj, Obj, *const c_void, *const c_void, u32, *const c_void), queue, queue, null(), null(), 0, null());
    };
    frame();
    let file = dir.join("claudetracing_frame_1.txt");
    KEY.set(0x71); // F2
    frame();
    KEY.set(0);
    assert!(!file.exists());
    (0..3).for_each(|_| frame());

    let report = std::fs::read_to_string(&file).expect("a capture");
    println!("{report}");
    for part in [
        "Red Dead Redemption 2, Vulkan".to_string(),
        "Back buffer 5120x2160".into(),
        "3 draws, 2 meshes, 600 triangles, 3 instanced draws, 7 indirect draws".into(),
        "32 bytes x2".into(),
        "vertices: in 0 POSITION0 = buffer 0 of 32 bytes, +0 rgb32f; in 4 POSITION0 = buffer 0 of 32 bytes, +24 rgba16s per instance".into(),
        format!("{:08x} VS of 10 draws", crc32(b"scene vs")),
        format!("{:08x} pass 3, writes 5120x2160 rgb10a2", crc32(b"tonemap ps")),
        format!("{:08x} pass 2, writes 160x68x128 3D rgba16f", crc32(b"fog cs")),
        format!("{:08x} pass 1, writes 1280x540 rgba16f", crc32(b"reflections cs")),
        "+ 0x400: row vectors, vertical view 50.0 degrees, near 0.100, far infinite, jitter 0.000200 0.000000".into(),
        "made readable: 2560x1080 r11g11b10f".into(),
        "-- command list 1".into(),
        "push constants, 12 bytes: 0 7 1.5000".into(),
        "set 0 binding 0: buffer 5 +2048, 256 bytes\n        +0: OBJECT at 10.000 2.000 -30.000, scale 1.000, 3 rows".into(),
        "+0: OBJECT at 20.000 2.000 -30.000".into(),
        "set 0 binding 1: 1280x540 rgba16f\n      set 1 binding 2: 1280x540 rgba16f".into(),
    ] {
        assert!(report.contains(&part), "missing: {part}");
    }
    assert!(!dir.join("claudetracing_frame_2.txt").exists());

    // The window: draws, shows the game's notes, and saves what is moved.
    WINDOW.get().unwrap()(runtime);
    SHOWN.with_borrow(|t| {
        assert!(t.iter().any(|t| t.contains("profile: Red Dead Redemption 2")) && t.iter().any(|t| t.starts_with("Story mode only")), "{t:?}");
        assert!(t.iter().any(|t| t.contains("aren't connected to the game yet")));
    });
    assert_eq!(INI.with_borrow(|i| i["Bounces"].clone()), "16");
    assert_eq!(settings::get(settings::Id::Bounces), 16.0);

    // The graphics test, by its button: right answers, a report, and nothing of it counted as the game's.
    SIZE.set((160, 90));
    frame();
    PRESS.with_borrow_mut(|p| *p = "Test the graphics card".into());
    WINDOW.get().unwrap()(runtime);
    PRESS.with_borrow_mut(String::clear);
    if cfg!(windows) {
        // This stand-in's device isn't a real one, and the hook never saw it: refused with the reason, nothing touched.
        // lab/tests/windows.rs has the real devices.
        frame();
        WINDOW.get().unwrap()(runtime);
        SHOWN.with_borrow(|t| assert!(t.iter().any(|t| t.starts_with("Not run: ray tracing isn't switched on")), "{t:?}"));
        assert!(!dir.join("claudetracing_gputest.txt").exists());
    } else {
        let test = dir.join("claudetracing_gputest.txt");
        for _ in 0..200 {
            frame();
            assert!(test.exists() || dir.join("claudetracing_running.txt").exists(), "a crash now must be noticed at the next start");
            if test.exists() {
                break;
            }
        }
        let result = std::fs::read_to_string(&test).expect("a report");
        println!("{result}");
        assert!(result.contains("ray tracing works on this device") && result.contains("80 x 45") && !result.contains("WRONG"));
        assert_eq!(result.matches(" ms a frame").count(), claude_tracing::gputest::PARTS);

        // The whole safe test: the game alone, every preset beside it, the game alone.
        PRESS.with_borrow_mut(|p| *p = "Whole safe test".into());
        WINDOW.get().unwrap()(runtime);
        PRESS.with_borrow_mut(String::clear);
        let began = std::time::Instant::now();
        frame();
        while dir.join("claudetracing_running.txt").exists() {
            frame();
            std::thread::sleep(std::time::Duration::from_millis(2));
            assert!(began.elapsed().as_secs() < 40, "it must come to an end");
        }
        let result = std::fs::read_to_string(dir.join("claudetracing_safetest.txt")).expect("a report");
        println!("{result}");
        assert!(result.contains("Game: Red Dead Redemption 2, Vulkan, back buffer 160 x 90"));
        assert_eq!(result.lines().filter(|l| l.starts_with("+ ") && (l.contains(" ok") || l.contains("too slow"))).count(), claude_tracing::gputest::PARTS - result.matches("too slow to run whole").count());
        assert!(result.contains("the game alone, afterwards") && result.contains("The video memory was given back."));
    }
    assert!(!dir.join("claudetracing_running.txt").exists());

    // Ends without leaving anything behind.
    std::thread::sleep(std::time::Duration::from_millis(1100));
    frame();
    for id in 1..=7 {
        send!(DESTROY_RESOURCE, (Obj, u64), device, id);
    }
    WINDOW.get().unwrap()(runtime);
    SHOWN.with_borrow(|t| assert!(t.iter().any(|t| t == "The game made: render targets 0 (0 MB), textures 0 (0 MB), buffers 0 (0 MB)")));
    send!(DESTROY_COMMAND_LIST, (Obj), list);
    send!(DESTROY_DEVICE, (Obj), device);
    claude_tracing::stop();
    let log = std::fs::read_to_string(dir.join("claudetracing.log")).unwrap();
    println!("{log}");
    assert!(log.contains("[guard] The game ended during the start with ray tracing") && log.contains("card 10de:2c02") && log.contains("[mem] frame") && log.contains("[capture] Frame"));
    std::fs::remove_dir_all(dir).unwrap();
}

/// With ray tracing asked for: the note is there from the first moment, and goes after enough good frames. In a process
/// of its own, since the add-on lives once per process.
#[test]
fn a_start_with_ray_tracing_is_watched() {
    if std::env::var("CLAUDETRACING_WATCHED").is_err() {
        let me = std::env::current_exe().unwrap();
        let ran = std::process::Command::new(me).args(["a_start_with_ray_tracing_is_watched", "--exact", "--nocapture"]).env("CLAUDETRACING_WATCHED", "1").output().unwrap();
        assert!(ran.status.success(), "{}{}", String::from_utf8_lossy(&ran.stdout), String::from_utf8_lossy(&ran.stderr));
        return;
    }
    let dir = std::env::temp_dir().join(format!("claudetracing-watched-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    INI.with_borrow_mut(|i| i.insert("RtDevice".into(), "1".into()));
    let exports = Exports { register_addon: register, unregister_addon: unregister, register_event: on_event, register_overlay: overlay, get_config, set_config, imgui_table: imgui };
    assert!(start(std::ptr::null_mut(), exports, dir.clone(), "RDR2.exe"));
    let note = dir.join("claudetracing_starting.txt");
    assert!(note.exists());
    let device = object(&[(3, vulkan as extern "system" fn(_) -> _ as _), (40, property as extern "system" fn(_, _, _) -> _ as _)], Obj(std::ptr::null_mut()));
    let queue = object(&[], device);
    send!(INIT_DEVICE, (Obj), device);
    for i in 0..100 {
        assert!(note.exists(), "gone after {i} frames");
        send!(PRESENT, (Obj, Obj, *const c_void, *const c_void, u32, *const c_void), queue, queue, null(), null(), 0, null());
    }
    assert!(!note.exists());
    assert_eq!(INI.with_borrow(|i| i["RtDevice"].clone()), "1", "it worked, so it stays on");
    claude_tracing::stop();
    std::fs::remove_dir_all(dir).unwrap();
}
