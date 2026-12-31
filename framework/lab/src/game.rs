//! Plays the game in the tests: its memory, its picture, its depth.
use crate::*;
use claude_tracing::capture::MeshKey;
use claude_tracing::gather::{Format, From, Source};
use claude_tracing::settings::FLAG_AMBIENT;
use glam::Vec3;
use half::f16;
use wgpu::{BufferUsages as U, TextureFormat as F, TextureUsages as T, hal};

pub const SIZE: (u32, u32) = (240, 160);
pub fn average(lab: &Lab, s: &Scene, set: &TraceSettings, frames: u32) -> Vec<Vec3> {
    lab.render(s, set, SIZE, frames)
}
/// As a game has it: no bounces, and the sky's light as if nothing stood in its way.
pub fn games_own(lab: &Lab, s: &Scene, frames: u32) -> Vec<Vec3> {
    average(lab, s, &TraceSettings { rays: 4, bounces: 0, flags: preset("Balanced").flags | FLAG_AMBIENT, ao_distance: 1e-3, firefly: 0.0, refl_roughness: 0.0, ..preset("Balanced") }, frames)
}
pub const NEAR: f32 = 0.1;
/// The game's depth: reversed, without an end.
pub fn depth(lab: &Lab, s: &Scene) -> Vec<f32> {
    let v = s.seen(SIZE.0 as f32 / SIZE.1 as f32);
    let mut t = lab.target(SIZE.0, SIZE.1, true);
    lab.frame(&lab.world(s), s, &preset("Light"), &mut t, true);
    lab.read_distance(&t).iter().enumerate().map(|(i, d)| {
        let p = [(i as u32 % SIZE.0) as f32, (i as u32 / SIZE.0) as f32];
        let ray = v.forward + v.right * ((p[0] + 0.5) / SIZE.0 as f32 * 2.0 - 1.0) - v.up * ((p[1] + 0.5) / SIZE.1 as f32 * 2.0 - 1.0);
        if *d > 0.0 { NEAR * ray.length() / d } else { 0.0 }
    }).collect()
}
pub fn texture(lab: &Lab, format: F, bytes: &[u8], usage: T) -> wgpu::Texture {
    let size = wgpu::Extent3d { width: SIZE.0, height: SIZE.1, depth_or_array_layers: 1 };
    let t = lab.device.create_texture(&wgpu::TextureDescriptor { label: None, size, mip_level_count: 1, sample_count: 1, dimension: wgpu::TextureDimension::D2, format, usage: usage | T::COPY_DST | T::COPY_SRC, view_formats: &[], texture_binding_view_dimension: None });
    lab.queue.write_texture(t.as_image_copy(), bytes, wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(bytes.len() as u32 / SIZE.1), rows_per_image: None }, size);
    t
}
pub fn halves(p: &[Vec3]) -> Vec<u8> {
    p.iter().flat_map(|c| c.extend(1.0).to_array()).flat_map(|v| f16::from_f32(v).to_le_bytes()).collect()
}
pub fn from_halves(b: &[u8]) -> Vec<Vec3> {
    b.chunks_exact(8).map(|p| Vec3::from_array([0, 2, 4].map(|i| f16::from_le_bytes([p[i], p[i + 1]]).to_f32()))).collect()
}
pub fn error(a: &[Vec3], b: &[Vec3]) -> f32 {
    a.iter().zip(b).map(|(a, b)| (*a - *b).abs().element_sum()).sum::<f32>() / a.iter().map(|a| a.element_sum()).sum::<f32>()
}
pub fn save(name: &str, p: &[Vec3]) {
    if let Ok(dir) = std::env::var("LAB_OUT") {
        let b: Vec<u8> = p.iter().flat_map(|c| c.to_array()).map(|v| (v.max(0.0).powf(1.0 / 2.2) * 255.0).min(255.0) as u8).collect();
        image::save_buffer(format!("{dir}/{name}.png"), &b, SIZE.0, SIZE.1, image::ColorType::Rgb8).unwrap();
    }
}

pub fn raw(b: &wgpu::Buffer) -> u64 {
    unsafe {
        if let Some(b) = b.as_hal::<hal::api::Vulkan>() {
            return ash::vk::Handle::as_raw(b.raw_handle());
        }
        #[cfg(windows)]
        if let Some(b) = b.as_hal::<hal::api::Dx12>() {
            return windows::core::Interface::as_raw(b.raw_resource()) as u64;
        }
    }
    panic!("neither API")
}

