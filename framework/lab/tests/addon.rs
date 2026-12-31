//! The whole add-on in a small game with a real graphics device: ReShade is a stand-in, but every buffer, texture and
//! handle is real. From the start over the frame capture that finds the camera and the objects to the changed picture.
use claude_tracing::gather::{Format, From};
use claude_tracing::reshade::{BufferRange, InputElement, Obj, PipelineSubobject, ResourceDesc, ShaderDesc, TableUpdate, event, stage, usage};
use claude_tracing::{render::Renderer, settings, start};
use glam::{Mat4, Vec3, vec3};
use lab::{*, game::*};
use std::collections::HashMap;
use std::ffi::c_void;
use std::ptr::null;
use std::sync::{LazyLock, Mutex};
use wgpu::{TextureFormat as F, TextureUsages as T, TextureUses};
#[macro_use]
#[path = "../../tests/stand_in/mod.rs"]
mod stand_in;
use stand_in::*;

static LAB: LazyLock<Lab> = LazyLock::new(Lab::new);
/// The picture and the depth, with the state ReShade would have each in.
static TEXTURES: Mutex<Option<HashMap<u64, (wgpu::Texture, u32)>>> = Mutex::new(None);
fn dx12() -> bool {
    std::env::var("LAB_API").is_ok_and(|v| v == "dx12")
}

// What the add-on calls on ReShade's objects.
extern "system" fn api(_: Obj) -> u32 {
    if dx12() { 0xc000 } else { 0x20000 }
}
extern "system" fn heap_place(_: Obj, table: u64, binding: u32, array: u32, heap: *mut u64, place: *mut u32) {
    unsafe { (*heap, *place) = (1, table as u32 * 64 + binding + array) }
}
extern "system" fn immediate(q: Obj) -> Obj {
    q.device() // one object plays both
}
extern "system" fn kind(_: Obj) -> u32 {
    7 // draws, computes and copies
}
extern "system" fn flush(_: Obj) {}
extern "system" fn now_shown(_: Obj) -> u32 {
    0
}
extern "system" fn back_buffer(_: Obj, to: *mut u64, _: u32) -> *mut u64 {
    let t = TEXTURES.lock().unwrap();
    unsafe { *to = *t.as_ref().unwrap().iter().find(|t| !t.1.0.format().has_depth_aspect()).unwrap().0 };
    to
}
extern "system" fn color_space(_: Obj) -> u32 {
    2
}
extern "system" fn barrier(_: Obj, count: u32, resources: *const u64, old: *const u32, new: *const u32) {
    let mut t = TEXTURES.lock().unwrap();
    let mut e = LAB.device.create_command_encoder(&Default::default());
    for i in 0..count as usize {
        let (r, old, new) = unsafe { (*resources.add(i), *old.add(i), *new.add(i)) };
        let (texture, state) = t.as_mut().unwrap().get_mut(&r).expect("a texture of the game's");
        assert_eq!(*state, old, "the state it is really in");
        *state = new;
        let to = if texture.format().has_depth_aspect() { TextureUses::RESOURCE } else { TextureUses::COLOR_TARGET };
        e.transition_resources(std::iter::empty(), [wgpu::TextureTransition { texture: &*texture, selector: None, state: to }].into_iter());
    }
    LAB.queue.submit([e.finish()]);
}

const ASPECT: f32 = SIZE.0 as f32 / SIZE.1 as f32;
fn scene(step: u32) -> Scene {
    let mut s = Scene::dark(vec3(0.5 + step as f32 * 0.02, 3.0, 8.0), vec3(0.0, 0.9, 0.0));
    (s.to_sun, s.sun, s.sky, s.horizon) = (claude_tracing::live::to_sun(45.0, 30.0), Vec3::splat(3.0 * std::f32::consts::PI), Vec3::ONE, Vec3::ONE);
    let at = |x, y, z| Mat4::from_translation(vec3(x, y, z));
    s.things = vec![
        (Mesh::default().quad(Vec3::ZERO, vec3(0., 0., 30.), vec3(30., 0., 0.)), matt(Vec3::splat(0.3)), at(0.0, 0.0, 0.0)),
        (Mesh::default().block(Vec3::ZERO, vec3(0.2, 1.5, 3.0)), matt(Vec3::splat(0.3)), at(-3.0, 1.5, 0.0)),
        (Mesh::default().block(Vec3::ZERO, vec3(3.2, 1.5, 0.2)), matt(Vec3::splat(0.3)), at(0.0, 1.5, -3.0)),
        (Mesh::default().ball(Vec3::ZERO, 0.7), matt(Vec3::splat(0.3)), at(-1.6, 0.7, 0.6)),
    ];
    s
}

