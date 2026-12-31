//! Claude Tracing: the general framework for Direct3D 12 and Vulkan games, as a ReShade add-on.
//! This file is the add-on: ReShade's events, the frame's order of work, and the window. Games are in profile.rs.
pub mod budget;
pub mod camera;
pub mod capture;
mod card;
#[cfg(windows)]
pub mod d3d12;
pub mod compose;
pub mod denoiser;
pub mod device;
pub mod gputest;
pub mod guard;
pub mod gather;
pub mod hardware;
pub mod import;
pub mod inputs;
#[cfg(windows)]
pub mod hook;
mod imgui;
pub mod live;
pub mod memory;
pub mod moment;
pub mod profile;
pub mod recipe;
pub mod render;
pub mod reshade;
pub mod settings;
pub mod shader_info;
pub mod shine;
pub mod trial;
pub mod vulkan;
pub mod world;

use capture::{MeshKey, Pass, Resources, Shaders};
use reshade::{GraphicsApi, Obj, PipelineSubobject, RenderPassTarget, ResourceDesc, ShaderDesc, event, stage, subobject, usage};
use settings::{Id, Kind};
use std::collections::HashMap;
use std::ffi::{CStr, c_char, c_void};
use std::io::Write;
use std::path::PathBuf;
use std::sync::atomic::{AtomicBool, AtomicU64, AtomicUsize, Ordering::Relaxed};
use std::sync::{LazyLock, Mutex, MutexGuard, OnceLock, RwLock};
use std::time::Instant;

#[repr(transparent)]
pub struct Text(*const c_char);
// SAFETY: points to a constant.
unsafe impl Sync for Text {}
#[unsafe(no_mangle)]
pub static NAME: Text = Text(c"Claude Tracing".as_ptr());
#[unsafe(no_mangle)]
pub static DESCRIPTION: Text = Text(c"Claude Tracing framework for DX12 and Vulkan games: memory log and frame capture. Writes claudetracing.log.".as_ptr());

/// A lock that a panic elsewhere can't take away.
fn lock<T>(m: &Mutex<T>) -> MutexGuard<'_, T> {
    m.lock().unwrap_or_else(|e| e.into_inner())
}

struct Host {
    dir: PathBuf,
    log: Mutex<Option<std::fs::File>>,
    profile: &'static profile::Profile,
    renodx: AtomicBool,
    start: Instant,
}
static HOST: OnceLock<Host> = OnceLock::new();

fn log(line: &str) {
    if let Some(f) = HOST.get().and_then(|h| lock(&h.log).as_ref().and_then(|f| f.try_clone().ok())).as_mut() {
        let _ = writeln!(f, "{line}");
    }
}

/// What the game has made. Handles are ReShade's.
#[derive(Default)]
struct Game {
    resources: Resources,
    views: world::Map<u64, u64>,
    mapped: world::Map<u64, (usize, usize)>,
    memory: memory::Tracker,
}
static GAME: LazyLock<RwLock<Game>> = LazyLock::new(Default::default);
static NOTES: LazyLock<Mutex<capture::Notes>> = LazyLock::new(Default::default);
static TABLES: LazyLock<inputs::Tables> = LazyLock::new(Default::default);
/// The traced light is wanted and possible: draws are collected.
static COLLECTING: AtomicBool = AtomicBool::new(false);
/// Where this game keeps its camera and its objects; or why that isn't known.
static RECIPE: RwLock<Option<Result<recipe::Recipe, String>>> = RwLock::new(None);
/// What the lists that were handed in have drawn since the last picture.
#[derive(Default)]
struct Collected {
    seen: Vec<live::Seen>,
    gaps: HashMap<world::Gap, u32>,
    /// By depth texture: triangles drawn with it onto a picture.
    triangles: world::Map<u64, u64>,
    /// By depth texture of a shadow map: how many draws, and the line its camera looks along, if that is a parallel one.
    shadows: world::Map<u64, (u32, Option<[f32; 3]>)>,
    /// By depth texture: the camera of the list with the most draws, and how many those are.
    cameras: world::Map<u64, (u32, inputs::Matrix)>,
    /// The state that each depth texture was last put in.
    states: world::Map<u64, u32>,
}
static COLLECTED: LazyLock<Mutex<Collected>> = LazyLock::new(Default::default);
#[derive(Clone, Copy, Default)]
struct Pipeline {
    shaders: Shaders,
    layout: Option<live::Layout>,
}
static PIPELINES: LazyLock<RwLock<world::Map<u64, Pipeline>>> = LazyLock::new(Default::default);
fn game() -> std::sync::RwLockReadGuard<'static, Game> {
    GAME.read().unwrap_or_else(|e| e.into_inner())
}
fn game_mut() -> std::sync::RwLockWriteGuard<'static, Game> {
    GAME.write().unwrap_or_else(|e| e.into_inner())
}

/// The game's device. Others are left alone: RenoDX can make one of its own to present with.
static DEVICE: AtomicUsize = AtomicUsize::new(0);
static FRAME: AtomicU64 = AtomicU64::new(0);
fn is_ours(device: Obj) -> bool {
    device.0 as usize == DEVICE.load(Relaxed)
}
fn supported(device: Obj) -> bool {
    device.api() != GraphicsApi::Other
}

