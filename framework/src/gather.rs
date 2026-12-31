//! The world for rays on the card: takes over the game's meshes, builds their ray structures, and puts them in place each
//! frame. What is to be there is decided in world.rs; this does it.
//!
//! Video memory comes first here. All meshes share two buffers, only the vertices a mesh really uses are kept (the first
//! look at its indices tells which), a vertex is 16 bytes, and finished structures are compacted, which halves them.
use crate::capture::MeshKey;
use crate::import;
use crate::render::{Material, Renderer, World};
use glam::{Mat4, Vec3};
use std::collections::{BTreeMap, HashMap, HashSet, VecDeque};
use std::sync::{Arc, atomic::{AtomicBool, Ordering::Relaxed}};
use wgpu::BufferUsages as U;

pub const GATHER: &str = include_str!("../shaders/gather.wgsl");
const VERTEX: u64 = 16;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum Format {
    None = 0,
    Float3 = 1,
    Half4 = 2,
    Snorm16 = 3,
    Unorm16 = 4,
    Snorm8 = 5,
    Unorm8 = 6,
    Unorm10 = 7,
}
impl Format {
    /// From ReShade's number of it. None for what can't be a position or normal, or isn't known.
    pub fn of(number: u32) -> Option<Self> {
        Some(match number {
            2 | 6 => Self::Float3,
            10 => Self::Half4,
            13 => Self::Snorm16,
            11 => Self::Unorm16,
            31 => Self::Snorm8,
            28 => Self::Unorm8,
            24 => Self::Unorm10,
            _ => return None,
        })
    }
}

/// Where bytes come from.
#[derive(Clone, Debug)]
pub enum From {
    /// A buffer of the game's (VkBuffer or ID3D12Resource) and its size.
    Card(u64, u64),
    /// A buffer the processor can see: Direct3D 12 doesn't let those be used otherwise.
    Bytes(Arc<[u8]>),
}
impl From {
    fn size(&self) -> u64 {
        match self {
            Self::Card(_, n) => *n,
            Self::Bytes(b) => b.len() as u64,
        }
    }
    fn raw(&self) -> Option<u64> {
        if let Self::Card(r, _) = self { Some(*r) } else { None }
    }
}
/// A mesh of the game's: a list of triangles.
#[derive(Clone, Debug)]
pub struct Source {
    pub indices: From,
    /// In bytes, with the draw's first index in it.
    pub index_offset: u64,
    pub index_count: u32,
    /// 32 bits each, otherwise 16.
    pub wide: bool,
    pub vertices: From,
    /// In bytes, with the draw's vertex offset in it, which can be negative.
    pub vertex_offset: i64,
    pub stride: u32,
    pub position: (Format, u32),
    pub normal: (Format, u32),
    /// Position = stored * scale + offset, for games that store them squeezed.
    pub scale: Vec3,
    pub offset: Vec3,
}

