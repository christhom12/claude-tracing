//! The path tracer on a graphics card: scenes, acceleration structures, passes. It works on any `wgpu` device: one of its
//! own (the lab, the PC check) or the game's (device.rs), so what is tested without a game is what runs in it.
use crate::settings::{FLAG_CAUSTICS, FLAG_WATER, TraceSettings};
use bytemuck::{Pod, Zeroable};
use glam::{Mat4, Vec3, vec3};
use std::sync::{Arc, Mutex};
use wgpu::util::DeviceExt;
use wgpu::{BufferUsages as U, Device, Queue};

pub const TRACE: &str = include_str!("../shaders/trace.wgsl");
pub const DENOISE: &str = include_str!("../shaders/denoise.wgsl");
/// Cells along each side of the caustics, as in trace.wgsl; and the two masks there.
const CAUSTICS_GRID: u32 = 512;
const SOLID: u8 = 1;
const WET: u8 = 2;
pub const FEATURES: wgpu::Features = wgpu::Features::EXPERIMENTAL_RAY_QUERY;

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
pub struct Material {
    pub albedo: Vec3,
    pub roughness: f32,
    pub glow: Vec3,
    pub metal: f32,
}
pub fn matt(albedo: Vec3) -> Material {
    Material { albedo, roughness: 1.0, glow: Vec3::ZERO, metal: 0.0 }
}
/// Water: how much of each colour a metre of it takes away, and the colour it has where it is deep.
pub fn water(takes: Vec3, deep: Vec3) -> Material {
    Material { albedo: deep, roughness: 0.0, glow: takes, metal: -1.0 }
}
#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
pub struct Lamp {
    pub pos: Vec3,
    pub radius: f32,
    pub power: Vec3,
    pub pad: f32,
}
#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Vertex {
    pos: Vec3,
    /// Folded onto an octahedron, 16 bits each way, as `folded` in the shaders.
    normal: u32,
}
fn folded(n: Vec3) -> u32 {
    let p = glam::vec2(n.x, n.y) / n.abs().element_sum();
    let q = if n.z >= 0.0 { p } else { (1.0 - glam::vec2(p.y, p.x).abs()) * glam::vec2(1f32.copysign(p.x), 1f32.copysign(p.y)) };
    let part = |v: f32| (v.clamp(-1.0, 1.0) * 32767.0).round() as i16 as u16 as u32;
    part(q.x) | part(q.y) << 16
}

#[derive(Default, Clone)]
pub struct Mesh {
    vertices: Vec<Vertex>,
    indices: Vec<u32>,
}
impl Mesh {
    pub fn positions(&self) -> impl Iterator<Item = Vec3> + '_ {
        self.vertices.iter().map(|v| v.pos)
    }
    pub fn normals(&self) -> impl Iterator<Item = Vec3> + '_ {
        self.vertices.iter().map(|v| {
            let part = |s: u32| (v.normal >> s) as u16 as i16 as f32 / 32767.0;
            let (x, y) = (part(0), part(16));
            let z = 1.0 - x.abs() - y.abs();
            let t = (-z).max(0.0);
            vec3(x - t.copysign(x), y - t.copysign(y), z).normalize()
        })
    }
    /// Turned and shifted, not stretched.
    pub fn moved(self, m: Mat4) -> Self {
        let vertices = self.positions().zip(self.normals()).map(|(p, n)| Vertex { pos: m.transform_point3(p), normal: folded(m.transform_vector3(n)) }).collect();
        Self { vertices, ..self }
    }
    pub fn indices(&self) -> &[u32] {
        &self.indices
    }
    /// Level ground or water made of `n` x `n` squares. `height` gives, for x and z, the height and its slope along both.
    pub fn waves(mut self, c: Vec3, half: f32, n: u32, height: impl Fn(f32, f32) -> Vec3) -> Self {
        let first = self.vertices.len() as u32;
        for i in 0..=n {
            for k in 0..=n {
                let (x, z) = (c.x + half * (2.0 * k as f32 / n as f32 - 1.0), c.z + half * (2.0 * i as f32 / n as f32 - 1.0));
                let h = height(x, z);
                self.vertices.push(Vertex { pos: vec3(x, c.y + h.x, z), normal: folded(vec3(-h.y, 1.0, -h.z).normalize()) });
            }
        }
        for i in 0..n {
            for k in 0..n {
                let a = first + i * (n + 1) + k;
                self.indices.extend([a, a + n + 1, a + 1, a + 1, a + n + 1, a + n + 2]);
            }
        }
        self
    }
    /// A rectangle: `a` and `b` are half its sides, it faces a x b.
    pub fn quad(mut self, center: Vec3, a: Vec3, b: Vec3) -> Self {
        let first = self.vertices.len() as u32;
        let normal = a.cross(b).normalize();
        self.vertices.extend([-a - b, a - b, a + b, b - a].map(|o| Vertex { pos: center + o, normal: folded(normal) }));
        self.indices.extend([0, 1, 2, 0, 2, 3].map(|i| first + i));
        self
    }
    pub fn block(self, c: Vec3, half: Vec3) -> Self {
        let (x, y, z) = (Vec3::X * half.x, Vec3::Y * half.y, Vec3::Z * half.z);
        self.quad(c + x, y, z).quad(c - x, z, y).quad(c + y, z, x).quad(c - y, x, z).quad(c + z, x, y).quad(c - z, y, x)
    }
    pub fn ball(mut self, c: Vec3, radius: f32) -> Self {
        const N: u32 = 48;
        let first = self.vertices.len() as u32;
        for i in 0..=N {
            for j in 0..=2 * N {
                let (t, p) = (i as f32 / N as f32 * std::f32::consts::PI, j as f32 / N as f32 * std::f32::consts::PI);
                let normal = Vec3::new(t.sin() * p.cos(), t.cos(), t.sin() * p.sin());
                self.vertices.push(Vertex { pos: c + normal * radius, normal: folded(normal) });
                if i < N && j < 2 * N {
                    let (a, b) = (first + i * (2 * N + 1) + j, first + (i + 1) * (2 * N + 1) + j);
                    self.indices.extend([a, a + 1, b, a + 1, b + 1, b]);
                }
            }
        }
        self
    }
}

