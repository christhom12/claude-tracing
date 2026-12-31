//! The path tracer (shaders/trace.wgsl) without a game.
use bytemuck::{Pod, Zeroable};
use claude_tracing::settings::{self, TraceSettings};
use glam::{Mat4, Vec3};
use wgpu::util::DeviceExt;

pub const SHADER: &str = include_str!("../../shaders/trace.wgsl");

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
    pad0: f32,
    normal: Vec3,
    pad1: f32,
}

#[derive(Default, Clone)]
pub struct Mesh {
    vertices: Vec<Vertex>,
    indices: Vec<u32>,
}
impl Mesh {
    /// A rectangle: `a` and `b` are half its sides, it faces a x b.
    pub fn quad(mut self, center: Vec3, a: Vec3, b: Vec3) -> Self {
        let first = self.vertices.len() as u32;
        let normal = a.cross(b).normalize();
        self.vertices.extend([-a - b, a - b, a + b, b - a].map(|o| Vertex { pos: center + o, normal, pad0: 0., pad1: 0. }));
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
                self.vertices.push(Vertex { pos: c + normal * radius, normal, pad0: 0., pad1: 0. });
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
}
impl Scene {
    pub fn dark(eye: Vec3, look_at: Vec3) -> Self {
        Self { things: vec![], lamps: vec![], eye, look_at, tan: 0.5, to_sun: Vec3::Y, sun: Vec3::ZERO, sky: Vec3::ZERO, horizon: Vec3::ZERO }
    }
    pub fn with(mut self, mesh: Mesh, m: Material) -> Self {
        self.things.push((mesh, m, Mat4::IDENTITY));
        self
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
    pad0: f32,
    sun: Vec3,
    pad1: f32,
    sky: Vec3,
    pad2: f32,
    horizon: Vec3,
    pad3: f32,
}

/// A preset by name, everything else at its default.
pub fn preset(name: &str) -> TraceSettings {
    let p = settings::PRESETS.iter().find(|p| p.name == name).expect("a preset");
    settings::trace_settings(|id| settings::preset_value(p, id))
}

pub struct Lab {
    device: wgpu::Device,
    queue: wgpu::Queue,
    pipeline: wgpu::ComputePipeline,
    shine: Vec<[f32; 2]>,
    pub card: String,
}
impl Lab {
    pub fn new() -> Self {
        // LAB_API=dx12: Direct3D 12 on Microsoft's software card, with the shader compiler at LAB_DXC.
        let dx12 = std::env::var("LAB_API").is_ok_and(|v| v == "dx12");
        let mut desc = wgpu::InstanceDescriptor { backends: if dx12 { wgpu::Backends::DX12 } else { wgpu::Backends::VULKAN }, ..wgpu::InstanceDescriptor::new_without_display_handle() };
        if let Ok(dxc_path) = std::env::var("LAB_DXC") {
            desc.backend_options.dx12.shader_compiler = wgpu::Dx12Compiler::DynamicDxc { dxc_path };
        }
        let instance = wgpu::Instance::new(desc);
        let options = wgpu::RequestAdapterOptions { force_fallback_adapter: dx12, ..Default::default() };
        let adapter = pollster::block_on(instance.request_adapter(&options)).expect("a card, or a software one (mesa-vulkan-drivers on Linux)");
        assert!(adapter.features().contains(wgpu::Features::EXPERIMENTAL_RAY_QUERY), "{} has no ray queries", adapter.get_info().name);
        let (device, queue) = pollster::block_on(adapter.request_device(&wgpu::DeviceDescriptor {
            required_features: wgpu::Features::EXPERIMENTAL_RAY_QUERY,
            required_limits: adapter.limits(),
            // SAFETY: a test tool; ray queries are the feature under test.
            experimental_features: unsafe { wgpu::ExperimentalFeatures::enabled() },
            ..Default::default()
        }))
        .expect("a device");
        let module = device.create_shader_module(wgpu::ShaderModuleDescriptor { label: Some("trace"), source: wgpu::ShaderSource::Wgsl(SHADER.into()) });
        let pipeline = device.create_compute_pipeline(&wgpu::ComputePipelineDescriptor {
            label: Some("trace"), layout: None, module: &module, entry_point: Some("main"), compilation_options: Default::default(), cache: None,
        });
        Self { device, queue, pipeline, shine: claude_tracing::shine::table(), card: format!("{} ({:?})", adapter.get_info().name, adapter.get_info().backend) }
    }