/// Which parts of a buffer are taken.
#[derive(Default, Debug)]
struct Ranges {
    free: BTreeMap<u32, u32>,
    size: u32,
}
impl Ranges {
    fn take(&mut self, n: u32) -> Option<u32> {
        let (&at, &len) = self.free.iter().find(|(_, len)| **len >= n)?;
        self.free.remove(&at);
        if len > n {
            self.free.insert(at + n, len - n);
        }
        Some(at)
    }
    fn give(&mut self, at: u32, n: u32) {
        if n == 0 {
            return;
        }
        let (mut at, mut n) = (at, n);
        if let Some(len) = self.free.remove(&(at + n)) {
            n += len;
        }
        if let Some((&before, &len)) = self.free.range(..at).next_back()
            && before + len == at
        {
            self.free.remove(&before);
            (at, n) = (before, n + len);
        }
        self.free.insert(at, n);
    }
    fn grow(&mut self, size: u32) {
        let old = std::mem::replace(&mut self.size, size);
        self.give(old, size - old);
    }
    fn taken(&self) -> u32 {
        self.size - self.free.values().sum::<u32>()
    }
}
struct Pool {
    buffer: wgpu::Buffer,
    ranges: Ranges,
    each: u64,
}
impl Pool {
    fn make(r: &Renderer, bytes: u64) -> wgpu::Buffer {
        r.device.create_buffer(&wgpu::BufferDescriptor { label: Some("world"), size: bytes, usage: U::STORAGE | U::BLAS_INPUT | U::COPY_SRC | U::COPY_DST, mapped_at_creation: false })
    }
    fn new(r: &Renderer, each: u64, first: u32) -> Self {
        let mut ranges = Ranges::default();
        ranges.grow(first);
        Self { buffer: Self::make(r, first as u64 * each), ranges, each }
    }
    fn take(&mut self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, n: u32) -> Option<u32> {
        if let Some(at) = self.ranges.take(n) {
            return Some(at);
        }
        // Half as much again, not double: near the end of video memory that difference counts.
        let most = (r.device.limits().max_storage_buffer_binding_size as u64 / self.each).min(u32::MAX as u64);
        let size = (self.ranges.size as u64 * 3 / 2).max(self.ranges.size as u64 + n as u64).min(most) as u32;
        if (size - self.ranges.size) < n {
            return None;
        }
        let new = Self::make(r, size as u64 * self.each);
        encoder.copy_buffer_to_buffer(&self.buffer, 0, &new, 0, self.ranges.size as u64 * self.each);
        self.buffer = new;
        self.ranges.grow(size);
        self.ranges.take(n)
    }
}

struct Mesh {
    source: Source,
    indices: u32,
    vertices: (u32, u32),
    /// The mesh's lowest vertex in the game's buffer.
    lowest: u32,
    blas: Option<wgpu::Blas>,
    compact: Compact,
    /// Lowest and highest corner, once known.
    bounds: Option<[Vec3; 2]>,
    ticket: u64,
}
/// A mesh and which one of that name: buffers come and go, and a new one can sit where an old one was.
type Ticket = (MeshKey, u64);
#[derive(PartialEq)]
enum Compact {
    Not,
    Asked,
    Done,
}
enum Purpose {
    Measure,
    Bounds,
}
struct Batch {
    purpose: Purpose,
    keys: Vec<Ticket>,
    back: wgpu::Buffer,
    asked: bool,
    done: Arc<AtomicBool>,
}

#[repr(C)]
#[derive(Clone, Copy, bytemuck::Pod, bytemuck::Zeroable, Default)]
struct Job {
    index_count: u32,
    wide: u32,
    index_shift: u32,
    first_index: u32,
    slot: u32,
    vertex_count: u32,
    stride: u32,
    vertex_shift: u32,
    first_vertex: u32,
    lowest: u32,
    position: u32,
    position_at: u32,
    normal: u32,
    normal_at: u32,
    pad: [u32; 2],
    scale: [f32; 4],
    offset: [f32; 4],
}
/// Meshes and bytes taken over in one frame at most, so that a loaded area doesn't make the game stutter.
const RESULT: usize = 6;
const MOST_JOBS: usize = 256;
const MOST_BYTES: u64 = 32 << 20;
/// A pass hands out at most 65535 groups of 64.
const MOST_ITEMS: u32 = 65535 * 64;

pub struct Gather {
    measure: wgpu::ComputePipeline,
    rebase: wgpu::ComputePipeline,
    unpack: wgpu::ComputePipeline,
    indices: Pool,
    vertices: Pool,
    results: wgpu::Buffer,
    meshes: HashMap<MeshKey, Mesh>,
    new: VecDeque<Ticket>,
    measured: VecDeque<Ticket>,
    tickets: u64,
    batches: Vec<Batch>,
    /// The game's buffers that work on the card still reads.
    busy: VecDeque<(wgpu::SubmissionIndex, HashSet<u64>)>,
    world: Option<World>,
    /// Meshes that could not be taken over, by reason.
    pub refused: BTreeMap<&'static str, u32>,
}