pub struct Scene {
    pub things: Vec<(Mesh, Material, Mat4)>,
    pub lamps: Vec<Lamp>,
    pub eye: Vec3,
    pub look_at: Vec3,
    /// Half the vertical view, as a tangent.
    pub tan: f32,
    pub to_sun: Vec3,
    pub sun: Vec3,
    pub sky: Vec3,
    pub horizon: Vec3,
    /// A game's own camera, instead of `look_at` and `tan`.
    pub view: Option<View>,
}
/// Where the picture is seen from. `right` and `up` reach from its middle to its edges at a distance of 1 along `forward`.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct View {
    pub eye: Vec3,
    pub right: Vec3,
    pub up: Vec3,
    pub forward: Vec3,
}
impl Scene {
    pub fn dark(eye: Vec3, look_at: Vec3) -> Self {
        Self { things: vec![], lamps: vec![], eye, look_at, tan: 0.5, to_sun: Vec3::Y, sun: Vec3::ZERO, sky: Vec3::ZERO, horizon: Vec3::ZERO, view: None }
    }
    pub fn with(mut self, mesh: Mesh, m: Material) -> Self {
        self.things.push((mesh, m, Mat4::IDENTITY));
        self
    }
    pub fn seen(&self, aspect: f32) -> View {
        self.view.unwrap_or_else(|| {
            let forward = (self.look_at - self.eye).normalize();
            let right = forward.cross(if forward.y.abs() > 0.99 { Vec3::Z } else { Vec3::Y }).normalize();
            View { eye: self.eye, right: right * self.tan * aspect, up: right.cross(forward) * self.tan, forward }
        })
    }
    pub fn sky(mut self, c: Vec3) -> Self {
        (self.sky, self.horizon) = (c, c);
        self
    }
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Frame {
    set: [u32; 12],
    eye: Vec3,
    frame: u32,
    right: Vec3,
    width: u32,
    up: Vec3,
    height: u32,
    forward: Vec3,
    lamps: u32,
    to_sun: Vec3,
    /// 1: rays through the middle of each pixel, for the denoiser. 0: spread over it, which smooths edges.
    centred: u32,
    sun: Vec3,
    water_level: f32,
    sky: Vec3,
    water: u32,
    horizon: Vec3,
    pad3: f32,
}


/// A made-up yard with a bit of everything: dry and wet ground, a puddle, painted and metal things, an open shed, a lamp.
pub fn yard() -> Scene {
    let ground = |r| Material { roughness: r, ..matt(vec3(0.30, 0.21, 0.14)) };
    let mut s = Scene::dark(vec3(-7.5, 3.2, 9.5), vec3(0.3, 1.1, -0.5))
        .with(Mesh::default().quad(vec3(0., 0., 0.), Vec3::Z * 60., Vec3::X * 60.), ground(0.95))
        .with(Mesh::default().quad(vec3(-3.2, 0.01, 4.2), Vec3::Z * 1.7, Vec3::X * 2.6), ground(0.22)) // wet mud
        .with(Mesh::default().quad(vec3(1.6, 0.02, 4.0), Vec3::Z * 1.4, Vec3::X * 1.6), Material { roughness: 0.03, ..matt(vec3(0.02, 0.03, 0.03)) }) // puddle
        .with(Mesh::default().block(vec3(-2.6, 1.5, -2.), vec3(0.1, 1.5, 2.)), matt(vec3(0.75, 0.10, 0.07))) // the shed: red wall, pale back, roof
        .with(Mesh::default().block(vec3(0., 1.5, -4.), vec3(2.7, 1.5, 0.1)), matt(vec3(0.75, 0.72, 0.65)))
        .with(Mesh::default().block(vec3(2.6, 1.5, -2.), vec3(0.1, 1.5, 2.)), matt(vec3(0.12, 0.35, 0.60)))
        .with(Mesh::default().block(vec3(0., 3.1, -2.), vec3(2.9, 0.1, 2.3)), matt(vec3(0.45, 0.33, 0.22)))
        .with(Mesh::default().ball(vec3(-0.9, 0.7, -1.6), 0.7), matt(vec3(0.8, 0.8, 0.78)))
        .with(Mesh::default().ball(vec3(4.3, 0.8, 0.6), 0.8), Material { roughness: 0.12, metal: 1.0, ..matt(vec3(0.95, 0.70, 0.42)) })
        .with(Mesh::default().ball(vec3(1.3, 1.9, -2.2), 0.16), Material { glow: vec3(14., 8., 3.), ..matt(Vec3::ZERO) });
    let post = Mesh::default().block(Vec3::ZERO, Vec3::ONE);
    for i in 0..5 {
        s.things.push((post.clone(), matt(vec3(0.42, 0.30, 0.2)), Mat4::from_translation(vec3(4.2 + i as f32 * 1.4, 0.7, -3.4)) * Mat4::from_scale(vec3(0.08, 0.7, 0.08))));
    }
    s.lamps.push(Lamp { pos: vec3(1.3, 1.9, -2.2), radius: 0.2, power: vec3(5., 2.8, 1.1), pad: 0. });
    (s.to_sun, s.sun, s.sky, s.horizon) = (vec3(-0.75, 0.5, 0.55), vec3(7.5, 5.8, 4.0), vec3(0.22, 0.38, 0.75), vec3(0.85, 0.75, 0.65));
    s
}

/// A made-up pond at noon: a sandy bottom that gets deeper, stones above and under the water, a post, small waves.
pub fn pond() -> Scene {
    let sand = matt(vec3(0.55, 0.45, 0.32));
    let waves = |x: f32, z: f32| {
        let mut h = Vec3::ZERO;
        for (dx, dz, k, a) in [(1.0, 0.2, 3.1, 0.018), (-0.5, 0.9, 4.3, 0.012), (0.3, -1.0, 7.0, 0.006), (0.8, 0.7, 9.5, 0.0035)] {
            let (s, c) = ((x * dx + z * dz) * k).sin_cos();
            h += vec3(a * s, a * c * k * dx, a * c * k * dz);
        }
        h
    };
    let mut s = Scene::dark(vec3(0., 2.4, 6.5), vec3(0., -0.6, 0.))
        .with(Mesh::default().waves(vec3(0., -1.1, 0.), 14., 80, |_, z| vec3(z * 0.17, 0., 0.17)), sand)
        .with(Mesh::default().waves(Vec3::ZERO, 14., 500, waves), water(vec3(0.45, 0.12, 0.08), vec3(0.02, 0.06, 0.06)));
    for (x, z, r) in [(-1.7, 1.2, 0.75), (1.5, 0.2, 0.9), (0.2, 2.6, 0.35), (-0.4, -2.2, 0.5), (3.0, 2.4, 0.4)] {
        s = s.with(Mesh::default().ball(vec3(x, -1.1 + z * 0.17 + r * 0.3, z), r), matt(vec3(0.42, 0.40, 0.37)));
    }
    s = s.with(Mesh::default().block(vec3(-2.9, 0.2, -1.2), vec3(0.09, 1.5, 0.09)), matt(vec3(0.40, 0.28, 0.18)));
    (s.to_sun, s.sun, s.sky, s.horizon) = (vec3(0.35, 0.85, -0.3), vec3(8.5, 7.6, 6.2), vec3(0.22, 0.38, 0.75), vec3(0.75, 0.78, 0.80));
    s
}

/// A scene on the card.
pub struct World {
    tlas: wgpu::Tlas,
    vertices: wgpu::Buffer,
    indices: wgpu::Buffer,
    objects: wgpu::Buffer,
    materials: wgpu::Buffer,
    /// Things in it, and room for them.
    used: usize,
    most: usize,
    /// The height of the largest water.
    water_level: Option<f32>,
}

/// A thing in the world: its structure, where its indices and vertices start, its place, its material, its bounds.
pub(crate) type Placed<'a> = (&'a wgpu::Blas, [u32; 2], Mat4, Material, Option<[Vec3; 2]>);
impl World {
    /// With room for `most` things.
    pub(crate) fn empty(r: &Renderer, most: usize) -> Self {
        let make = |label, size: usize| r.device.create_buffer(&wgpu::BufferDescriptor { label: Some(label), size: (size * most.max(1)) as u64, usage: U::STORAGE | U::COPY_DST, mapped_at_creation: false });
        let tlas = r.device.create_tlas(&wgpu::CreateTlasDescriptor {
            label: Some("world"), max_instances: most.max(1) as u32, flags: wgpu::AccelerationStructureFlags::PREFER_FAST_TRACE, update_mode: wgpu::AccelerationStructureUpdateMode::Build,
        });
        let none = r.buffer(&[0; 64], U::STORAGE);
        Self { tlas, vertices: none.clone(), indices: none, objects: make("objects", 16), materials: make("materials", size_of::<Material>()), used: 0, most, water_level: None }
    }
    pub(crate) fn most(&self) -> usize {
        self.most
    }
    /// How many things are in it.
    pub fn things(&self) -> usize {
        self.used
    }
    /// Everything anew, as games move things in every frame. No more than there is room for.
    pub(crate) fn fill<'a>(&mut self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, (vertices, indices): (&wgpu::Buffer, &wgpu::Buffer), things: impl Iterator<Item = Placed<'a>>) {
        let (mut objects, mut materials, mut largest) = (vec![], vec![], 0.0);
        self.water_level = None;
        for (i, (blas, [index, vertex], place, material, bounds)) in things.take(self.most).enumerate() {
            let rows: [f32; 12] = place.transpose().to_cols_array()[..12].try_into().unwrap();
            let wet = material.metal < 0.0;
            self.tlas[i] = Some(wgpu::TlasInstance::new(blas, rows, i as u32, if wet { WET } else { SOLID }, 0, wgpu::AccelerationStructureInstanceFlags::empty()));
            objects.push([index, vertex, i as u32, 0]);
            materials.push(material);
            if let Some([lo, hi]) = bounds.filter(|_| wet) {
                let size = place.transform_vector3(hi - lo);
                if size.x.abs() * size.z.abs() >= largest {
                    (largest, self.water_level) = (size.x.abs() * size.z.abs(), Some(place.transform_point3((lo + hi) * 0.5).y));
                }
            }
        }
        (objects.len()..self.used).for_each(|i| self.tlas[i] = None);
        self.used = objects.len();
        if self.used > 0 {
            r.queue.write_buffer(&self.objects, 0, bytemuck::cast_slice(&objects));
            r.queue.write_buffer(&self.materials, 0, bytemuck::cast_slice(&materials));
        }
        (self.vertices, self.indices) = (vertices.clone(), indices.clone());
        encoder.build_acceleration_structures([], [&self.tlas]);
    }
}