#[test]
fn the_add_on_in_a_game() {
    let dir = std::env::temp_dir().join(format!("claudetracing-addon-{}", std::process::id()));
    std::fs::create_dir_all(&dir).unwrap();
    MOVE.set(false);
    SIZE_SHOWN.set(SIZE);
    let ini = |k: &str, v: &str| INI.with_borrow_mut(|i| i.insert(k.into(), v.into()));
    [("RayTracing", "1"), ("LiveReady", "1"), ("SunHeight", "8"), ("SunAround", "200"), ("Least", "0"), ("SunPart", "3"), ("Bounces", "4"), ("RaysPerPixel", "2"), ("Ambient", "0"), ("Firefly", "0")].iter().for_each(|(k, v)| drop(ini(k, v)));
    claude_tracing::stand_in(Renderer::new(LAB.device.clone(), LAB.queue.clone()), "the small game's card".into());
    assert!(start(std::ptr::null_mut(), exports(), dir.clone(), "small.exe"));

    let slots = [(3, api as extern "system" fn(_) -> _ as *const c_void), (4, barrier as extern "system" fn(_, _, _, _, _) as _), (27, heap_place as extern "system" fn(_, _, _, _, _, _) as _), (40, property as extern "system" fn(_, _, _) -> _ as _)];
    let device = object(&slots, Obj(std::ptr::null_mut()));
    let queue = object(&[(4, kind as extern "system" fn(_) -> _ as _), (6, flush as extern "system" fn(_) as _), (7, immediate as extern "system" fn(_) -> _ as _)], device);
    let swapchain = object(&[(5, back_buffer as extern "system" fn(_, _, _) -> _ as _), (7, now_shown as extern "system" fn(_) -> _ as _), (9, color_space as extern "system" fn(_) -> _ as _)], device);
    let runtime = object(&[(11, size as extern "system" fn(_, _, _) as _), (13, key as extern "system" fn(_, _) -> _ as _)], device);
    let list = object(&[], device);
    send!(INIT_DEVICE, (Obj), device);
    send!(INIT_COMMAND_LIST, (Obj), list);

    // The game's meshes, in one buffer.
    let s = scene(0);
    let mut g = Game::default();
    s.things.iter().for_each(|t| g.add(&t.0, &Written { position: Format::Float3, normal: Format::Snorm16, wide: false, ahead: 0, seen: false }));
    let (meshes, sources) = g.load(&LAB);
    let make = |id: u64, mut d: ResourceDesc| {
        let changed = send!(CREATE_RESOURCE, (Obj, *mut ResourceDesc, *const c_void, u32) -> bool, device, &mut d, null(), 0);
        send!(INIT_RESOURCE, (Obj, *const ResourceDesc, *const c_void, u32, u64), device, &d, null(), 0, id);
        send!(INIT_RESOURCE_VIEW, (Obj, u64, u32, *const c_void, u64), device, id, 0, null(), id + 1);
        changed
    };
    assert!(make(raw(&meshes), ResourceDesc::buffer(meshes.size(), 1, usage::VERTEX_BUFFER | usage::INDEX_BUFFER)) != dx12(), "on Vulkan made so that it can be copied");
    // Constants that the processor writes: the camera, then 256 bytes for each object.
    const CONSTANTS: u64 = 0x5000;
    assert!(!make(CONSTANTS, ResourceDesc::buffer(4096, 2, 0x8000)));
    let upload: &'static mut [f32] = vec![0f32; 1024].leak();
    let at = upload.as_mut_ptr();
    send!(MAP_BUFFER_REGION, (Obj, u64, u64, u64, u32, *const *mut f32), device, CONSTANTS, 0, u64::MAX, 2, &at);
    let write = |to: usize, m: Mat4| unsafe { std::ptr::copy_nonoverlapping(m.to_cols_array().as_ptr(), at.add(to / 4), 16) };

    let picture = texture(&LAB, F::Rgba16Float, &vec![0; (SIZE.0 * SIZE.1 * 8) as usize], T::RENDER_ATTACHMENT);
    make(raw_texture(&picture), ResourceDesc::texture(3, SIZE.0, SIZE.1, 1, 10, usage::RENDER_TARGET | usage::COPY_SOURCE));
    // The game keeps one depth texture; here each frame has its own, with a handle of its own.
    let layout: Vec<_> = [(6, 0u32), (13, 12)].iter().enumerate().map(|(i, (format, offset))| InputElement {
        location: i as u32, semantic: [c"POSITION", c"NORMAL"][i].as_ptr(), semantic_index: 0, format: *format, buffer: 0, offset: *offset, stride: sources[0].1.stride, per_instances: 0,
    }).collect();
    let code = |c: &'static [u8]| ShaderDesc { code: c.as_ptr(), code_size: c.len(), entry_point: null(), spec_constants: 0, spec_constant_ids: null(), spec_constant_values: null() };
    let shaders = [code(b"thing vs"), code(b"thing ps")];
    let list_of_triangles = 4u32;
    let subs = [
        PipelineSubobject { kind: 1, count: 1, data: (&raw const shaders[0]).cast() }, PipelineSubobject { kind: 5, count: 1, data: (&raw const shaders[1]).cast() },
        PipelineSubobject { kind: 7, count: 2, data: layout.as_ptr().cast() }, PipelineSubobject { kind: 12, count: 1, data: (&raw const list_of_triangles).cast() },
    ];
    send!(INIT_PIPELINE, (Obj, u64, u32, *const PipelineSubobject, u64), device, 0, 4, subs.as_ptr(), 10);
    // Table 1: the camera. Table 2: an object, with the draw's own offset on Vulkan; Direct3D 12 has one table per object.
    let set = |table: u64, offset: u64, kind: u32| {
        let range = BufferRange { buffer: CONSTANTS, offset, size: 256 };
        let u = TableUpdate { table, binding: 0, array_offset: 0, count: 1, kind, descriptors: (&raw const range).cast() };
        send!(UPDATE_DESCRIPTOR_TABLES, (Obj, u32, *const TableUpdate) -> bool, device, 1, &u);
    };
    set(1, 0, 6);
    set(2, 0, 8);
    set(7, 2560, 6);
    const SHADOW: u64 = 0x6000;
    make(SHADOW, ResourceDesc::texture(3, 2048, 2048, 1, 39, usage::DEPTH_STENCIL | usage::SHADER_RESOURCE));
    (0..4).for_each(|i| set(3 + i, 1024 + 256 * i, 6));

    let mut step = 0;
    let mut frame = |menu: bool, own: Option<&[Vec3]>| {
        let s = scene(step);
        step += 1;
        let camera = Mat4::perspective_infinite_reverse_rh(2.0 * s.tan.atan(), ASPECT, NEAR) * Mat4::look_at_rh(s.eye, s.look_at, Vec3::Y);
        write(64, camera.transpose());
        let far = depth_texture(&LAB, &depth(&LAB, &s));
        let (p, d) = (raw_texture(&picture), raw_texture(&far));
        make(d, ResourceDesc::texture(3, SIZE.0, SIZE.1, 1, 39, usage::DEPTH_STENCIL | usage::SHADER_RESOURCE));
        *TEXTURES.lock().unwrap() = Some(HashMap::from([(p, (picture.clone(), usage::PRESENT)), (d, (far.clone(), usage::DEPTH_READ))]));
        if let Some(o) = own {
            LAB.queue.write_texture(picture.as_image_copy(), &halves(o), wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(SIZE.0 * 8), rows_per_image: None }, picture.size());
            LAB.queue.submit([]);
        }
        send!(RESET_COMMAND_LIST, (Obj), list);
        // The sun's shadow map first, then the picture; both cameras at the same spot of a table of their own.
        let sun = Mat4::orthographic_rh(-12.0, 12.0, -12.0, 12.0, 0.0, 100.0) * Mat4::look_at_rh(s.to_sun * 50.0, Vec3::ZERO, Vec3::Y);
        write(2560 + 64, sun.transpose());
        for shadow in if menu { &[][..] } else { &[true, false] } {
            if *shadow {
                send!(BIND_RENDER_TARGETS, (Obj, u32, *const u64, u64), list, 0, null(), SHADOW + 1);
            } else {
                send!(BIND_RENDER_TARGETS, (Obj, u32, *const u64, u64), list, 1, &(p + 1), d + 1);
            }
            let camera_table = if *shadow { 7 } else { 1 };
            send!(BIND_PIPELINE, (Obj, u32, u64), list, 0x7FFF_FFFF, 10);
            for (i, ((_, m), t)) in sources.iter().zip(&s.things).enumerate() {
                write(1024 + 256 * i, t.2.transpose());
                let own = 1024 + 256 * i as u32;
                let (tables, own): ([u64; 2], &[u32]) = if dx12() { ([camera_table, 3 + i as u64], &[]) } else { ([camera_table, 2], &[own]) };
                send!(BIND_DESCRIPTOR_TABLES, (Obj, u32, u64, u32, u32, *const u64, u32, *const u32), list, stage::SHADER_GRAPHICS, 0, 0, 2, tables.as_ptr(), own.len() as u32, own.as_ptr());
                assert!(matches!(m.indices, From::Card(..)));
                send!(BIND_INDEX_BUFFER, (Obj, u64, u64, u32), list, raw(&meshes), m.index_offset, 2);
                send!(BIND_VERTEX_BUFFERS, (Obj, u32, u32, *const u64, *const u64, *const u32), list, 0, 1, &raw(&meshes), &(m.vertex_offset as u64), &m.stride);
                send!(DRAW_INDEXED, (Obj, u32, u32, u32, i32, u32) -> bool, list, m.index_count, 1, 0, 0, 0);
            }
        }
        if !menu {
            send!(BARRIER, (Obj, u32, *const u64, *const u32, *const u32), list, 1, &d, &usage::DEPTH_WRITE, &usage::DEPTH_READ);
        }
        send!(EXECUTE_COMMAND_LIST, (Obj, Obj), queue, list);
        send!(RESHADE_PRESENT, (Obj), runtime);
        send!(PRESENT, (Obj, Obj, *const c_void, *const c_void, u32, *const c_void), queue, swapchain, null(), null(), 0, null());
        for (r, (_, state)) in TEXTURES.lock().unwrap().as_ref().unwrap() {
            assert_eq!(*state, if *r == p { usage::PRESENT } else { usage::DEPTH_READ }, "given back as it was");
        }
        send!(DESTROY_RESOURCE, (Obj, u64), device, d);
        LAB.wait();
        assert_eq!(LAB.fault(), None);
        s
    };
    let said = || {
        SHOWN.with_borrow_mut(Vec::clear);
        WINDOW.get().unwrap()(runtime);
        SHOWN.with_borrow(|t| t.join("\n"))
    };

    // By itself: a capture, the recipe, the renderer, the world, the light.
    let ready = (0..20).position(|_| {
        frame(false, None);
        said().contains("agrees with")
    });
    println!("light after {ready:?} frames\n{}", said());
    let log = std::fs::read_to_string(dir.join("claudetracing.log")).unwrap();
    println!("{log}");
    assert!(ready.is_some() && log.contains("[light] Found: camera at set 0 binding 0 +64 (column vectors), Y is up"));
    (0..10).for_each(|_| drop(frame(false, None)));

    let next = scene(ready.unwrap() as u32 + 11);
    let own = games_own(&LAB, &next, 24);
    let s = frame(false, Some(&own));
    assert_eq!(s.eye, next.eye);
    let truth = average(&LAB, &s, &claude_tracing::settings::TraceSettings { rays: 8, bounces: 4, firefly: 0.0, refl_roughness: 0.0, ..preset("Path tracing") }, 48);
    let after = from_halves(&LAB.read_texture(&picture, 8));
    let (before, now) = (error(&truth, &own), error(&truth, &after));
    println!("off by {:.1} % as the game has it, {:.1} % with the traced light\n{}", before * 100.0, now * 100.0, said());
    assert!(now < before * 0.35, "{before} {now}");
    assert!(said().contains("8 draws; 4 things from 4 meshes, 0 on their way") && said().contains("45 degrees high, from the game's shadows"), "{}", said());

    // A menu or a map: no camera, and the picture stays as it is.
    frame(true, Some(&own));
    let after = from_halves(&LAB.read_texture(&picture, 8));
    assert!(error(&own, &after) < 1e-3 && said().contains("a menu, a map or a film"), "{}", said());
    // A satchel with one turning thing: a camera and depth, but no world.
    settings::set(settings::Id::Least as usize, 100.0);
    frame(false, Some(&own));
    assert!(error(&own, &from_halves(&LAB.read_texture(&picture, 8))) < 1e-3 && said().contains("paused: a menu"), "{}", said());
    // Play goes on: at once with the whole world, which was kept.
    settings::set(settings::Id::Least as usize, 0.0);
    (0..3).for_each(|_| drop(frame(false, Some(&own))));
    assert!(error(&own, &from_halves(&LAB.read_texture(&picture, 8))) > 0.005 && said().contains("4 things"), "{}", said());
    // The key: off and on again.
    let key = |k: u32| KEY.set(k);
    key(0x77);
    frame(false, Some(&own));
    let off = from_halves(&LAB.read_texture(&picture, 8));
    assert!(error(&own, &off) < 1e-3 && settings::get(settings::Id::Strength) == 0.0);
    frame(false, Some(&own));
    key(0);
    assert!(error(&own, &from_halves(&LAB.read_texture(&picture, 8))) > 0.005 && settings::get(settings::Id::Strength) == 1.0);

    // What a draw costs the game's processor time while it is collected. The list isn't handed in.
    let m = &sources[0].1;
    type Bind = extern "C" fn(Obj, u32, u64, u32, u32, *const u64, u32, *const u32);
    type Draw = extern "C" fn(Obj, u32, u32, u32, i32, u32) -> bool;
    let f = |e: u32| EVENTS.with_borrow(|t| t[&e]);
    let (binds, draws): (Bind, Draw) = unsafe { (std::mem::transmute(f(event::BIND_DESCRIPTOR_TABLES)), std::mem::transmute(f(event::DRAW_INDEXED))) };
    let took = |n: u32, bind: bool, draw: bool| {
        let t = std::time::Instant::now();
        for i in 0..n {
            if bind {
                binds(list, stage::SHADER_GRAPHICS, 0, 0, 2, [1u64, if dx12() { 3 } else { 2 }].as_ptr(), !dx12() as u32, &(1024 + i % 4 * 256));
            }
            if draw {
                draws(list, m.index_count, 1, 0, 0, 0);
            }
        }
        t.elapsed().as_nanos() as f64 / n as f64
    };
    // Real lists are this long, and are begun anew.
    let best = |bind, draw| (0..20).map(|_| {
        let t = took(2_000, bind, draw);
        send!(RESET_COMMAND_LIST, (Obj), list);
        send!(BIND_RENDER_TARGETS, (Obj, u32, *const u64, u64), list, 1, &(raw_texture(&picture) + 1), raw_texture(&picture) + 1);
        send!(BIND_PIPELINE, (Obj, u32, u64), list, 0x7FFF_FFFF, 10);
        send!(BIND_INDEX_BUFFER, (Obj, u64, u64, u32), list, raw(&meshes), m.index_offset, 2);
        send!(BIND_VERTEX_BUFFERS, (Obj, u32, u32, *const u64, *const u64, *const u32), list, 0, 1, &raw(&meshes), &(m.vertex_offset as u64), &m.stride);
        t
    }).fold(f64::MAX, f64::min);
    best(true, true);
    println!("{:.0} ns a draw, of which {:.0} ns for its tables", best(true, true), best(true, false));
    send!(RESET_COMMAND_LIST, (Obj), list);

    // The window is resized, the game unloads its things, it ends: nothing of the add-on's is in the way.
    send!(DESTROY_SWAPCHAIN, (Obj, bool), swapchain, true);
    frame(false, None); // it can't start again: the stand-in has only one device to give
    println!("{}", said());
    assert!(!settings::on(settings::Id::RayTracing) || cfg!(windows));
    send!(DESTROY_RESOURCE, (Obj, u64), device, raw(&meshes));
    send!(DESTROY_COMMAND_LIST, (Obj), list);
    send!(DESTROY_DEVICE, (Obj), device);
    claude_tracing::stop();
    assert!(!dir.join("claudetracing_running.txt").exists(), "no crash is blamed");
    std::fs::remove_dir_all(dir).unwrap();
}
