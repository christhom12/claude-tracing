//! Puts the traced light into the game's picture (shaders/compose.wgsl): multiplied, so that nothing the artists made is
//! replaced, with a strength, and with views to compare.
use crate::render::{Camera, Renderer, Target, View};
use bytemuck::{Pod, Zeroable};
use glam::Vec3;
use std::sync::{Arc, atomic::{AtomicBool, Ordering::Relaxed}};
use wgpu::{BufferUsages as U, TextureUsages as T};

pub const COMPOSE: &str = include_str!("../shaders/compose.wgsl");

/// What is shown.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum Show {
    On = 0,
    /// The game's own picture on the left.
    Split = 1,
    /// Only the change: grey is none.
    Light = 2,
    /// Green where the world for rays is what the game shows, red where it isn't.
    Match = 3,
}
/// What the picture's numbers mean.
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
#[repr(u32)]
pub enum Transfer {
    Light = 0,
    Srgb = 1,
    Pq = 2,
}
#[derive(Clone, Copy, Debug)]
pub struct How {
    pub show: Show,
    pub transfer: Transfer,
    pub strength: f32,
    /// Sky light overhead and at the horizon, as the light was traced with.
    pub sky: [Vec3; 2],
    /// depth = (a z + b) / (w z), as `camera::Projection` has it.
    pub depth: [f32; 3],
}

#[repr(C)]
#[derive(Clone, Copy, Pod, Zeroable)]
struct Uniform {
    now: Camera,
    traced_by: Camera,
    size: [u32; 2],
    view: u32,
    transfer: u32,
    depth: [f32; 3],
    strength: f32,
    sky: Vec3,
    white: f32,
    horizon: Vec3,
    split: f32,
}
struct Counting {
    buffer: wgpu::Buffer,
    done: Arc<AtomicBool>,
}
pub struct Composer {
    module: wgpu::ShaderModule,
    pipeline: Option<(wgpu::TextureFormat, wgpu::RenderPipeline)>,
    copy: Option<wgpu::Texture>,
    matching: wgpu::Buffer,
    counting: Option<Counting>,
    /// The part of the picture on which the world for rays agrees with the game's depth.
    pub matches: Option<f32>,
}
impl Composer {
    pub fn new(r: &Renderer) -> Self {
        let module = r.device.create_shader_module(wgpu::ShaderModuleDescriptor { label: Some("compose"), source: wgpu::ShaderSource::Wgsl(COMPOSE.into()) });
        let matching = r.device.create_buffer(&wgpu::BufferDescriptor { label: Some("matching"), size: 8, usage: U::STORAGE | U::COPY_SRC | U::COPY_DST, mapped_at_creation: false });
        Self { module, pipeline: None, copy: None, matching, counting: None, matches: None }
    }