// ---- device and resources -----------------------------------------------------------------------------------
extern "C" fn on_init_device(device: Obj) {
    if !supported(device) || DEVICE.compare_exchange(0, device.0 as usize, Relaxed, Relaxed).is_err() {
        return;
    }
    let (vendor, id) = device.gpu_ids();
    log(&format!("[gpu] The game runs on {:?}, card {vendor:04x}:{id:04x}.", device.api()));
}
extern "C" fn on_destroy_device(device: Obj) {
    if is_ours(device)
        && let Some(h) = HOST.get()
    {
        card::device_gone(&h.dir);
    }
    if DEVICE.compare_exchange(device.0 as usize, 0, Relaxed, Relaxed).is_ok() {
        *game_mut() = Game::default();
        PIPELINES.write().unwrap_or_else(|e| e.into_inner()).clear();
        *lock(&NOTES) = Default::default();
        TABLES.clear();
        *lock(&COLLECTED) = Default::default();
        COLLECTING.store(false, Relaxed);
    }
}
extern "C" fn on_init_resource(device: Obj, desc: *const ResourceDesc, _: *const c_void, _: u32, resource: u64) {
    if is_ours(device) && !desc.is_null() && !card::ours() {
        // SAFETY: ReShade passes a valid description.
        let d = unsafe { *desc };
        let mut g = game_mut();
        g.memory.made(&d);
        if let Some(old) = g.resources.insert(resource, d) {
            g.memory.freed(&old);
        }
    }
}
/// On Vulkan a buffer can only be copied if that was asked for when it was made.
extern "C" fn on_create_resource(device: Obj, desc: *mut ResourceDesc, _: *const c_void, _: u32) -> bool {
    if is_ours(device) && device.api() == GraphicsApi::Vulkan && !card::ours() && let Some(d) = unsafe { desc.as_mut() } {
        const MESH: u32 = usage::VERTEX_BUFFER | usage::INDEX_BUFFER;
        if d.kind == reshade::kind::BUFFER && d.usage & MESH != 0 && d.usage & usage::COPY_SOURCE == 0 {
            d.usage |= usage::COPY_SOURCE;
            return true;
        }
    }
    false
}
extern "C" fn on_destroy_swapchain(swapchain: Obj, _resize: bool) {
    if is_ours(swapchain.device()) {
        // The picture's textures can only go when nothing holds them any more.
        card::live_stop();
    }
}
extern "C" fn on_destroy_resource(device: Obj, resource: u64) {
    if is_ours(device) {
        let mut g = game_mut();
        g.mapped.remove(&resource);
        if let Some(d) = g.resources.remove(&resource) {
            g.memory.freed(&d);
            drop(g);
            if COLLECTING.load(Relaxed) {
                card::goes(resource, d.kind == reshade::kind::BUFFER);
            }
        }
    }
}
extern "C" fn on_init_view(device: Obj, resource: u64, _: u32, _: *const c_void, view: u64) {
    if is_ours(device) && resource != 0 {
        game_mut().views.insert(view, resource);
    }
}
extern "C" fn on_destroy_view(device: Obj, view: u64) {
    if is_ours(device) {
        game_mut().views.remove(&view);
    }
}
extern "C" fn on_map(device: Obj, resource: u64, offset: u64, size: u64, _access: u32, data: *const *const u8) {
    if !is_ours(device) || data.is_null() {
        return;
    }
    // SAFETY: `data` is where ReShade put the address.
    let at = unsafe { *data } as usize;
    let mut g = game_mut();
    let Some(d) = g.resources.get(&resource) else { return };
    let size = size.min(d.buffer_size().saturating_sub(offset)) as usize;
    if at != 0 && size > 0 {
        g.mapped.insert(resource, (at, size));
    }
}
extern "C" fn on_unmap(device: Obj, resource: u64) {
    if is_ours(device) {
        game_mut().mapped.remove(&resource);
    }
}
extern "C" fn on_init_pipeline(device: Obj, _layout: u64, count: u32, subobjects: *const PipelineSubobject, pipeline: u64) {
    if !is_ours(device) || subobjects.is_null() || card::ours() {
        return;
    }
    let mut s = Shaders::default();
    let mut layout = String::new();
    let (mut elements, mut triangles): (&[reshade::InputElement], bool) = (&[], true);
    // SAFETY: ReShade passes `count` subobjects, whose kind says what they point to.
    for o in unsafe { std::slice::from_raw_parts(subobjects, count as usize) } {
        let slot = match o.kind {
            subobject::VERTEX_SHADER => &mut s.vs,
            subobject::PIXEL_SHADER => &mut s.ps,
            subobject::COMPUTE_SHADER => &mut s.cs,
            subobject::INPUT_LAYOUT => {
                elements = unsafe { slice(o.data.cast(), o.count) };
                layout = capture::describe_vertices(elements);
                continue;
            }
            subobject::TOPOLOGY => {
                const LIST: u32 = 4;
                triangles = unsafe { o.data.cast::<u32>().as_ref() }.is_none_or(|t| *t == LIST);
                continue;
            }
            _ => continue,
        };
        if let Some(d) = unsafe { o.data.cast::<ShaderDesc>().as_ref() }
            && !d.code.is_null()
        {
            let code = unsafe { std::slice::from_raw_parts(d.code, d.code_size) };
            *slot = capture::crc32(code);
            // Games make thousands of pipelines from few shaders, and on many threads: each shader is read once, unlocked.
            if !lock(&NOTES).interface.contains_key(slot) {
                let text = shader_info::describe(code);
                lock(&NOTES).interface.insert(*slot, text);
            }
        }
    }
    if s.vs != 0 && !layout.is_empty() {
        lock(&NOTES).vertices.entry(s.vs).or_default().insert(layout);
    }
    if s != Shaders::default() {
        PIPELINES.write().unwrap_or_else(|e| e.into_inner()).insert(pipeline, Pipeline { shaders: s, layout: live::Layout::of(elements, triangles) });
    }
}
extern "C" fn on_destroy_pipeline(device: Obj, pipeline: u64) {
    if is_ours(device) {
        PIPELINES.write().unwrap_or_else(|e| e.into_inner()).remove(&pipeline);
    }
}

// ---- command lists ------------------------------------------------------------------------------------------
/// A draw's own offsets. Kept in place: this is written with every draw.
#[derive(Clone, Copy, Default)]
struct Offsets([u32; 15], u32);
impl Offsets {
    fn set(&mut self, from: &[u32]) {
        self.1 = from.len().min(self.0.len()) as u32;
        self.0.iter_mut().zip(from).for_each(|(o, f)| *o = *f);
    }
    fn all(&self) -> &[u32] {
        &self.0[..self.1 as usize]
    }
}
/// Kept with each command list. The game records a list on one thread at a time, so no lock is needed.
#[derive(Default)]
struct List {
    graphics: u64,
    compute: u64,
    color: Vec<u64>,
    depth: u64,
    /// Buffer, offset, and whether an index has 32 bits.
    index: (u64, u64, bool),
    vertex: (u64, u64, u32),
    reads: Vec<u64>,
    writes: Vec<u64>,
    passes: Vec<Pass>,
    /// By set, for graphics and for compute: the table, and the draw's own offsets that came with it.
    tables: [Vec<(u64, Offsets)>; 2],
    /// Descriptors given without a table.
    pushed: [Vec<([u32; 3], inputs::Bound)>; 2],
    push: Vec<u8>,
    /// By shaders, and whether onto a picture.
    sampled: HashMap<(Shaders, bool), u32>,
    collected: Collected,
}
static RECORDING: AtomicBool = AtomicBool::new(false);