impl Gather {
    pub fn new(r: &Renderer) -> Self {
        let module = r.device.create_shader_module(wgpu::ShaderModuleDescriptor { label: Some("gather"), source: wgpu::ShaderSource::Wgsl(GATHER.into()) });
        let make = |entry| r.device.create_compute_pipeline(&wgpu::ComputePipelineDescriptor {
            label: Some(entry), layout: None, module: &module, entry_point: Some(entry), compilation_options: Default::default(), cache: None,
        });
        let results = r.device.create_buffer(&wgpu::BufferDescriptor { label: Some("results"), size: (MOST_JOBS * RESULT * 4) as u64, usage: U::STORAGE | U::COPY_SRC | U::COPY_DST, mapped_at_creation: false });
        Self {
            measure: make("measure"), rebase: make("rebase"), unpack: make("unpack"), results,
            indices: Pool::new(r, 4, 1 << 20), vertices: Pool::new(r, VERTEX, 1 << 18),
            meshes: HashMap::new(), new: VecDeque::new(), measured: VecDeque::new(), tickets: 0, batches: vec![], busy: VecDeque::new(), world: None, refused: BTreeMap::new(),
        }
    }

    /// A mesh to take over, from world.rs. It is ready some frames later.
    pub fn add(&mut self, key: MeshKey, source: Source) {
        let whole = source.index_count / 3 * 3;
        let problem = if whole == 0 || whole > MOST_ITEMS {
            Some("no triangles, or too many in one mesh")
        } else if source.position.0 == Format::None || source.stride < 4 || source.stride % 4 != 0 || source.position.1 % 4 != 0 || source.normal.1 % 4 != 0 || source.vertex_offset % 4 != 0 {
            Some("vertices written in a way that isn't known")
        } else if (source.index_offset + whole as u64 * if source.wide { 4 } else { 2 }).next_multiple_of(4) > source.indices.size() {
            Some("indices past the end of their buffer")
        } else {
            None
        };
        if let Some(p) = problem {
            *self.refused.entry(p).or_default() += 1;
        } else if !self.meshes.contains_key(&key) {
            self.meshes.insert(key, Mesh { source: Source { index_count: whole, ..source }, indices: u32::MAX, vertices: (0, 0), lowest: 0, blas: None, compact: Compact::Not, bounds: None, ticket: self.tickets });
            self.new.push_back((key, self.tickets));
            self.tickets += 1;
        }
    }
    pub fn free(&mut self, key: &MeshKey) {
        if let Some(m) = self.meshes.remove(key) {
            if m.indices != u32::MAX {
                self.indices.ranges.give(m.indices, m.source.index_count);
            }
            self.vertices.ranges.give(m.vertices.0, m.vertices.1);
        }
    }
    fn live(&self, t: &Ticket) -> bool {
        self.meshes.get(&t.0).is_some_and(|m| m.ticket == t.1)
    }
    /// The game is about to destroy a buffer: waits for work that reads it, and gives up on meshes that still needed it.
    pub fn buffer_goes(&mut self, r: &Renderer, raw: u64) {
        while self.busy.iter().any(|(_, b)| b.contains(&raw)) {
            r.wait_for(self.busy.pop_front().unwrap().0);
        }
        let unfinished: Vec<_> = self.new.iter().chain(&self.measured).chain(self.batches.iter().filter(|b| matches!(b.purpose, Purpose::Measure)).flat_map(|b| &b.keys)).copied().collect();
        for (k, _) in unfinished.into_iter().filter(|t| self.live(t)).collect::<Vec<_>>() {
            if self.meshes.get(&k).is_some_and(|m| m.source.indices.raw() == Some(raw) || m.source.vertices.raw() == Some(raw)) {
                self.free(&k);
            }
        }
    }