    /// Changes `picture`, which `now` sees and `depth` belongs to. False if there is no finished light yet.
    pub fn run(&mut self, r: &Renderer, encoder: &mut wgpu::CommandEncoder, t: &Target, now: &View, picture: &wgpu::Texture, depth: &wgpu::Texture, how: &How) -> bool {
        let Some((light, traced_by)) = r.finished(t) else { return false };
        self.count(r);
        let format = picture.format();
        if self.pipeline.as_ref().is_none_or(|p| p.0 != format) {
            self.pipeline = Some((format, r.device.create_render_pipeline(&wgpu::RenderPipelineDescriptor {
                label: Some("compose"), layout: None, cache: None, multiview_mask: None, primitive: Default::default(), depth_stencil: None, multisample: Default::default(),
                vertex: wgpu::VertexState { module: &self.module, entry_point: Some("whole"), compilation_options: Default::default(), buffers: &[] },
                fragment: Some(wgpu::FragmentState { module: &self.module, entry_point: Some("compose"), compilation_options: Default::default(), targets: &[Some(format.into())] }),
            })));
        }
        let size = picture.size();
        if self.copy.as_ref().is_none_or(|c| c.size() != size || c.format() != format) {
            self.copy = Some(r.device.create_texture(&wgpu::TextureDescriptor {
                label: Some("the picture before"), size, mip_level_count: 1, sample_count: 1, dimension: wgpu::TextureDimension::D2, format, usage: T::COPY_DST | T::TEXTURE_BINDING, view_formats: &[], texture_binding_view_dimension: None,
            }));
        }
        let (copy, pipeline) = (self.copy.as_ref().unwrap(), &self.pipeline.as_ref().unwrap().1);
        encoder.copy_texture_to_texture(picture.as_image_copy(), copy.as_image_copy(), size);
        let uniform = r.buffer(bytemuck::bytes_of(&Uniform {
            now: Camera::of(now), traced_by, size: [size.width, size.height], view: how.show as u32, transfer: how.transfer as u32, depth: how.depth, strength: how.strength,
            // White at 200 nits in the views that show numbers of our own.
            sky: how.sky[0], white: if how.transfer == Transfer::Pq { 0.02 } else { 1.0 }, horizon: how.sky[1], split: 0.5,
        }), U::UNIFORM);
        let aspect = if depth.format().has_depth_aspect() { wgpu::TextureAspect::DepthOnly } else { wgpu::TextureAspect::All };
        let view = |t: &wgpu::Texture, aspect| t.create_view(&wgpu::TextureViewDescriptor { aspect, ..Default::default() });
        let (seen, far) = (view(copy, wgpu::TextureAspect::All), view(depth, aspect));
        let all = [
            uniform.as_entire_binding(), wgpu::BindingResource::TextureView(&seen), wgpu::BindingResource::TextureView(&far),
            light[0].as_entire_binding(), light[1].as_entire_binding(), light[2].as_entire_binding(), self.matching.as_entire_binding(),
        ];
        let entries: Vec<_> = all.into_iter().enumerate().map(|(i, resource)| wgpu::BindGroupEntry { binding: i as u32, resource }).collect();
        let group = r.device.create_bind_group(&wgpu::BindGroupDescriptor { label: None, layout: &pipeline.get_bind_group_layout(0), entries: &entries });
        let onto = view(picture, wgpu::TextureAspect::All);
        {
            let mut pass = encoder.begin_render_pass(&wgpu::RenderPassDescriptor {
                label: Some("compose"),
                color_attachments: &[Some(wgpu::RenderPassColorAttachment { view: &onto, resolve_target: None, depth_slice: None, ops: wgpu::Operations { load: wgpu::LoadOp::Load, store: wgpu::StoreOp::Store } })],
                ..Default::default()
            });
            pass.set_pipeline(pipeline);
            pass.set_bind_group(0, &group, &[]);
            pass.draw(0..3, 0..1);
        }
        if self.counting.is_none() {
            let buffer = r.device.create_buffer(&wgpu::BufferDescriptor { label: None, size: 8, usage: U::MAP_READ | U::COPY_DST, mapped_at_creation: false });
            encoder.copy_buffer_to_buffer(&self.matching, 0, &buffer, 0, 8);
            encoder.clear_buffer(&self.matching, 0, None);
            self.counting = Some(Counting { buffer, done: Default::default() });
        }
        true
    }
    /// After the work of `run` was handed in.
    pub fn submitted(&mut self) {
        if let Some(c) = &self.counting
            && Arc::strong_count(&c.done) == 1
            && !c.done.load(Relaxed)
        {
            let done = c.done.clone();
            c.buffer.slice(..).map_async(wgpu::MapMode::Read, move |ok| done.store(ok.is_ok(), Relaxed));
        }
    }
    fn count(&mut self, r: &Renderer) {
        let _ = r.device.poll(wgpu::PollType::Poll);
        if let Some(c) = self.counting.take_if(|c| c.done.load(Relaxed))
            && let Ok(d) = c.buffer.slice(..).get_mapped_range()
        {
            let [all, known]: [u32; 2] = bytemuck::pod_read_unaligned(&d);
            self.matches = (all > 0).then(|| known as f32 / all as f32);
        }
    }
}