fn list<'a>(cl: Obj) -> Option<&'a mut List> {
    // SAFETY: only `on_init_list` puts a value here, and only `on_destroy_list` frees it.
    unsafe { (cl.get_private() as *mut List).as_mut() }
}
extern "C" fn on_init_list(cl: Obj) {
    if is_ours(cl.device()) && cl.get_private() == 0 && !card::ours() {
        cl.set_private(Box::into_raw(Box::<List>::default()) as u64);
    }
}
extern "C" fn on_destroy_list(cl: Obj) {
    let p = cl.get_private() as *mut List;
    if !p.is_null() {
        cl.set_private(0);
        // SAFETY: made by `on_init_list`, and no longer reachable.
        drop(unsafe { Box::from_raw(p) });
    }
}
extern "C" fn on_reset_list(cl: Obj) {
    if let Some(l) = list(cl) {
        // Begun anew, with the room it already has: games do this for every list in every frame.
        let mut old = std::mem::take(l);
        old.tables.iter_mut().for_each(Vec::clear);
        old.pushed.iter_mut().for_each(Vec::clear);
        old.push.clear();
        old.collected.seen.clear();
        old.collected.cameras.clear();
        old.collected.triangles.clear();
        old.collected.shadows.clear();
        (l.tables, l.pushed, l.push) = (old.tables, old.pushed, old.push);
        (l.collected.seen, l.collected.cameras) = (old.collected.seen, old.collected.cameras);
        (l.collected.triangles, l.collected.shadows) = (old.collected.triangles, old.collected.shadows);
    }
}
unsafe fn slice<'a, T>(p: *const T, n: u32) -> &'a [T] {
    if p.is_null() { &[] } else { unsafe { std::slice::from_raw_parts(p, n as usize) } }
}
extern "C" fn on_bind_targets(cl: Obj, count: u32, rtvs: *const u64, dsv: u64) {
    if let Some(l) = list(cl) {
        l.color.clear();
        // SAFETY: `count` views, as with all arrays below.
        l.color.extend_from_slice(unsafe { slice(rtvs, count) });
        l.depth = dsv;
    }
}
extern "C" fn on_render_pass(cl: Obj, count: u32, rts: *const RenderPassTarget, ds: *const RenderPassTarget, _flags: u32) -> bool {
    if let Some(l) = list(cl) {
        l.color.clear();
        l.color.extend(unsafe { slice(rts, count) }.iter().map(|t| t.view));
        l.depth = unsafe { ds.as_ref() }.map_or(0, |d| d.view);
    }
    false
}
extern "C" fn on_bind_pipeline(cl: Obj, stages: u32, pipeline: u64) {
    if let Some(l) = list(cl) {
        if stages & (stage::VERTEX | stage::PIXEL) != 0 {
            l.graphics = pipeline;
        }
        if stages & stage::COMPUTE != 0 {
            l.compute = pipeline;
        }
    }
}
extern "C" fn on_index_buffer(cl: Obj, buffer: u64, offset: u64, size: u32) {
    if let Some(l) = list(cl) {
        l.index = (buffer, offset, size == 4);
    }
}
extern "C" fn on_vertex_buffers(cl: Obj, first: u32, count: u32, buffers: *const u64, offsets: *const u64, strides: *const u32) {
    if first != 0 || count == 0 || buffers.is_null() {
        return;
    }
    if let Some(l) = list(cl) {
        // Vulkan pipelines can hold the strides themselves; ReShade then passes none.
        let at = |p: *const u64| unsafe { p.as_ref() }.copied().unwrap_or(0);
        l.vertex = (at(buffers), at(offsets), unsafe { strides.as_ref() }.copied().unwrap_or(0));
    }
}
/// Where a table's binding lies, for this API. None: not followed.
fn place(device: Obj) -> impl Fn(u64, u32, u32) -> Option<inputs::Place> {
    let vulkan = device.api() == GraphicsApi::Vulkan;
    move |table, binding, array| {
        if vulkan {
            return inputs::vulkan_place(table, binding, array);
        }
        Some(device.heap_place(table, binding, array)).filter(|p| p.0 != 0)
    }
}
extern "C" fn on_update_tables(device: Obj, count: u32, updates: *const reshade::TableUpdate) -> bool {
    if is_ours(device) && !card::ours() {
        let place = place(device);
        // SAFETY: as ReShade passes them.
        unsafe { slice(updates, count).iter().filter(|u| u.table != 0).for_each(|u| TABLES.update(u, &place)) };
    }
    false
}
extern "C" fn on_copy_tables(device: Obj, count: u32, copies: *const reshade::TableCopy) -> bool {
    if is_ours(device) && !card::ours() {
        let place = place(device);
        unsafe { slice(copies, count) }.iter().for_each(|c| TABLES.copy(c, &place));
    }
    false
}
extern "C" fn on_bind_tables(cl: Obj, stages: u32, _layout: u64, first: u32, count: u32, tables: *const u64, offsets: u32, offset: *const u32) {
    let Some(l) = list(cl) else { return };
    let of = &mut l.tables[(stages == stage::SHADER_COMPUTE) as usize];
    for (i, t) in unsafe { slice(tables, count) }.iter().enumerate().take(16) {
        let at = first as usize + i;
        if at >= of.len() {
            of.resize(at.min(63) + 1, Default::default());
        }
        // Vulkan gives one row of offsets for all sets of a call; they are dealt out when a draw is looked at.
        if let Some(o) = of.get_mut(at) {
            o.0 = *t;
            o.1.set(if i == 0 { unsafe { slice(offset, offsets) } } else { &[] });
        }
    }
}
extern "C" fn on_push_constants(cl: Obj, _stages: u32, _layout: u64, _param: u32, first: u32, count: u32, values: *const u32) {
    let Some(l) = list(cl) else { return };
    let (from, values) = (first as usize * 4, unsafe { slice(values, count.min(64)) });
    if from + values.len() * 4 <= 256 {
        l.push.resize(l.push.len().max(from + values.len() * 4), 0);
        values.iter().enumerate().for_each(|(i, v)| l.push[from + i * 4..][..4].copy_from_slice(&v.to_le_bytes()));
    }
}
extern "C" fn on_push_descriptors(cl: Obj, stages: u32, _layout: u64, param: u32, update: *const reshade::TableUpdate) {
    if !RECORDING.load(Relaxed) && !COLLECTING.load(Relaxed) {
        return;
    }
    if let (Some(l), Some(u)) = (list(cl), unsafe { update.as_ref() }) {
        let of = &mut l.pushed[(stages == stage::SHADER_COMPUTE) as usize];
        for i in 0..u.count.min(16) {
            // SAFETY: as ReShade passes it.
            if let Some(b) = unsafe { inputs::read(u, i) } {
                let at = [param, u.binding, u.array_offset + i];
                of.retain(|p| p.0 != at);
                of.push((at, b));
            }
        }
    }
}
/// What the next draw reads, as it is now.
fn sample(l: &List, compute: bool, device: Obj, g: &Game) -> inputs::Sample {
    use inputs::{Bound, KEPT, Read};
    let vulkan = device.api() == GraphicsApi::Vulkan;
    let mut reads = vec![];
    // The row of offsets that is being dealt out: whose, how many are gone, and the row.
    let mut own: (u32, u32, &[u32]) = (0, 0, &[]);
    let mut add = |at: [u32; 3], b: Bound, own: &mut (u32, u32, &[u32])| {
        if reads.len() >= 48 {
            return;
        }
        reads.push((at, match b {
            Bound::View(v) => match g.views.get(&v) {
                Some(r) => Read::Resource(*r),
                None => return,
            },
            Bound::Buffer(buffer, offset, size, moves) => {
                let from = own.2.get(own.1 as usize).filter(|_| moves).map(|o| (*o, (own.0, own.1)));
                own.1 += from.is_some() as u32;
                let offset = offset + from.map_or(0, |f| f.0 as u64);
                let mut bytes = vec![];
                if let Some(&(base, mapped)) = g.mapped.get(&buffer) {
                    let n = (mapped as u64).saturating_sub(offset).min(size).min(KEPT as u64) as usize;
                    bytes = vec![0; n];
                    if n == 0 || !read_memory(base + offset as usize, &mut bytes) {
                        bytes.clear();
                    }
                }
                Read::Constants { buffer, offset, size, bytes, own: from.map(|f| f.1) }
            }
        }));
    };
    for (set, (table, offsets)) in l.tables[compute as usize].iter().enumerate().filter(|(_, t)| t.0 != 0) {
        if !offsets.all().is_empty() {
            own = (set as u32, 0, offsets.all());
        }
        let all = if vulkan {
            TABLES.all_vulkan(*table)
        } else {
            let (heap, first) = device.heap_place(*table, 0, 0);
            TABLES.all_heap(heap, first)
        };
        all.into_iter().for_each(|(binding, array, b)| add([set as u32, binding, array], b, &mut own));
    }
    l.pushed[compute as usize].iter().for_each(|(at, b)| add(*at, *b, &mut (0, 0, &[])));
    inputs::Sample { reads, push: l.push.clone() }
}
extern "C" fn on_barrier(cl: Obj, count: u32, resources: *const u64, old: *const u32, new: *const u32) {
    let (recording, collecting) = (RECORDING.load(Relaxed), COLLECTING.load(Relaxed));
    if !(recording || collecting) || old.is_null() || new.is_null() || resources.is_null() {
        return;
    }
    let Some(l) = list(cl) else { return };
    if collecting {
        let g = game();
        for i in 0..count as usize {
            let (r, new) = unsafe { (*resources.add(i), *new.add(i)) };
            if g.resources.get(&r).is_some_and(|d| d.kind != reshade::kind::BUFFER && d.usage & usage::DEPTH_STENCIL != 0) {
                l.collected.states.insert(r, new);
            }
        }
    }
    if !recording {
        return;
    }
    for i in 0..count as usize {
        let (r, new) = unsafe { (*resources.add(i), *new.add(i)) };
        // Vulkan's GENERAL layout has the top bit alone: it can be written.
        let to = if new & usage::UNORDERED_ACCESS != 0 || new == 0x8000_0000 { &mut l.writes } else if new & usage::SHADER_RESOURCE != 0 { &mut l.reads } else { continue };
        if r != 0 && !to.contains(&r) {
            to.push(r);
        }
    }
}