/// The picture's buffers, with what the denoiser keeps from frame to frame.
pub struct Target {
    pub width: u32,
    pub height: u32,
    /// Sum of the light and the number of frames in it.
    light: wgpu::Buffer,
    /// First hit: distance, normal, albedo, roughness, glow.
    surface: [wgpu::Buffer; 2],
    history: [wgpu::Buffer; 2],
    filter: [wgpu::Buffer; 2],
    pub frame: u32,
    /// The camera of the frame before.
    before: Option<Camera>,
    denoised: Option<usize>,
}
/// Bytes per pixel: the light, then what the denoiser has two of each of.
const PIXEL: [u64; 4] = [16, 16, 16, 8];
impl Target {
    pub fn bytes((width, height): (u32, u32), denoiser: bool) -> u64 {
        (width * height) as u64 * (PIXEL[0] + if denoiser { 2 * (PIXEL[1] + PIXEL[2] + PIXEL[3]) } else { 0 })
    }
    /// Nothing of the frames before goes into the next one: after a cut of the camera.
    pub fn forget(&mut self) {
        self.before = None;
    }
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable, PartialEq)]
pub(crate) struct Camera {
    eye: Vec3,
    pad0: f32,
    right: Vec3,
    pad1: f32,
    up: Vec3,
    pad2: f32,
    forward: Vec3,
    pad3: f32,
}
impl Camera {
    pub(crate) fn of(v: &View) -> Self {
        Self { eye: v.eye, right: v.right, up: v.up, forward: v.forward, ..Zeroable::zeroed() }
    }
}
#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Filter {
    now: Camera,
    before: Camera,
    width: u32,
    height: u32,
    /// Distance between the pixels a blur looks at; 0 is the pass over time.
    step: u32,
    frames: f32,
    first: u32,
    pad: [u32; 3],
}