pub fn raw_texture(t: &wgpu::Texture) -> u64 {
    unsafe {
        if let Some(t) = t.as_hal::<hal::api::Vulkan>() {
            return ash::vk::Handle::as_raw(t.raw_handle());
        }
        #[cfg(windows)]
        if let Some(t) = t.as_hal::<hal::api::Dx12>() {
            return windows::core::Interface::as_raw(t.raw_resource()) as u64;
        }
    }
    panic!("neither API")
}

/// The game's memory: everything in one buffer, meshes at odd places with junk between them.
#[derive(Default)]
pub struct Game {
    bytes: Vec<u8>,
    pub sources: Vec<(MeshKey, Source)>,
}
pub struct Written {
    pub position: Format,
    pub normal: Format,
    pub wide: bool,
    /// The mesh's vertices start this many vertices after the offset the game gives, or before it.
    pub ahead: i32,
    /// Handed over as bytes, as from memory that only the processor writes.
    pub seen: bool,
}
impl Game {
    pub fn add(&mut self, m: &Mesh, w: &Written) {
        let positions: Vec<Vec3> = m.positions().collect();
        // Squeezed formats hold -1 to 1 (or 0 to 1): the game knows how far each mesh reaches.
        let (lo, hi) = positions.iter().fold((Vec3::MAX, Vec3::MIN), |(l, h), p| (l.min(*p), h.max(*p)));
        let (scale, offset) = match w.position {
            Format::Snorm16 => (((hi - lo) * 0.5).max(Vec3::splat(0.5)), (lo + hi) * 0.5),
            Format::Unorm16 => ((hi - lo).max(Vec3::splat(0.5)), lo),
            _ => (Vec3::ONE, Vec3::ZERO),
        };
        let put = |out: &mut Vec<u8>, f: Format, v: Vec3| {
            let four = v.extend(1.0).to_array();
            match f {
                Format::None => (),
                Format::Float3 => v.to_array().iter().for_each(|x| out.extend(x.to_le_bytes())),
                Format::Half4 => four.iter().for_each(|x| out.extend(f16::from_f32(*x).to_le_bytes())),
                Format::Snorm16 => four.iter().for_each(|x| out.extend(((x * 32767.0).round() as i16).to_le_bytes())),
                Format::Unorm16 => four.iter().for_each(|x| out.extend(((x * 65535.0).round() as u16).to_le_bytes())),
                Format::Snorm8 => four.iter().for_each(|x| out.extend(((x * 127.0).round() as i8).to_le_bytes())),
                Format::Unorm8 => four.iter().for_each(|x| out.push(((x * 0.5 + 0.5) * 255.0).round() as u8)),
                Format::Unorm10 => out.extend((0..3).fold(0u32, |a, i| a | ((four[i] * 0.5 + 0.5) * 1023.0).round() as u32 * (1 << (10 * i))).to_le_bytes()),
            }
        };
        self.bytes.extend((0..52).map(|i| (i * 37) as u8));
        let start = self.bytes.len();
        let (mut stride, mut normal_at) = (0, 0);
        for (p, n) in positions.iter().zip(m.normals()) {
            let from = self.bytes.len();
            put(&mut self.bytes, w.position, (*p - offset) / scale);
            normal_at = self.bytes.len() - from;
            // As the game's shader takes it: turned by the object's stretch along with the position.
            put(&mut self.bytes, w.normal, (n * scale).normalize());
            self.bytes.extend([0xAB; 8]); // texture coordinates
            stride = self.bytes.len() - from;
        }
        self.bytes.extend([0xFF; 6]);
        let index_at = self.bytes.len();
        for i in m.indices() {
            let i = (*i as i32 + w.ahead) as u32;
            if w.wide { self.bytes.extend(i.to_le_bytes()) } else { self.bytes.extend((i as u16).to_le_bytes()) }
        }
        // 32-bit indices lie at multiples of 4.
        let index_at = if w.wide {
            self.bytes.splice(index_at..index_at, [0, 0]);
            index_at + 2
        } else {
            index_at
        };
        self.bytes.resize(self.bytes.len().next_multiple_of(4), 0);
        let nothing = From::Card(0, 0);
        let source = Source {
            indices: nothing.clone(), index_offset: index_at as u64, index_count: m.indices().len() as u32, wide: w.wide,
            vertices: if w.seen { From::Bytes([].into()) } else { nothing }, vertex_offset: start as i64 - w.ahead as i64 * stride as i64, stride: stride as u32,
            position: (w.position, 0), normal: (w.normal, normal_at as u32), scale, offset,
        };
        let key = MeshKey { index_buffer: 1, index_offset: index_at as u64, first_index: 0, index_count: source.index_count, vertex_buffer: 1, vertex_offset: source.vertex_offset, stride: source.stride };
        self.sources.push((key, source));
    }
    /// The buffer on the card, and the meshes as the add-on would hear of them.
    pub fn load(mut self, lab: &Lab) -> (wgpu::Buffer, Vec<(MeshKey, Source)>) {
        let b = lab.device.create_buffer(&wgpu::BufferDescriptor { label: Some("the game's"), size: self.bytes.len() as u64, usage: U::COPY_DST | U::COPY_SRC | U::VERTEX | U::INDEX, mapped_at_creation: false });
        lab.queue.write_buffer(&b, 0, &self.bytes);
        lab.queue.submit([]);
        for (_, s) in &mut self.sources {
            for f in [&mut s.indices, &mut s.vertices] {
                *f = if let From::Card(..) = f { From::Card(raw(&b), b.size()) } else { From::Bytes(self.bytes.clone().into()) };
            }
        }
        (b, self.sources)
    }
}