    pub fn ready(&self, key: &MeshKey) -> bool {
        self.meshes.get(key).is_some_and(|m| m.blas.is_some())
    }
    /// Lowest and highest corner of the mesh, as in its own buffer, once known.
    pub fn bounds(&self, key: &MeshKey) -> Option<[Vec3; 2]> {
        self.meshes.get(key)?.bounds
    }
    /// Meshes that are ready, meshes on their way, and the bytes of vertices and indices in use.
    pub fn numbers(&self) -> (usize, usize, u64) {
        let ready = self.meshes.values().filter(|m| m.blas.is_some()).count();
        (ready, self.meshes.len() - ready, self.indices.ranges.taken() as u64 * 4 + self.vertices.ranges.taken() as u64 * VERTEX)
    }
    pub fn compacted(&self) -> usize {
        self.meshes.values().filter(|m| m.compact == Compact::Done).count()
    }
    pub fn world(&self) -> Option<&World> {
        self.world.as_ref()
    }

    /// One frame's work. `things`: what stands where; those whose mesh isn't ready are left out until it is.
    ///
    /// # Safety
    /// The game's buffers named in the sources still exist (see `buffer_goes`), and its queue is free to use.
    pub unsafe fn frame(&mut self, r: &Renderer, things: impl IntoIterator<Item = (MeshKey, Mat4, Material)>) {
        let _ = r.device.poll(wgpu::PollType::Poll);
        self.collect();
        let mut encoder = r.device.create_command_encoder(&Default::default());
        let mut reads = HashSet::new();
        unsafe {
            self.unpack_measured(r, &mut encoder, &mut reads);
            self.measure_new(r, &mut encoder, &mut reads);
        }
        self.place(r, &mut encoder, things);
        let work = r.queue.submit(import::between(r).into_iter().chain([encoder.finish()]));
        for b in self.batches.iter_mut().filter(|b| !b.asked) {
            let done = b.done.clone();
            b.back.slice(..).map_async(wgpu::MapMode::Read, move |ok| done.store(ok.is_ok(), Relaxed));
            b.asked = true;
        }
        for m in self.meshes.values_mut().filter(|m| m.compact == Compact::Not) {
            if let Some(b) = &m.blas {
                b.prepare_compaction_async(|_| ());
                m.compact = Compact::Asked;
            }
        }
        if let Some(w) = work {
            self.busy.push_back((w, reads));
        }
        // The game's queue holds two or three frames at most; the names of older work are of no more use.
        while self.busy.len() > 8 {
            r.wait_for(self.busy.pop_front().unwrap().0);
        }
    }

    /// Takes in what the card has answered.
    fn collect(&mut self) {
        let mut open = vec![];
        for b in std::mem::take(&mut self.batches) {
            if !b.done.load(Relaxed) {
                open.push(b);
                continue;
            }
            let Ok(data) = b.back.slice(..).get_mapped_range() else { continue };
            let n: Vec<u32> = bytemuck::pod_collect_to_vec(&data);
            for (t, v) in b.keys.iter().zip(n.chunks_exact(RESULT)) {
                if !self.live(t) {
                    continue;
                }
                let m = self.meshes.get_mut(&t.0).unwrap();
                if let Purpose::Bounds = b.purpose {
                    let float = |i: usize| f32::from_bits(if v[i] >> 31 != 0 { v[i] & 0x7FFF_FFFF } else { !v[i] });
                    m.bounds = Some([Vec3::from_array([3, 4, 5].map(|i| -float(i))), Vec3::from_array([0, 1, 2].map(float))]);
                    continue;
                }
                let (highest, lowest) = (v[0], !v[1]);
                let (count, s) = (highest as u64 + 1 - lowest as u64, &m.source);
                let from = s.vertex_offset + lowest as i64 * s.stride as i64;
                if from < 0 || from as u64 + count * s.stride as u64 > s.vertices.size() || count > MOST_ITEMS as u64 {
                    *self.refused.entry("vertices past the end of their buffer").or_default() += 1;
                    self.free(&t.0);
                } else {
                    // How many there are waits here until there is a place for them.
                    (m.lowest, m.vertices) = (lowest, (count as u32, 0));
                    self.measured.push_back(*t);
                }
            }
        }
        self.batches = open;
    }