pub struct Renderer {
    pub device: Device,
    pub queue: Queue,
    trace: wgpu::ComputePipeline,
    over_time: wgpu::ComputePipeline,
    blur: wgpu::ComputePipeline,
    shine: wgpu::Buffer,
    caustics_pass: wgpu::ComputePipeline,
    caustics: wgpu::Buffer,
    faults: Arc<Mutex<Option<String>>>,
}

impl Renderer {
    pub fn new(device: Device, queue: Queue) -> Self {
        // Left to itself, the library ends the program at the first error. Inside a game that mustn't happen.
        let faults = Arc::new(Mutex::new(None));
        let first = faults.clone();
        device.on_uncaptured_error(Arc::new(move |e: wgpu::Error| {
            first.lock().unwrap_or_else(|e| e.into_inner()).get_or_insert_with(|| e.to_string());
        }));
        let make = |name, code: &str, entry| {
            let module = device.create_shader_module(wgpu::ShaderModuleDescriptor { label: Some(name), source: wgpu::ShaderSource::Wgsl(code.into()) });
            device.create_compute_pipeline(&wgpu::ComputePipelineDescriptor {
                label: Some(name), layout: None, module: &module, entry_point: Some(entry), compilation_options: Default::default(), cache: None,
            })
        };
        let (trace, over_time, blur) = (make("trace", TRACE, "main"), make("over time", DENOISE, "over_time"), make("blur", DENOISE, "blur"));
        let shine = device.create_buffer_init(&wgpu::util::BufferInitDescriptor { label: Some("shine"), contents: bytemuck::cast_slice(&crate::shine::table()), usage: U::STORAGE });
        let caustics_pass = make("caustics", TRACE, "caustics_main");
        let caustics = device.create_buffer(&wgpu::BufferDescriptor { label: Some("caustics"), size: (CAUSTICS_GRID * CAUSTICS_GRID) as u64 * 4, usage: U::STORAGE | U::COPY_DST, mapped_at_creation: false });
        Self { caustics_pass, caustics, trace, over_time, blur, shine, faults, device, queue }
    }
    /// The first error the card's driver or the library reported.
    pub fn fault(&self) -> Option<String> {
        self.faults.lock().unwrap_or_else(|e| e.into_inner()).clone()
    }
    pub(crate) fn buffer(&self, data: &[u8], usage: U) -> wgpu::Buffer {
        self.device.create_buffer_init(&wgpu::util::BufferInitDescriptor { label: None, contents: data, usage })
    }