/// A depth buffer with these values.
pub fn depth_texture(lab: &Lab, values: &[f32]) -> wgpu::Texture {
    let from = texture(lab, F::R32Float, bytemuck::cast_slice(values), T::TEXTURE_BINDING);
    let size = from.size();
    let to = lab.device.create_texture(&wgpu::TextureDescriptor {
        label: Some("the game's depth"), size, mip_level_count: 1, sample_count: 1, dimension: wgpu::TextureDimension::D2, format: F::Depth32Float, usage: T::RENDER_ATTACHMENT | T::TEXTURE_BINDING, view_formats: &[], texture_binding_view_dimension: None,
    });
    const CODE: &str = "@group(0) @binding(0) var from_: texture_2d<f32>;
        @vertex fn v(@builtin(vertex_index) i: u32) -> @builtin(position) vec4f { return vec4f(f32(i & 1u) * 4.0 - 1.0, f32(i >> 1u) * 4.0 - 1.0, 0.0, 1.0); }
        @fragment fn f(@builtin(position) p: vec4f) -> @builtin(frag_depth) f32 { return textureLoad(from_, vec2i(p.xy), 0).x; }";
    let module = lab.device.create_shader_module(wgpu::ShaderModuleDescriptor { label: None, source: wgpu::ShaderSource::Wgsl(CODE.into()) });
    let pipeline = lab.device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
        label: None, layout: None, cache: None, multiview_mask: None, primitive: Default::default(), multisample: Default::default(),
        depth_stencil: Some(wgpu::DepthStencilState { format: F::Depth32Float, depth_write_enabled: Some(true), depth_compare: Some(wgpu::CompareFunction::Always), stencil: Default::default(), bias: Default::default() }),
        vertex: wgpu::VertexState { module: &module, entry_point: Some("v"), compilation_options: Default::default(), buffers: &[] },
        fragment: Some(wgpu::FragmentState { module: &module, entry_point: Some("f"), compilation_options: Default::default(), targets: &[] }),
    });
    let view = from.create_view(&Default::default());
    let group = lab.device.create_bind_group(&wgpu::BindGroupDescriptor { label: None, layout: &pipeline.get_bind_group_layout(0), entries: &[wgpu::BindGroupEntry { binding: 0, resource: wgpu::BindingResource::TextureView(&view) }] });
    let onto = to.create_view(&Default::default());
    let mut e = lab.device.create_command_encoder(&Default::default());
    {
        let ops = Some(wgpu::Operations { load: wgpu::LoadOp::Clear(0.0), store: wgpu::StoreOp::Store });
        let mut pass = e.begin_render_pass(&wgpu::RenderPassDescriptor { depth_stencil_attachment: Some(wgpu::RenderPassDepthStencilAttachment { view: &onto, depth_ops: ops, stencil_ops: None }), ..Default::default() });
        pass.set_pipeline(&pipeline);
        pass.set_bind_group(0, &group, &[]);
        pass.draw(0..3, 0..1);
    }
    lab.queue.submit([e.finish()]);
    to
}