/// Of this capture, so that it can't grow without end.
static SAMPLES: [AtomicU64; 2] = [const { AtomicU64::new(0) }; 2];
fn record(cl: Obj, compute: bool, fill: impl FnOnce(&List, &mut Pass)) {
    if !RECORDING.load(Relaxed) {
        return;
    }
    let Some(l) = list(cl) else { return };
    let shaders = PIPELINES.read().unwrap_or_else(|e| e.into_inner()).get(if compute { &l.compute } else { &l.graphics }).copied().unwrap_or_default().shaders;
    let mut p = Pass { compute, shaders, ..Default::default() };
    {
        let g = game();
        if !compute {
            p.color = l.color.iter().filter_map(|v| g.views.get(v)).copied().collect();
            p.depth = g.views.get(&l.depth).copied();
        }
        // Barriers name buffers too; only textures say something about a pass.
        let textures = |ids: &mut Vec<u64>| std::mem::take(ids).into_iter().filter(|r| g.resources.get(r).is_some_and(|d| d.kind != reshade::kind::BUFFER)).collect();
        (p.reads, p.writes) = (textures(&mut l.reads), textures(&mut l.writes));
    }
    fill(l, &mut p);
    // The first draws with each pair of shaders in this list. Shaders used in many lists are cut down in the report.
    // Shadow maps draw the same things with the same shaders, and first: they mustn't take the picture's share.
    let onto = compute || !p.color.is_empty();
    let n = l.sampled.entry((shaders, onto)).or_default();
    *n += 1;
    if *n <= 3 && FOLLOWING.load(Relaxed) && SAMPLES[onto as usize].fetch_add(1, Relaxed) < [1000, 2500][onto as usize] {
        p.samples.push(sample(l, compute, cl.device(), &game()));
    }
    match l.passes.last_mut() {
        Some(last) if last.continues(&p) => last.absorb(p),
        _ => l.passes.push(p),
    }
}
extern "C" fn on_draw(cl: Obj, vertices: u32, instances: u32, _: u32, _: u32) -> bool {
    record(cl, false, |_, p| {
        (p.draws, p.max_vertices, p.instanced) = (1, vertices, (instances > 1) as u32);
        p.triangles = vertices as u64 / 3 * instances as u64;
    });
    false
}
/// The numbers at a spot that the recipe names, as the next draw sees them. This runs for every draw: no copies on the way.
fn read_spot<const N: usize>(l: &List, spot: &recipe::Spot, device: Obj, vulkan: bool, g: &Game) -> Option<[f32; N]> {
    let (at, own, offset) = match spot {
        recipe::Spot::Push(n) => {
            let b = l.push.get(*n as usize..*n as usize + N * 4)?;
            return Some(std::array::from_fn(|i| f32::from_le_bytes(b[i * 4..][..4].try_into().unwrap())));
        }
        recipe::Spot::Constants { at, own, offset } => (at, own, *offset as u64),
    };
    let bound = match l.pushed[0].iter().find(|p| p.0 == *at) {
        Some(p) => p.1,
        None => {
            let table = l.tables[0].get(at[0] as usize)?.0;
            let place = if vulkan { inputs::vulkan_place(table, at[1], at[2])? } else { device.heap_place(table, at[1], at[2]) };
            TABLES.get(place)?
        }
    };
    let inputs::Bound::Buffer(buffer, from, _, _) = bound else { return None };
    let moved = match own {
        Some((set, n)) => *l.tables[0].get(*set as usize)?.1.all().get(*n as usize)? as u64,
        None => 0,
    };
    let &(base, size) = g.mapped.get(&buffer)?;
    let start = from + moved + offset;
    if start + N as u64 * 4 > size as u64 {
        return None;
    }
    // SAFETY: inside a buffer that the game has mapped, and that the draw it is recording right now reads.
    Some(unsafe { ((base + start as usize) as *const [f32; N]).read_unaligned() })
}
/// Takes a draw for the world of rays.
fn collect(cl: Obj, count: u32, instances: u32, first_index: u32, vertex_offset: i32) {
    use world::Gap;
    let Some(l) = list(cl) else { return };
    let recipe = RECIPE.read().unwrap_or_else(|e| e.into_inner());
    let (Some(Ok(recipe)), true) = (&*recipe, l.depth != 0) else { return };
    let p = PIPELINES.read().unwrap_or_else(|e| e.into_inner()).get(&l.graphics).copied().unwrap_or_default();
    let (device, g) = (cl.device(), game());
    let vulkan = device.api() == GraphicsApi::Vulkan;
    let colored = l.color.iter().any(|c| *c != 0);

    let depth = g.views.get(&l.depth).copied();
    if let (false, Some(depth)) = (colored, depth) {
        // Games keep every camera at the same spot: in a shadow map's pass the sun's is there.
        if let Some(s) = l.collected.shadows.get_mut(&depth) {
            s.0 += 1;
        } else {
            let line = read_spot::<16>(l, &recipe.camera, device, vulkan, &g).and_then(|m| inputs::parallel(&m, recipe.columns));
            l.collected.shadows.insert(depth, (1, line));
        }
    }
    if let (true, Some(depth)) = (colored, depth) {
        *l.collected.triangles.entry(depth).or_default() += count as u64 / 3 * instances as u64;
        let known = l.collected.cameras.get_mut(&depth);
        if let Some(c) = known {
            c.0 += 1;
        } else if let Some(d) = g.resources.get(&depth)
            && let Some(m) = read_spot::<16>(l, &recipe.camera, device, vulkan, &g)
            && let Some(c) = inputs::camera(&m, recipe.columns, d.width as f32 / d.height.max(1) as f32)
        {
            l.collected.cameras.insert(depth, (1, c));
        }
    }
    let taken = || {
        let layout = p.layout.ok_or(Gap::UnknownVertices)?;
        if layout.posed {
            return Err(Gap::Posed);
        }
        if instances > 1 {
            return Err(Gap::Instanced);
        }
        let (spot, rows) = recipe.objects.get(&p.shaders.vs).unwrap_or(&recipe.usual);
        let place = if *rows == 4 { read_spot::<16>(l, spot, device, vulkan, &g).and_then(|m| inputs::object(&m, 4)) } else { read_spot::<12>(l, spot, device, vulkan, &g).and_then(|m| inputs::object(&m, 3)) };
        let place = place.ok_or(Gap::NoTransform)?;
        let stride = if layout.stride != 0 { layout.stride } else { l.vertex.2 };
        let size = |b: u64| g.resources.get(&b).filter(|d| !vulkan || d.usage & usage::COPY_SOURCE != 0).map(|d| d.buffer_size());
        // Direct3D 12 can't copy from memory that the game writes by itself without a word; what lies there is drawn once.
        let (Some(indices), Some(vertices)) = (size(l.index.0), size(l.vertex.0)) else { return Err(Gap::UnknownVertices) };
        if !vulkan && (g.mapped.contains_key(&l.index.0) || g.mapped.contains_key(&l.vertex.0)) {
            return Err(Gap::UnknownVertices);
        }
        let offset = l.vertex.1 as i64 + vertex_offset as i64 * stride as i64;
        let mesh = MeshKey { index_buffer: l.index.0, index_offset: l.index.1, first_index, index_count: count, vertex_buffer: l.vertex.0, vertex_offset: offset, stride };
        let source = gather::Source {
            indices: gather::From::Card(l.index.0, indices), index_offset: l.index.1 + first_index as u64 * if l.index.2 { 4 } else { 2 }, index_count: count, wide: l.index.2,
            vertices: gather::From::Card(l.vertex.0, vertices), vertex_offset: offset, stride, position: layout.position, normal: layout.normal, scale: glam::Vec3::ONE, offset: glam::Vec3::ZERO,
        };
        Ok(live::Seen { mesh, source, place, colored })
    };
    match taken() {
        Ok(s) => l.collected.seen.push(s),
        Err(gap) => *l.collected.gaps.entry(gap).or_default() += 1,
    }
}
impl Collected {
    fn add(&mut self, o: &Collected) {
        self.seen.extend_from_slice(&o.seen);
        o.gaps.iter().for_each(|(k, n)| *self.gaps.entry(*k).or_default() += n);
        self.states.extend(&o.states);
        o.triangles.iter().for_each(|(k, n)| *self.triangles.entry(*k).or_default() += n);
        for (k, s) in &o.shadows {
            let mine = self.shadows.entry(*k).or_default();
            *mine = (mine.0 + s.0, mine.1.or(s.1));
        }
        for (k, c) in &o.cameras {
            let mine = self.cameras.entry(*k).or_insert(*c);
            if c.0 > mine.0 {
                *mine = *c;
            }
        }
    }
}
extern "C" fn on_draw_indexed(cl: Obj, count: u32, instances: u32, first_index: u32, vertex_offset: i32, _: u32) -> bool {
    if COLLECTING.load(Relaxed) {
        collect(cl, count, instances, first_index, vertex_offset);
    }
    record(cl, false, |l, p| {
        (p.draws, p.max_vertices, p.instanced) = (1, count, (instances > 1) as u32);
        p.triangles = count as u64 / 3 * instances as u64;
        p.meshes.push(MeshKey {
            index_buffer: l.index.0, index_offset: l.index.1, first_index, index_count: count,
            vertex_buffer: l.vertex.0, vertex_offset: l.vertex.1 as i64 + vertex_offset as i64 * l.vertex.2 as i64, stride: l.vertex.2,
        });
    });
    false
}
extern "C" fn on_dispatch(cl: Obj, x: u32, y: u32, z: u32) -> bool {
    record(cl, true, |_, p| p.groups = [x, y, z]);
    false
}
extern "C" fn on_indirect(cl: Obj, kind: u32, _buffer: u64, _offset: u64, count: u32, _stride: u32) -> bool {
    if COLLECTING.load(Relaxed) && matches!(kind, 0..=2) && let Some(l) = list(cl) {
        *l.collected.gaps.entry(world::Gap::DecidedOnCard).or_default() += count.max(1);
    }
    record(cl, !matches!(kind, 0..=2), |_, p| p.indirect = count.max(1));
    false
}