    pub fn world(&self, scene: &Scene) -> World {
        let (mut vertices, mut indices, mut objects) = (vec![], vec![], vec![]);
        for (m, _, _) in &scene.things {
            objects.push([indices.len() as u32, vertices.len() as u32]);
            vertices.extend_from_slice(&m.vertices);
            indices.extend_from_slice(&m.indices);
        }
        let vertex_buffer = self.buffer(bytemuck::cast_slice(&vertices), U::STORAGE | U::BLAS_INPUT);
        let index_buffer = self.buffer(bytemuck::cast_slice(&indices), U::STORAGE | U::BLAS_INPUT);
        let flags = wgpu::AccelerationStructureFlags::PREFER_FAST_TRACE;
        let update_mode = wgpu::AccelerationStructureUpdateMode::Build;
        let sizes: Vec<_> = scene.things.iter().map(|(m, _, _)| wgpu::BlasTriangleGeometrySizeDescriptor {
            vertex_format: wgpu::VertexFormat::Float32x3, vertex_count: m.vertices.len() as u32,
            index_format: Some(wgpu::IndexFormat::Uint32), index_count: Some(m.indices.len() as u32), flags: wgpu::AccelerationStructureGeometryFlags::OPAQUE,
        }).collect();
        let meshes: Vec<_> = sizes.iter().map(|s| self.device.create_blas(
            &wgpu::CreateBlasDescriptor { label: None, flags, update_mode }, wgpu::BlasGeometrySizeDescriptors::Triangles { descriptors: vec![s.clone()] },
        )).collect();
        let builds: Vec<_> = meshes.iter().zip(&sizes).zip(&objects).map(|((blas, size), o)| wgpu::BlasBuildEntry {
            blas,
            geometry: wgpu::BlasGeometries::TriangleGeometries(vec![wgpu::BlasTriangleGeometry {
                size, vertex_buffer: &vertex_buffer, first_vertex: o[1], vertex_stride: size_of::<Vertex>() as u64,
                index_buffer: Some(&index_buffer), first_index: Some(o[0]), transform_buffer: None, transform_buffer_offset: None,
            }]),
        }).collect();
        let mut encoder = self.device.create_command_encoder(&Default::default());
        encoder.build_acceleration_structures(&builds, []);
        let mut world = World::empty(self, meshes.len());
        world.fill(self, &mut encoder, (&vertex_buffer, &index_buffer), meshes.iter().zip(&scene.things).zip(&objects).map(|((blas, (mesh, material, place)), o)| {
            let bounds = mesh.vertices.iter().fold([Vec3::MAX, Vec3::MIN], |[l, h], v| [l.min(v.pos), h.max(v.pos)]);
            (blas, [o[0], o[1]], *place, *material, Some(bounds))
        }));
        self.queue.submit([encoder.finish()]);
        world
    }