    /// Copies a part of the game's buffer into `scratch` and gives the bytes to skip there.
    unsafe fn fetch(r: &Renderer, encoder: &mut wgpu::CommandEncoder, from: &From, at: u64, bytes: u64, scratch: (&wgpu::Buffer, u64), reads: &mut HashSet<u64>) -> Option<u32> {
        let (start, end) = (at / 4 * 4, (at + bytes).div_ceil(4) * 4);
        match from {
            From::Bytes(b) => {
                let mut part = b[start as usize..(end as usize).min(b.len())].to_vec();
                part.resize((end - start) as usize, 0);
                r.queue.write_buffer(scratch.0, scratch.1, &part);
            }
            From::Card(raw, size) => {
                // SAFETY: the caller's promise about the game's buffers.
                let b = unsafe { import::buffer(r, *raw, size / 4 * 4) }?;
                encoder.copy_buffer_to_buffer(&b, start, scratch.0, scratch.1, end.min(size / 4 * 4) - start);
                reads.insert(*raw);
            }
        }
        Some((at - start) as u32)
    }
    fn scratch(r: &Renderer, bytes: u64) -> wgpu::Buffer {
        r.device.create_buffer(&wgpu::BufferDescriptor { label: Some("scratch"), size: bytes.max(256), usage: U::STORAGE | U::COPY_DST, mapped_at_creation: false })
    }
    /// How many of the waiting meshes fit into one frame, and where the bytes of each go.
    fn portion(waiting: &VecDeque<Ticket>, bytes: impl Fn(&MeshKey) -> u64) -> (Vec<(Ticket, u64)>, u64) {
        let (mut out, mut at) = (vec![], 0u64);
        for k in waiting {
            let n = (bytes(&k.0) + 8).next_multiple_of(256);
            if out.len() >= MOST_JOBS || (!out.is_empty() && at + n > MOST_BYTES) {
                break;
            }
            out.push((*k, at));
            at += n;
        }
        (out, at)
    }
    fn run(&self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, pipeline: &wgpu::ComputePipeline, numbers: &[u32], jobs: &[(Job, u64, u64)], scratch: &wgpu::Buffer, items: impl Fn(&Job) -> u32) {
        let groups: Vec<_> = jobs.iter().map(|(job, at, bytes)| {
            let job = r.buffer(bytemuck::bytes_of(job), U::UNIFORM);
            let part = wgpu::BindingResource::Buffer(wgpu::BufferBinding { buffer: scratch, offset: *at, size: std::num::NonZeroU64::new(*bytes) });
            r.group(pipeline, numbers, &[job.as_entire_binding(), part, self.indices.buffer.as_entire_binding(), self.vertices.buffer.as_entire_binding(), self.results.as_entire_binding()])
        }).collect();
        let mut pass = encoder.begin_compute_pass(&Default::default());
        pass.set_pipeline(pipeline);
        for (g, (job, _, _)) in groups.iter().zip(jobs) {
            pass.set_bind_group(0, g, &[]);
            pass.dispatch_workgroups(items(job).div_ceil(64), 1, 1);
        }
    }
    fn read_back(&mut self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, purpose: Purpose, keys: Vec<Ticket>) {
        let size = (keys.len() * RESULT * 4) as u64;
        let back = r.device.create_buffer(&wgpu::BufferDescriptor { label: None, size, usage: U::MAP_READ | U::COPY_DST, mapped_at_creation: false });
        encoder.copy_buffer_to_buffer(&self.results, 0, &back, 0, size);
        self.batches.push(Batch { purpose, keys, back, asked: false, done: Default::default() });
    }