// ---- frame --------------------------------------------------------------------------------------------------
#[derive(Default)]
enum Step {
    #[default]
    Idle,
    Asked,
    /// Lists are recorded from here on, but this frame may hold some that were begun earlier.
    Warming,
    Collecting(Vec<Pass>),
}
#[derive(Default)]
struct Frame {
    step: Step,
    screen: (u32, u32),
    captures: u32,
    lists: u32,
    last_tick: f64,
    usage: memory::Usage,
    /// What the traced light says of itself.
    light: String,
}
/// Frames that still have to go well before the start with ray tracing counts as one that worked.
static STARTING: AtomicU64 = AtomicU64::new(0);
const GOOD_FRAMES: u64 = 100;
fn started_well() {
    if STARTING.swap(0, Relaxed) > 0
        && let Some(h) = HOST.get()
    {
        guard::Guard::new(&h.dir, guard::START).end();
    }
}
static FRAMES: LazyLock<Mutex<Frame>> = LazyLock::new(Default::default);

extern "C" fn on_execute(_queue: Obj, cl: Obj) {
    if COLLECTING.load(Relaxed) && let Some(l) = list(cl) {
        lock(&COLLECTED).add(&l.collected);
    }
    if RECORDING.load(Relaxed)
        && let Some(l) = list(cl)
    {
        let f = &mut *lock(&FRAMES);
        if let Step::Collecting(all) = &mut f.step {
            f.lists += 1;
            all.extend(l.passes.iter().map(|p| Pass { list: f.lists, ..p.clone() }));
        }
    }
}
/// A list inside a list: its passes happen here.
extern "C" fn on_execute_secondary(cl: Obj, inner: Obj) {
    if COLLECTING.load(Relaxed) && let (Some(l), Some(i)) = (list(cl), list(inner)) {
        l.collected.add(&i.collected);
    }
    if RECORDING.load(Relaxed)
        && let (Some(l), Some(i)) = (list(cl), list(inner))
    {
        l.passes.extend(i.passes.iter().cloned());
    }
}