    /// Without `denoiser` its buffers stay tiny: they are most of the memory.
    pub fn target(&self, width: u32, height: u32, denoiser: bool) -> Target {
        let n = (width * height) as u64;
        let make = |bytes: u64| self.device.create_buffer(&wgpu::BufferDescriptor { label: None, size: bytes.max(64), usage: U::STORAGE | U::COPY_SRC | U::COPY_DST, mapped_at_creation: false });
        let two = |bytes: u64| [(); 2].map(|_| make(if denoiser { n * bytes } else { 0 }));
        Target { width, height, light: make(n * PIXEL[0]), surface: two(PIXEL[1]), history: two(PIXEL[2]), filter: two(PIXEL[3]), frame: 0, before: None, denoised: None }
    }
    /// `numbers`: the bindings the pass uses. It may only be given those.
    pub(crate) fn group(&self, pipeline: &wgpu::ComputePipeline, numbers: &[u32], resources: &[wgpu::BindingResource]) -> wgpu::BindGroup {
        let entries: Vec<_> = numbers.iter().map(|&n| wgpu::BindGroupEntry { binding: n, resource: resources[n as usize].clone() }).collect();
        self.device.create_bind_group(&wgpu::BindGroupDescriptor { label: None, layout: &pipeline.get_bind_group_layout(0), entries: &entries })
    }
    fn run(&self, encoder: &mut wgpu::CommandEncoder, pipeline: &wgpu::ComputePipeline, group: &wgpu::BindGroup, t: &Target) {
        let mut pass = encoder.begin_compute_pass(&Default::default());
        pass.set_pipeline(pipeline);
        pass.set_bind_group(0, group, &[]);
        pass.dispatch_workgroups(t.width.div_ceil(8), t.height.div_ceil(8), 1);
    }