    /// The average light at each pixel after `frames` frames.
    pub fn render(&self, scene: &Scene, set: &TraceSettings, (width, height): (u32, u32), frames: u32) -> Vec<Vec3> {
        let buffer = |data: &[u8], usage| self.device.create_buffer_init(&wgpu::util::BufferInitDescriptor { label: None, contents: data, usage });
        let (mut vertices, mut indices, mut objects) = (vec![], vec![], vec![]);
        for (i, (m, _, _)) in scene.things.iter().enumerate() {
            objects.push([indices.len() as u32, vertices.len() as u32, i as u32, 0]);
            vertices.extend_from_slice(&m.vertices);
            indices.extend_from_slice(&m.indices);
        }
        use wgpu::BufferUsages as U;
        let vertex_buffer = buffer(bytemuck::cast_slice(&vertices), U::STORAGE | U::BLAS_INPUT);
        let index_buffer = buffer(bytemuck::cast_slice(&indices), U::STORAGE | U::BLAS_INPUT);
        let flags = wgpu::AccelerationStructureFlags::PREFER_FAST_TRACE;
        let update_mode = wgpu::AccelerationStructureUpdateMode::Build;
        let sizes: Vec<_> = scene.things.iter().map(|(m, _, _)| wgpu::BlasTriangleGeometrySizeDescriptor {
            vertex_format: wgpu::VertexFormat::Float32x3, vertex_count: m.vertices.len() as u32,
            index_format: Some(wgpu::IndexFormat::Uint32), index_count: Some(m.indices.len() as u32), flags: wgpu::AccelerationStructureGeometryFlags::OPAQUE,
        }).collect();
        let meshes: Vec<_> = sizes.iter().map(|s| self.device.create_blas(
            &wgpu::CreateBlasDescriptor { label: None, flags, update_mode }, wgpu::BlasGeometrySizeDescriptors::Triangles { descriptors: vec![s.clone()] },
        )).collect();
        let mut world = self.device.create_tlas(&wgpu::CreateTlasDescriptor { label: None, max_instances: meshes.len() as u32, flags, update_mode });
        for (i, (blas, thing)) in meshes.iter().zip(&scene.things).enumerate() {
            let rows: [f32; 12] = thing.2.transpose().to_cols_array()[..12].try_into().unwrap();
            world[i] = Some(wgpu::TlasInstance::new(blas, rows, i as u32, 0xff, 0, wgpu::AccelerationStructureInstanceFlags::empty()));
        }
        let builds: Vec<_> = meshes.iter().zip(&sizes).zip(&objects).map(|((blas, size), o)| wgpu::BlasBuildEntry {
            blas,
            geometry: wgpu::BlasGeometries::TriangleGeometries(vec![wgpu::BlasTriangleGeometry {
                size, vertex_buffer: &vertex_buffer, first_vertex: o[1], vertex_stride: size_of::<Vertex>() as u64,
                index_buffer: Some(&index_buffer), first_index: Some(o[0]), transform_buffer: None, transform_buffer_offset: None,
            }]),
        }).collect();
        let mut encoder = self.device.create_command_encoder(&Default::default());
        encoder.build_acceleration_structures(&builds, [&world]);
        self.queue.submit([encoder.finish()]);

        let forward = (scene.look_at - scene.eye).normalize();
        let right = forward.cross(if forward.y.abs() > 0.99 { Vec3::Z } else { Vec3::Y }).normalize();
        let materials: Vec<_> = scene.things.iter().map(|t| t.1).collect();
        let lamps = if scene.lamps.is_empty() { vec![Lamp::zeroed()] } else { scene.lamps.clone() };
        // SAFETY: twelve plain 4-byte numbers.
        let set: [u32; 12] = unsafe { std::mem::transmute(*set) };
        let size = (width * height) as u64 * 16;
        let light = self.device.create_buffer(&wgpu::BufferDescriptor { label: None, size, usage: U::STORAGE | U::COPY_SRC, mapped_at_creation: false });
        let back = self.device.create_buffer(&wgpu::BufferDescriptor { label: None, size, usage: U::MAP_READ | U::COPY_DST, mapped_at_creation: false });
        let (material_buffer, lamp_buffer, object_buffer) =
            (buffer(bytemuck::cast_slice(&materials), U::STORAGE), buffer(bytemuck::cast_slice(&lamps), U::STORAGE), buffer(bytemuck::cast_slice(&objects), U::STORAGE));
        let shine = buffer(bytemuck::cast_slice(&self.shine), U::STORAGE);
        for frame in 0..frames {
            let uniform = buffer(bytemuck::bytes_of(&Frame {
                set, eye: scene.eye, frame, right: right * scene.tan * width as f32 / height as f32, width, up: right.cross(forward) * scene.tan, height, forward,
                lamps: scene.lamps.len() as u32, to_sun: scene.to_sun.normalize(), sun: scene.sun, sky: scene.sky, horizon: scene.horizon, ..Zeroable::zeroed()
            }), U::UNIFORM);
            let group = self.device.create_bind_group(&wgpu::BindGroupDescriptor {
                label: None, layout: &self.pipeline.get_bind_group_layout(0),
                entries: &[
                    wgpu::BindGroupEntry { binding: 0, resource: world.as_binding() },
                    wgpu::BindGroupEntry { binding: 1, resource: uniform.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 2, resource: vertex_buffer.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 3, resource: index_buffer.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 4, resource: object_buffer.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 5, resource: material_buffer.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 6, resource: lamp_buffer.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 7, resource: light.as_entire_binding() },
                    wgpu::BindGroupEntry { binding: 8, resource: shine.as_entire_binding() },
                ],
            });
            let mut encoder = self.device.create_command_encoder(&Default::default());
            {
                let mut pass = encoder.begin_compute_pass(&Default::default());
                pass.set_pipeline(&self.pipeline);
                pass.set_bind_group(0, &group, &[]);
                pass.dispatch_workgroups(width.div_ceil(8), height.div_ceil(8), 1);
            }
            self.queue.submit([encoder.finish()]);
            self.device.poll(wgpu::PollType::wait_indefinitely()).unwrap();
        }
        let mut encoder = self.device.create_command_encoder(&Default::default());
        encoder.copy_buffer_to_buffer(&light, 0, &back, 0, size);
        self.queue.submit([encoder.finish()]);
        back.slice(..).map_async(wgpu::MapMode::Read, |r| r.unwrap());
        self.device.poll(wgpu::PollType::wait_indefinitely()).unwrap();
        let data = back.slice(..).get_mapped_range().expect("mapped");
        bytemuck::cast_slice::<u8, [f32; 4]>(&data).iter().map(|p| Vec3::new(p[0], p[1], p[2]) / p[3]).collect()
    }
}
impl Default for Lab {
    fn default() -> Self {
        Self::new()
    }
}

/// The shader as the add-on will need it: SPIR-V for Vulkan, HLSL for Direct3D 12.
pub fn translate() -> (Vec<u32>, String) {
    use naga::{back, valid};
    let module = naga::front::wgsl::Frontend::new_with_options(naga::front::wgsl::Options { capabilities: valid::Capabilities::all(), ..naga::front::wgsl::Options::new() })
        .parse(SHADER).unwrap_or_else(|e| panic!("{}", e.emit_to_string(SHADER)));
    let info = valid::Validator::new(valid::ValidationFlags::all(), valid::Capabilities::all()).validate(&module).expect("a valid shader");
    let spv = back::spv::write_vec(&module, &info, &back::spv::Options { lang_version: (1, 4), ..Default::default() }, None).expect("SPIR-V");
    let mut hlsl = String::new();
    let options = back::hlsl::Options { shader_model: back::hlsl::ShaderModel::V6_5, ..Default::default() };
    back::hlsl::Writer::new(&mut hlsl, &options, &Default::default()).write(&module, &info, None).expect("HLSL");
    (spv, hlsl)
}