/// The traced light for this picture. What it says is for the window.
fn traced_light(queue: Obj, swapchain: Obj, h: &Host, used: &memory::Usage) -> Option<String> {
    if !settings::on(Id::RayTracing) {
        if COLLECTING.swap(false, Relaxed) || card::live_runs() {
            card::live_stop();
            *lock(&COLLECTED) = Default::default();
        }
        return None;
    }
    if !FOLLOWING.load(Relaxed) {
        return Some("Tick \"Get ready for it\" and start the game again: what the game's draws read must be followed from the start.".into());
    }
    match &*RECIPE.read().unwrap_or_else(|e| e.into_inner()) {
        None => {
            ask_capture(&mut lock(&FRAMES));
            return Some("Looking for the game's camera and objects in one frame.".into());
        }
        Some(Err(e)) => return Some(format!("The scene wasn't found in the last frame capture: {e}. Capture another frame in the open, not in a menu.")),
        Some(Ok(_)) => {}
    }
    let device = queue.device();
    if card::testing() {
        COLLECTING.store(false, Relaxed);
        card::live_stop();
        return Some("Paused while the test runs.".into());
    }
    if !queue.draws() {
        return stop_light("The traced light can't run: the game shows its pictures from a queue that can't draw.".into());
    }
    if !card::live_runs() {
        match card::live_start(device, queue, &h.dir) {
            Ok(card) => log(&format!("[light] The traced light runs on {card}.")),
            Err(e) => return stop_light(format!("The traced light can't run: {e}.")),
        }
    }
    if !COLLECTING.swap(true, Relaxed) {
        return Some("Starting.".into());
    }
    let c = std::mem::take(&mut *lock(&COLLECTED));
    let (up, flip) = match &*RECIPE.read().unwrap_or_else(|e| e.into_inner()) {
        Some(Ok(r)) => (r.up, r.flip),
        _ => return None,
    };
    // The depth keeps its state until the game changes it.
    static STATES: LazyLock<Mutex<HashMap<u64, u32>>> = LazyLock::new(Default::default);
    lock(&STATES).extend(&c.states);
    // The player's view is the one with the most draws.
    let Some((&depth, &(_, inputs::Matrix::Camera { eye, forward, lens, .. }))) = c.cameras.iter().max_by_key(|c| c.1.0) else {
        card::live_flat();
        return Some(format!("No camera in this frame's {} draws: a menu, a map or a film.", c.seen.len()));
    };
    let picture = swapchain.back_buffer();
    let texture = |raw: u64, needs: u32, what: &str| {
        let d = *game().resources.get(&raw).ok_or(format!("the {what} isn't known"))?;
        let format = import::format(d.format).ok_or(format!("the {what}'s format {} can't be used", d.format))?;
        if d.usage & needs == 0 || d.samples > 1 || d.levels > 1 || d.depth_or_layers > 1 {
            return Err(format!("the {what} can't be read: use {:x}, {} samples, {} levels, {} layers", d.usage, d.samples, d.levels, d.depth_or_layers));
        }
        Ok(card::Texture { raw, size: (d.width, d.height), format })
    };
    let (p, d) = match (texture(picture, usage::COPY_SOURCE, "picture"), texture(depth, usage::SHADER_RESOURCE, "depth")) {
        (Ok(p), Ok(d)) => (p, d),
        (Err(e), _) | (_, Err(e)) => return stop_light(format!("The traced light can't run: {e}.")),
    };
    use settings::get;
    let transfer = match (swapchain.color_space(), p.format) {
        (3, _) => compose::Transfer::Pq,
        (_, wgpu::TextureFormat::Rgba16Float | wgpu::TextureFormat::Rgba8UnormSrgb | wgpu::TextureFormat::Bgra8UnormSrgb) => compose::Transfer::Light,
        _ => compose::Transfer::Srgb,
    };
    let show = [compose::Show::On, compose::Show::Split, compose::Show::Light, compose::Show::Match][get(Id::Show) as usize % 4];
    // The shadow map with the most in it is the sun's, or the moon's at night. It stays for frames without one.
    static LINE: Mutex<Option<[f32; 3]>> = Mutex::new(None);
    let line = c.shadows.values().filter(|s| s.1.is_some()).max_by_key(|s| s.0).and_then(|s| s.1);
    let line = { let mut l = lock(&LINE); *l = line.or(*l); *l };
    let (to_sun, sun_text) = match line.filter(|_| settings::on(Id::SunFound)) {
        Some(l) => { let v = live::sunward(l, up); (v, format!("Sun or moon: {:.0} degrees high, from the game's shadows.", v.y.asin().to_degrees())) }
        None => (live::to_sun(get(Id::SunHeight), get(Id::SunAround)), "Sun: by hand.".to_string()),
    };
    let wish = live::Wish {
        set: settings::trace_settings(get), scale: get(Id::RenderScale), show, transfer, strength: get(Id::Strength), to_sun, least: get(Id::Least) as u64 * 1000, sun: get(Id::SunPart), distance: get(Id::WorldDistance),
    };
    let give_up = match budget::decide(used.vram, used.vram_budget, card::live_bytes() as f64 / 1048576.0, 0.0) {
        budget::Action::Shrink(mb) => (mb as u64) << 20,
        _ => 0,
    };
    let triangles = c.triangles.get(&depth).copied().unwrap_or(0);
    let Some(cl) = queue.immediate() else { return stop_light("The traced light can't run: ReShade has no command list on this queue.".into()) };
    // ReShade puts both into states that the renderer knows, and back; its list also keeps the order with what is shown.
    let was = lock(&STATES).get(&depth).copied().unwrap_or(usage::DEPTH_WRITE);
    let readable = if device.api() == GraphicsApi::Vulkan { usage::DEPTH_READ | usage::SHADER_RESOURCE } else { usage::SHADER_RESOURCE };
    let both = [picture, depth];
    cl.barrier(&both, &[usage::PRESENT, was], &[usage::RENDER_TARGET, readable]);
    queue.flush();
    // SAFETY: both textures are the game's, alive, in the states just made; this is the thread that presents.
    let result = unsafe {
        card::live_frame(p, d, &wish, |b| game().resources.contains_key(&b), |picture, depth| live::Now {
            seen: c.seen, gaps: c.gaps.into_iter().collect(), eye: eye.into(), forward: forward.into(), lens, up, flip, picture, depth, give_up, triangles,
        })
    };
    cl.barrier(&both, &[usage::RENDER_TARGET, readable], &[usage::PRESENT, was]);
    queue.flush();
    match result {
        Ok(_) => card::live_text().map(|t| format!("{t}\n{sun_text}")),
        Err(e) => stop_light(format!("The traced light has ended: {e}.")),
    }
}
/// Switches it off and says why, once.
fn stop_light(why: String) -> Option<String> {
    log(&format!("[light] {why}"));
    COLLECTING.store(false, Relaxed);
    card::live_stop();
    settings::set(Id::RayTracing as usize, 0.0);
    lock(&FRAMES).light = why;
    None
}
/// Descriptor tables have been followed since the start.
static FOLLOWING: AtomicBool = AtomicBool::new(false);

extern "C" fn on_present(queue: Obj, swapchain: Obj, _: *const c_void, _: *const c_void, _: u32, _: *const c_void) {
    let device = queue.device();
    if !is_ours(device) {
        return;
    }
    if let Some(h) = HOST.get() {
        let (screen, used) = {
            let f = lock(&FRAMES);
            (f.screen, f.usage)
        };
        let scale = settings::get(Id::RenderScale);
        let size = if screen.0 == 0 { (960, 540) } else { ((screen.0 as f32 * scale) as u32, (screen.1 as f32 * scale) as u32) };
        let about = || format!("Game: {}, {:?}, back buffer {} x {}{}\n", h.profile.name, device.api(), screen.0, screen.1, if h.renodx.load(Relaxed) { ", with RenoDX" } else { "" });
        card::frame(device, queue, size, &used, about, &h.dir).iter().for_each(|l| log(l));
    }
    if let Some(h) = HOST.get() {
        let used = lock(&FRAMES).usage;
        if let Some(said) = traced_light(queue, swapchain, h, &used) {
            lock(&FRAMES).light = said;
        }
    }
    match STARTING.load(Relaxed) {
        0 => {}
        1 => started_well(),
        n => STARTING.store(n - 1, Relaxed),
    }
    let frame = FRAME.fetch_add(1, Relaxed) + 1;
    let mut f = lock(&FRAMES);
    f.step = match std::mem::take(&mut f.step) {
        Step::Idle => Step::Idle,
        Step::Asked => {
            RECORDING.store(true, Relaxed);
            SAMPLES.iter().for_each(|s| s.store(0, Relaxed));
            Step::Warming
        }
        Step::Warming => Step::Collecting(vec![]),
        Step::Collecting(passes) => {
            RECORDING.store(false, Relaxed);
            (f.captures, f.lists) = (f.captures + 1, 0);
            write_capture(&passes, f.screen, f.captures, frame, device.api());
            if FOLLOWING.load(Relaxed) {
                let learned = recipe::learn(&passes, f.screen.0 as f32 / f.screen.1.max(1) as f32);
                log(&match &learned { Ok(r) => format!("[light] Found: {}.", r.text()), Err(e) => format!("[light] The scene wasn't found in this frame: {e}.") });
                let mut known = RECIPE.write().unwrap_or_else(|e| e.into_inner());
                // A capture of a menu doesn't take away what was learned.
                if learned.is_ok() || !matches!(&*known, Some(Ok(_))) {
                    *known = Some(learned);
                }
            }
            Step::Idle
        }
    };
    let Some(t) = HOST.get().map(|h| h.start.elapsed().as_secs_f64()) else { return };
    if t - f.last_tick >= 1.0 {
        f.last_tick = t;
        f.usage = memory::read(device.gpu_ids());
        let limits = memory::Limits { interval: settings::get(Id::LogInterval) as f64, burst_mb: settings::get(Id::BurstMb) as f64, spill_mb: settings::get(Id::SpillMb) as f64 };
        let lines = game_mut().memory.tick(t, frame, &f.usage, &limits);
        lines.iter().for_each(|l| log(l));
        check_mods();
    }
}