    /// Traces one frame. With `denoise` it is cleaned up with the frames before, otherwise added to them.
    /// The lamps and the camera are the scene's of now; its things are those of `world`.
    pub fn frame(&self, world: &World, scene: &Scene, set: &TraceSettings, t: &mut Target, denoise: bool) -> Option<wgpu::SubmissionIndex> {
        let camera = Camera::of(&scene.seen(t.width as f32 / t.height as f32));
        let forward = camera.forward;
        let with_caustics = world.water_level.is_some() && set.flags & FLAG_CAUSTICS != 0 && set.flags & FLAG_WATER != 0;
        let set = if with_caustics { *set } else { TraceSettings { flags: set.flags & !FLAG_CAUSTICS, ..*set } };
        // SAFETY: twelve plain 4-byte numbers.
        let set: [u32; 12] = unsafe { std::mem::transmute(set) };
        let uniform = self.buffer(bytemuck::bytes_of(&Frame {
            set, eye: camera.eye, frame: t.frame, right: camera.right, width: t.width, up: camera.up, height: t.height, forward,
            lamps: scene.lamps.len() as u32, to_sun: scene.to_sun.normalize(), centred: denoise as u32, sun: scene.sun, sky: scene.sky, horizon: scene.horizon, water_level: world.water_level.unwrap_or(0.0), water: world.water_level.is_some() as u32, ..Zeroable::zeroed()
        }), U::UNIFORM);
        let none = [Lamp::zeroed()];
        let lamps = self.buffer(bytemuck::cast_slice(if scene.lamps.is_empty() { &none } else { &scene.lamps }), U::STORAGE);
        let (now, old) = (t.frame as usize % 2, (t.frame as usize + 1) % 2);
        let mut encoder = self.device.create_command_encoder(&Default::default());
        if denoise {
            encoder.clear_buffer(&t.light, 0, None);
        }
        let all = [
            world.tlas.as_binding(), uniform.as_entire_binding(), world.vertices.as_entire_binding(), world.indices.as_entire_binding(), world.objects.as_entire_binding(),
            world.materials.as_entire_binding(), lamps.as_entire_binding(), t.light.as_entire_binding(), self.shine.as_entire_binding(), t.surface[now].as_entire_binding(),
            self.caustics.as_entire_binding(), self.caustics.as_entire_binding(),
        ];
        if with_caustics {
            encoder.clear_buffer(&self.caustics, 0, None);
            let group = self.group(&self.caustics_pass, &[0, 1, 2, 3, 4, 5, 11], &all);
            let mut pass = encoder.begin_compute_pass(&Default::default());
            pass.set_pipeline(&self.caustics_pass);
            pass.set_bind_group(0, &group, &[]);
            pass.dispatch_workgroups(CAUSTICS_GRID / 8, CAUSTICS_GRID / 8, 1);
        }
        let group = self.group(&self.trace, &[0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10], &all);
        self.run(&mut encoder, &self.trace, &group, t);
        t.denoised = None;
        if denoise {
            let first = t.before.is_none() as u32;
            let filter = |step| self.buffer(bytemuck::bytes_of(&Filter { now: camera, before: t.before.unwrap_or(camera), width: t.width, height: t.height, step, frames: 32.0, first, pad: [0; 3] }), U::UNIFORM);
            let all = |pipeline, numbers: &[u32], step, from: &wgpu::Buffer, to: &wgpu::Buffer| self.group(pipeline, numbers, &[
                filter(step).as_entire_binding(), t.light.as_entire_binding(), t.surface[now].as_entire_binding(), t.surface[old].as_entire_binding(),
                t.history[old].as_entire_binding(), t.history[now].as_entire_binding(), from.as_entire_binding(), to.as_entire_binding(),
            ]);
            self.run(&mut encoder, &self.over_time, &all(&self.over_time, &[0, 1, 2, 3, 4, 5, 7], 0, &t.filter[1], &t.filter[0]), t);
            const STEPS: [u32; 5] = [1, 2, 4, 8, 16];
            for (i, step) in STEPS.into_iter().enumerate() {
                self.run(&mut encoder, &self.blur, &all(&self.blur, &[0, 2, 5, 6, 7], step, &t.filter[i % 2], &t.filter[(i + 1) % 2]), t);
            }
            t.denoised = Some(STEPS.len() % 2);
        }
        (t.before, t.frame) = (Some(camera), t.frame + 1);
        self.queue.submit([encoder.finish()])
    }
    /// Until the card has finished that work; anything done is also cleaned up.
    pub fn wait_for(&self, work: wgpu::SubmissionIndex) {
        let _ = self.device.poll(wgpu::PollType::Wait { submission_index: Some(work), timeout: Some(std::time::Duration::from_secs(5)) });
    }
    pub fn wait(&self) {
        let _ = self.device.poll(wgpu::PollType::wait_indefinitely());
    }