    /// First step: take the indices, and find which vertices they use.
    unsafe fn measure_new(&mut self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, reads: &mut HashSet<u64>) {
        let mut new = std::mem::take(&mut self.new);
        new.retain(|t| self.live(t));
        self.new = new;
        let size = |s: &Source| s.index_count as u64 * if s.wide { 4 } else { 2 };
        let (portion, bytes) = Self::portion(&self.new, |k| size(&self.meshes[k].source));
        if portion.is_empty() {
            return;
        }
        self.new.drain(..portion.len());
        let scratch = Self::scratch(r, bytes);
        let (mut jobs, mut keys) = (vec![], vec![]);
        for (t @ (k, _), at) in portion {
            let m = self.meshes.get_mut(&k).unwrap();
            let place = self.indices.take(r, encoder, m.source.index_count);
            let shift = place.and_then(|_| unsafe { Self::fetch(r, encoder, &m.source.indices, m.source.index_offset, size(&m.source), (&scratch, at), reads) });
            let (Some(first_index), Some(index_shift)) = (place, shift) else {
                *self.refused.entry("no room").or_default() += 1;
                m.indices = place.unwrap_or(u32::MAX);
                self.free(&k);
                continue;
            };
            m.indices = first_index;
            let job = Job { index_count: m.source.index_count, wide: m.source.wide as u32, index_shift, first_index, slot: keys.len() as u32, ..Default::default() };
            jobs.push((job, at, (size(&m.source) + 8).next_multiple_of(256)));
            keys.push(t);
        }
        encoder.clear_buffer(&self.results, 0, None);
        self.run(r, encoder, &self.measure, &[0, 1, 2, 4], &jobs, &scratch, |j| j.index_count);
        self.read_back(r, encoder, Purpose::Measure, keys);
    }

    /// Second step: take exactly those vertices, and build the structure.
    unsafe fn unpack_measured(&mut self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, reads: &mut HashSet<u64>) {
        let mut measured = std::mem::take(&mut self.measured);
        measured.retain(|t| self.live(t));
        self.measured = measured;
        let size = |m: &Mesh| m.vertices.0 as u64 * m.source.stride as u64;
        let (portion, bytes) = Self::portion(&self.measured, |k| size(&self.meshes[k]));
        if portion.is_empty() {
            return;
        }
        self.measured.drain(..portion.len());
        let scratch = Self::scratch(r, bytes);
        let (mut jobs, mut keys) = (vec![], vec![]);
        for (t @ (k, _), at) in portion {
            let m = self.meshes.get_mut(&k).unwrap();
            let (count, bytes, s) = (m.vertices.0, size(m), m.source.clone());
            m.vertices = (0, 0);
            let place = self.vertices.take(r, encoder, count);
            let from = (s.vertex_offset + m.lowest as i64 * s.stride as i64) as u64;
            let shift = place.and_then(|_| unsafe { Self::fetch(r, encoder, &s.vertices, from, bytes, (&scratch, at), reads) });
            m.vertices = place.map_or((0, 0), |p| (p, count));
            let (Some(first_vertex), Some(vertex_shift)) = (place, shift) else {
                *self.refused.entry("no room").or_default() += 1;
                self.free(&k);
                continue;
            };
            let job = Job {
                index_count: s.index_count, first_index: m.indices, slot: keys.len() as u32, vertex_count: count, stride: s.stride, vertex_shift, first_vertex, lowest: m.lowest,
                position: s.position.0 as u32, position_at: s.position.1, normal: s.normal.0 as u32, normal_at: s.normal.1, scale: s.scale.extend(1.0).into(), offset: s.offset.extend(0.0).into(), ..Default::default()
            };
            jobs.push((job, at, (bytes + 8).next_multiple_of(256)));
            keys.push(t);
        }
        encoder.clear_buffer(&self.results, 0, None);
        self.run(r, encoder, &self.unpack, &[0, 1, 3, 4], &jobs, &scratch, |j| j.vertex_count);
        self.run(r, encoder, &self.rebase, &[0, 2], &jobs, &scratch, |j| j.index_count);

        let sizes: Vec<_> = jobs.iter().map(|(j, _, _)| wgpu::BlasTriangleGeometrySizeDescriptor {
            vertex_format: wgpu::VertexFormat::Float32x3, vertex_count: j.vertex_count, index_format: Some(wgpu::IndexFormat::Uint32), index_count: Some(j.index_count),
            flags: wgpu::AccelerationStructureGeometryFlags::OPAQUE,
        }).collect();
        let flags = wgpu::AccelerationStructureFlags::PREFER_FAST_TRACE | wgpu::AccelerationStructureFlags::ALLOW_COMPACTION;
        let made: Vec<_> = sizes.iter().map(|s| r.device.create_blas(
            &wgpu::CreateBlasDescriptor { label: None, flags, update_mode: wgpu::AccelerationStructureUpdateMode::Build }, wgpu::BlasGeometrySizeDescriptors::Triangles { descriptors: vec![s.clone()] },
        )).collect();
        let builds: Vec<_> = made.iter().zip(&sizes).zip(&jobs).map(|((blas, size), (j, _, _))| wgpu::BlasBuildEntry {
            blas,
            geometry: wgpu::BlasGeometries::TriangleGeometries(vec![wgpu::BlasTriangleGeometry {
                size, vertex_buffer: &self.vertices.buffer, first_vertex: j.first_vertex, vertex_stride: VERTEX,
                index_buffer: Some(&self.indices.buffer), first_index: Some(j.first_index), transform_buffer: None, transform_buffer_offset: None,
            }]),
        }).collect();
        encoder.build_acceleration_structures(&builds, []);
        drop(builds);
        for ((k, _), blas) in keys.iter().zip(made) {
            self.meshes.get_mut(k).unwrap().blas = Some(blas);
        }
        self.read_back(r, encoder, Purpose::Bounds, keys);
    }