fn write_capture(passes: &[Pass], screen: (u32, u32), number: u32, frame: u64, api: GraphicsApi) {
    let Some(h) = HOST.get() else { return };
    let g = game();
    let renodx = if h.renodx.load(Relaxed) { " RenoDX is loaded: formats can be its upgraded ones, and shaders its replacements." } else { "" };
    let notes = lock(&NOTES);
    let report = capture::Report {
        notes: &notes, passes, resources: &g.resources, screen,
        head: format!("Claude Tracing {}, {}, {api:?}, frame {frame}, {} runs of draws and dispatches.{renodx}", env!("CARGO_PKG_VERSION"), h.profile.name, passes.len()),
        camera: if settings::on(Id::CaptureCamera) { find_camera(&g, screen) } else { String::new() },
    };
    let name = format!("claudetracing_frame_{number}.txt");
    match std::fs::write(h.dir.join(&name), report.text()) {
        Ok(()) => log(&format!("[capture] Frame {frame} written to {name}: {} runs.", passes.len())),
        Err(e) => log(&format!("[capture] {name} could not be written: {e}")),
    }
}

/// Copies from the game's memory; false when it isn't there any more.
#[cfg(windows)]
fn read_memory(at: usize, to: &mut [u8]) -> bool {
    use windows::Win32::System::{Diagnostics::Debug::ReadProcessMemory, Threading::GetCurrentProcess};
    // SAFETY: this call checks the address itself instead of crashing.
    unsafe { ReadProcessMemory(GetCurrentProcess(), at as _, to.as_mut_ptr().cast(), to.len(), None) }.is_ok()
}
#[cfg(not(windows))]
fn read_memory(at: usize, to: &mut [u8]) -> bool {
    // SAFETY: only the tests run here, and their buffers stay.
    unsafe { std::ptr::copy_nonoverlapping(at as *const u8, to.as_mut_ptr(), to.len()) };
    true
}

fn find_camera(g: &Game, screen: (u32, u32)) -> String {
    const CHUNK: usize = 1 << 20;
    const MOST: usize = 256 << 20;
    let (mut left, mut skipped, mut buf, mut out) = (MOST, 0, vec![0u8; CHUNK + 48], String::new());
    let mut buffers: Vec<_> = g.mapped.iter().collect();
    buffers.sort_by_key(|(id, (_, size))| (*size, **id)); // constants live in the small ones
    for (id, &(at, size)) in buffers {
        if size > left {
            skipped += 1;
            continue;
        }
        left -= size;
        let mut hits = vec![];
        for base in (0..size).step_by(CHUNK) {
            let n = (size - base).min(CHUNK + 48); // 48: a matrix across the edge of two chunks
            if !read_memory(at + base, &mut buf[..n]) {
                break;
            }
            camera::scan(&buf[..n], base, screen.0 as f32 / screen.1.max(1) as f32, &mut hits);
        }
        for h in hits.iter().take(16) {
            let plane = |p: Option<f32>| p.map_or("infinite".into(), |v| format!("{v:.3}"));
            let [near, far] = h.planes(1.0);
            out += &format!("  buffer {id:x} ({size} bytes) + {:#x}: {} vectors, vertical view {:.1} degrees, near {}, far {}, jitter {:.6} {:.6}\n", h.offset,
                if h.transposed { "column" } else { "row" }, h.vertical_fov(), plane(near), plane(far), h.jitter[0], h.jitter[1]);
        }
        if hits.len() > 16 {
            out += &format!("  buffer {id:x}: {} more\n", hits.len() - 16);
        }
    }
    if out.is_empty() {
        out += "  no projection matrix in the mapped upload buffers\n";
    }
    if skipped > 0 {
        out += &format!("  {skipped} large buffers were not searched\n");
    }
    out
}

extern "C" fn on_reshade_present(runtime: Obj) {
    if !is_ours(runtime.device()) {
        return;
    }
    let (mut w, mut h) = (0u32, 0u32);
    runtime.screen_size(&mut w, &mut h);
    let mut f = lock(&FRAMES);
    if w > 0 && h > 0 {
        f.screen = (w, h);
    }
    if runtime.key_pressed(settings::get(Id::CompareKey) as u32) {
        let on = settings::on(Id::Strength);
        static WAS: std::sync::atomic::AtomicU32 = std::sync::atomic::AtomicU32::new(0);
        // Back to the strength it had.
        let was = f32::from_bits(WAS.swap(settings::get(Id::Strength).to_bits(), Relaxed));
        settings::set(Id::Strength as usize, if on { 0.0 } else if was > 0.0 { was } else { 1.0 });
    }
    if runtime.key_pressed(settings::get(Id::CaptureKey) as u32) {
        ask_capture(&mut f);
    }
}
fn ask_capture(f: &mut Frame) {
    if matches!(f.step, Step::Idle) {
        f.step = Step::Asked;
    }
}

// ---- window -------------------------------------------------------------------------------------------------
extern "C" fn draw_window(_runtime: Obj) {
    let (Some(ui), Some(h)) = (reshade::api().and_then(|a| a.imgui), HOST.get()) else { return };
    let warn = [1.0, 0.8, 0.3, 1.0];
    ui.text(&format!("Claude Tracing {}, profile: {}", env!("CARGO_PKG_VERSION"), h.profile.name));
    ui.text(h.profile.notes);
    if DEVICE.load(Relaxed) == 0 {
        ui.text_colored(warn, "No Direct3D 12 or Vulkan device: this game runs on another API.");
        return;
    }
    if h.renodx.load(Relaxed) {
        ui.text("RenoDX is loaded: HDR and tonemapping are left to it.");
    }
    let (u, busy) = {
        let f = lock(&FRAMES);
        (f.usage, !matches!(f.step, Step::Idle))
    };
    ui.text(&format!("RAM {:.0} MB   video memory {:.0} of {:.0} MB   in system RAM {:.0} MB", u.ram, u.vram, u.vram_budget, u.shared));
    ui.text(&format!("The game made: {}", game().memory.live_text()));
    ui.text(&format!("Not from the game (ReShade, its effects, the driver): {:.0} MB", game().memory.outside(&u)));
    if ui.button(if busy { "Capturing..." } else { "Capture frame" }) {
        ask_capture(&mut lock(&FRAMES));
    }
    ui.same_line();
    if ui.button("Reset all settings") {
        settings::reset();
    }
    let (progress, said) = card::status();
    let label = progress.map_or("Test the graphics card".into(), |p| format!("Testing: {:.0} %", p * 100.0));
    if ui.button(&label) {
        card::ask_test(false);
    }
    ui.tooltip("Ray tracing on the game's own device with a made-up scene: are the answers right, and how fast is each preset at your resolution? The picture doesn't change. The game stutters for some seconds.");
    if progress.is_none() {
        ui.same_line();
        if ui.button("Whole safe test") {
            card::ask_test(true);
        }
        ui.tooltip("The same, then every preset for some seconds beside the game, one after the other: what it costs in frame time and video memory. One that slows the game to a third or pushes memory out of the card is ended at once. The picture doesn't change. Takes about a minute.");
    }
    if !said.is_empty() {
        ui.text(&said);
    }
    ui.separator();
    for (i, p) in settings::PRESETS.iter().enumerate() {
        if i > 0 {
            ui.same_line();
        }
        if ui.button(p.name) {
            p.values.iter().for_each(|(id, v)| settings::set(*id as usize, *v));
        }
    }
    let light = lock(&FRAMES).light.clone();
    if !light.is_empty() {
        ui.text(&light);
    }
    ui.text_colored(warn, "The traced light is a preview. Greyed settings do nothing yet.");
    let (mut section, mut open) = ("", false);
    for (i, o) in settings::OPTIONS.iter().enumerate() {
        if o.section != section {
            section = o.section;
            open = ui.header(section);
        }
        if !open {
            continue;
        }
        ui.disabled(!o.live, || draw_option(&ui, i, o));
        if !o.tip.is_empty() {
            ui.tooltip(o.tip);
        }
    }
}
fn draw_option(ui: &imgui::Ui, i: usize, o: &settings::Opt) {
    const KEYS: [&str; 12] = ["F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12"];
    let mut v = settings::value(i);
    let mut n = v as i32;
    let changed = match o.kind {
        Kind::Check => {
            let mut b = v != 0.0;
            let c = ui.checkbox(o.label, &mut b);
            n = b as i32;
            c
        }
        Kind::Int => ui.slider_int(o.label, &mut n, o.lo as i32, o.hi as i32, o.fmt),
        Kind::Float => ui.slider(o.label, &mut v, o.lo, o.hi, o.fmt),
        Kind::List(choices) => ui.combo(o.label, &mut n, choices),
        Kind::Key => {
            n -= 0x70;
            let c = ui.combo(o.label, &mut n, &KEYS);
            n += 0x70;
            c
        }
    };
    if changed {
        settings::set(i, if o.kind == Kind::Float { v } else { n as f32 });
    }
}