    /// What the compose pass reads: the light as traced, cleaned up, the first hits, and the camera. None before the first
    /// denoised frame.
    pub(crate) fn finished<'a>(&self, t: &'a Target) -> Option<([&'a wgpu::Buffer; 3], Camera)> {
        let c = Camera { pad0: t.width as f32, pad1: t.height as f32, ..t.before? };
        Some(([&t.light, &t.filter[t.denoised?], &t.surface[(t.frame as usize + 1) % 2]], c))
    }
    /// Leaves a game's textures in the states the renderer takes them in: see `import::texture`.
    pub(crate) fn give_back(&self, encoder: &mut wgpu::CommandEncoder, picture: &wgpu::Texture, depth: &wgpu::Texture) {
        let to = |texture, state| wgpu::TextureTransition { texture, selector: None, state };
        encoder.transition_resources(std::iter::empty(), [to(picture, wgpu::TextureUses::COLOR_TARGET), to(depth, wgpu::TextureUses::RESOURCE)].into_iter());
    }
    /// The light at each pixel, denoised if the frame was.
    pub fn read(&self, t: &Target) -> Vec<Vec3> {
        let Some(i) = t.denoised else { return self.read_traced(t) };
        let half = |v: u32| half::f16::from_bits(v as u16).to_f32();
        bytemuck::cast_slice::<u8, [u32; 2]>(&self.read_back(&t.filter[i])).iter().map(|p| vec3(half(p[0]), half(p[0] >> 16), half(p[1]))).collect()
    }
    /// The light as traced: a sum, and the number of frames in it.
    pub fn read_traced(&self, t: &Target) -> Vec<Vec3> {
        bytemuck::cast_slice::<u8, [f32; 4]>(&self.read_back(&t.light)).iter().map(|p| vec3(p[0], p[1], p[2]) / p[3]).collect()
    }
    /// How far the first hit is at each pixel, 0 for the sky. Only after a denoised frame.
    pub fn read_distance(&self, t: &Target) -> Vec<f32> {
        bytemuck::cast_slice::<u8, [f32; 4]>(&self.read_back(&t.surface[(t.frame as usize + 1) % 2])).iter().map(|p| p[0]).collect()
    }
    /// A picture's bytes, with `each` per pixel.
    pub fn read_texture(&self, t: &wgpu::Texture, each: u32) -> Vec<u8> {
        let (size, row) = (t.size(), (t.width() * each).next_multiple_of(256));
        let b = self.device.create_buffer(&wgpu::BufferDescriptor { label: None, size: row as u64 * size.height as u64, usage: U::COPY_DST | U::COPY_SRC, mapped_at_creation: false });
        let mut encoder = self.device.create_command_encoder(&Default::default());
        let to = wgpu::TexelCopyBufferInfo { buffer: &b, layout: wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(row), rows_per_image: None } };
        encoder.copy_texture_to_buffer(t.as_image_copy(), to, size);
        self.queue.submit([encoder.finish()]);
        self.read_back(&b).chunks(row as usize).flat_map(|r| &r[..(size.width * each) as usize]).copied().collect()
    }
    /// Empty if the card failed; `fault` says why.
    fn read_back(&self, from: &wgpu::Buffer) -> Vec<u8> {
        let size = from.size();
        let back = self.device.create_buffer(&wgpu::BufferDescriptor { label: None, size, usage: U::MAP_READ | U::COPY_DST, mapped_at_creation: false });
        let mut encoder = self.device.create_command_encoder(&Default::default());
        encoder.copy_buffer_to_buffer(from, 0, &back, 0, size);
        self.queue.submit([encoder.finish()]);
        back.slice(..).map_async(wgpu::MapMode::Read, |_| ());
        self.wait();
        back.slice(..).get_mapped_range().map(|d| d.to_vec()).unwrap_or_default()
    }

    /// The average light at each pixel after `frames` frames.
    pub fn render(&self, scene: &Scene, set: &TraceSettings, (width, height): (u32, u32), frames: u32) -> Vec<Vec3> {
        let (world, mut t) = (self.world(scene), self.target(width, height, false));
        for _ in 0..frames {
            self.frame(&world, scene, set, &mut t, false);
            self.wait();
        }
        self.read(&t)
    }
}