    /// Puts everything in its place for this frame.
    fn place(&mut self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, things: impl IntoIterator<Item = (MeshKey, Mat4, Material)>) {
        let mut left = 64; // structures compacted per frame
        for m in self.meshes.values_mut() {
            if left > 0
                && m.compact == Compact::Asked
                && let Some(b) = m.blas.as_ref().filter(|b| b.ready_for_compaction())
            {
                m.blas = Some(r.queue.compact_blas(b));
                m.compact = Compact::Done;
                left -= 1;
            }
        }
        let list: Vec<_> = things.into_iter().filter(|t| self.ready(&t.0)).collect();
        let most = self.world.as_ref().map_or(0, World::most);
        if self.world.is_none() || list.len() > most {
            self.world = Some(World::empty(r, (list.len() * 3 / 2).max(1024)));
        }
        let w = self.world.as_mut().unwrap();
        let entries = list.iter().map(|(k, place, material)| {
            let m = &self.meshes[k];
            (m.blas.as_ref().unwrap(), [m.indices, m.vertices.0], *place, *material, m.bounds)
        });
        w.fill(r, encoder, (&self.vertices.buffer, &self.indices.buffer), entries);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn ranges_never_overlap_and_come_back_whole() {
        let mut r = Ranges::default();
        r.grow(1000);
        let (mut held, mut seed): (Vec<(u32, u32)>, u32) = (vec![], 3);
        for step in 0..5000 {
            seed = seed.wrapping_mul(747796405).wrapping_add(2891336453);
            let v = seed >> 9;
            if step == 2500 {
                r.grow(1500);
            }
            if v % 5 < 3 {
                let n = v / 5 % 60 + 1;
                if let Some(at) = r.take(n) {
                    assert!(at + n <= r.size && held.iter().all(|&(a, m)| at + n <= a || a + m <= at), "taken twice");
                    held.push((at, n));
                }
            } else if !held.is_empty() {
                let (at, n) = held.swap_remove(v as usize / 5 % held.len());
                r.give(at, n);
            }
            assert_eq!(r.taken(), held.iter().map(|h| h.1).sum::<u32>());
        }
        held.into_iter().for_each(|(at, n)| r.give(at, n));
        assert_eq!(r.free, BTreeMap::from([(0, 1500)]), "one piece again");
    }
}