// ---- start --------------------------------------------------------------------------------------------------
/// For tests: the device of a made-up game.
#[doc(hidden)]
pub fn stand_in(r: render::Renderer, name: String) {
    card::stand_in(r, name);
}
/// Starts the add-on. `dir`: where its files go; `exe`: the game's file name.
pub fn start(module: *mut c_void, exports: reshade::Exports, dir: PathBuf, exe: &str) -> bool {
    if !reshade::connect(module, exports) {
        return false;
    }
    let api = reshade::api().unwrap();
    settings::load(|key| api.get_config(settings::SECTION, key));
    let file = std::fs::File::create(dir.join("claudetracing.log")).ok();
    let profile = profile::find(exe);
    let _ = HOST.set(Host { dir, log: Mutex::new(file), profile, renodx: AtomicBool::new(false), start: Instant::now() });
    log(&format!("Claude Tracing {}. Game: {exe}, profile: {}. Window: {}.", env!("CARGO_PKG_VERSION"), profile.name, if api.imgui.is_some() { "yes" } else { "no, this ReShade has another version of it" }));

    let dir = &HOST.get().unwrap().dir;
    for note in [guard::TEST, guard::START] {
        if let Some(what) = guard::Guard::new(dir, note).left_over() {
            log(&format!("[guard] The game ended during {what} last time. Ray tracing in the game's device is switched off; it can be switched on again in the window."));
            settings::set(Id::RtDevice as usize, 0.0);
            settings::set(Id::RayTracing as usize, 0.0);
        }
    }
    if settings::on(Id::RtDevice) {
        if guard::Guard::new(dir, guard::START).begin("the start with ray tracing in its device") {
            STARTING.store(GOOD_FRAMES, Relaxed);
            switch_on_ray_tracing();
        } else {
            log("[rt] Not switched on: the add-on's folder can't be written to, so a crash couldn't be noticed.");
        }
    }

    macro_rules! on { ($($ev:ident $f:ident as fn($($t:ty),*) $(-> $r:ty)?;)*) => { $(api.on(event::$ev, $f as extern "C" fn($($t),*) $(-> $r)? as *const c_void);)* } }
    on! {
        INIT_DEVICE on_init_device as fn(Obj);
        DESTROY_DEVICE on_destroy_device as fn(Obj);
        INIT_RESOURCE on_init_resource as fn(Obj, *const ResourceDesc, *const c_void, u32, u64);
        DESTROY_RESOURCE on_destroy_resource as fn(Obj, u64);
        INIT_RESOURCE_VIEW on_init_view as fn(Obj, u64, u32, *const c_void, u64);
        DESTROY_RESOURCE_VIEW on_destroy_view as fn(Obj, u64);
        MAP_BUFFER_REGION on_map as fn(Obj, u64, u64, u64, u32, *const *const u8);
        UNMAP_BUFFER_REGION on_unmap as fn(Obj, u64);
        INIT_PIPELINE on_init_pipeline as fn(Obj, u64, u32, *const PipelineSubobject, u64);
        DESTROY_PIPELINE on_destroy_pipeline as fn(Obj, u64);
        INIT_COMMAND_LIST on_init_list as fn(Obj);
        DESTROY_COMMAND_LIST on_destroy_list as fn(Obj);
        RESET_COMMAND_LIST on_reset_list as fn(Obj);
        BARRIER on_barrier as fn(Obj, u32, *const u64, *const u32, *const u32);
        BEGIN_RENDER_PASS on_render_pass as fn(Obj, u32, *const RenderPassTarget, *const RenderPassTarget, u32) -> bool;
        BIND_RENDER_TARGETS on_bind_targets as fn(Obj, u32, *const u64, u64);
        BIND_PIPELINE on_bind_pipeline as fn(Obj, u32, u64);
        BIND_INDEX_BUFFER on_index_buffer as fn(Obj, u64, u64, u32);
        BIND_VERTEX_BUFFERS on_vertex_buffers as fn(Obj, u32, u32, *const u64, *const u64, *const u32);
        DRAW on_draw as fn(Obj, u32, u32, u32, u32) -> bool;
        DRAW_INDEXED on_draw_indexed as fn(Obj, u32, u32, u32, i32, u32) -> bool;
        DISPATCH on_dispatch as fn(Obj, u32, u32, u32) -> bool;
        DRAW_OR_DISPATCH_INDIRECT on_indirect as fn(Obj, u32, u64, u64, u32, u32) -> bool;
        EXECUTE_COMMAND_LIST on_execute as fn(Obj, Obj);
        EXECUTE_SECONDARY on_execute_secondary as fn(Obj, Obj);
        PRESENT on_present as fn(Obj, Obj, *const c_void, *const c_void, u32, *const c_void);
        RESHADE_PRESENT on_reshade_present as fn(Obj);
        DESTROY_SWAPCHAIN on_destroy_swapchain as fn(Obj, bool);
    }
    if settings::on(Id::LiveReady) {
        on! { CREATE_RESOURCE on_create_resource as fn(Obj, *mut ResourceDesc, *const c_void, u32) -> bool; }
    }
    if settings::on(Id::CaptureReads) || settings::on(Id::LiveReady) {
        FOLLOWING.store(true, Relaxed);
        on! {
            UPDATE_DESCRIPTOR_TABLES on_update_tables as fn(Obj, u32, *const reshade::TableUpdate) -> bool;
            COPY_DESCRIPTOR_TABLES on_copy_tables as fn(Obj, u32, *const reshade::TableCopy) -> bool;
            BIND_DESCRIPTOR_TABLES on_bind_tables as fn(Obj, u32, u64, u32, u32, *const u64, u32, *const u32);
            PUSH_CONSTANTS on_push_constants as fn(Obj, u32, u64, u32, u32, u32, *const u32);
            PUSH_DESCRIPTORS on_push_descriptors as fn(Obj, u32, u64, u32, *const reshade::TableUpdate);
        }
    }
    (api.f.register_overlay)(c"Claude Tracing".as_ptr(), draw_window);
    true
}
pub fn stop() {
    started_well(); // the player quit early: not a crash
    #[cfg(windows)]
    hook::remove();
    if let Some(a) = reshade::api() {
        a.disconnect();
    }
    if let Some(h) = HOST.get() {
        *lock(&h.log) = None;
    }
}
pub fn name() -> &'static CStr {
    // SAFETY: a constant with a terminator.
    unsafe { CStr::from_ptr(NAME.0) }
}

#[cfg(windows)]
fn switch_on_ray_tracing() {
    if !hook::install() {
        log("[rt] No Vulkan here to switch ray tracing on in. On Direct3D 12 that isn't needed.");
    }
}
#[cfg(not(windows))]
fn switch_on_ray_tracing() {}

#[cfg(windows)]
mod entry;
#[cfg(windows)]
use entry::check_mods;
#[cfg(not(windows))]
fn check_mods() {}
