//! The traced light in a running game: from what it draws to the change in its picture. All parts meet here: world.rs
//! decides what is there, gather.rs has it on the card, render.rs traces, compose.rs puts it into the picture.
use crate::moment::{self, Facts, Moment, Order, Signs};
use crate::capture::MeshKey;
use crate::compose::{Composer, How, Show, Transfer};
use crate::gather::{Format, From, Gather, Source};
use crate::inputs::Lens;
use crate::recipe::Up;
use crate::render::{Renderer, Scene, Target, View, matt};
use crate::reshade::InputElement;
use crate::settings::{FLAG_ADDED, TraceSettings};
use crate::world::{Camera, Draw, Gap, Limits, Matrix, World};
use glam::{Mat4, Vec3, Vec4, vec3};
use std::collections::{HashMap, HashSet};

/// How a pipeline's vertices are written, as far as rays need it.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Layout {
    pub position: (Format, u32),
    pub normal: (Format, u32),
    /// 0: given with each draw.
    pub stride: u32,
    /// Bent by bones: where its vertices really are is only known on the card.
    pub posed: bool,
}
impl Layout {
    /// None: not a list of triangles with positions in the first buffer.
    pub fn of(elements: &[InputElement], triangles: bool) -> Option<Self> {
        let name = |e: &InputElement| if e.semantic.is_null() { String::new() } else { unsafe { std::ffi::CStr::from_ptr(e.semantic) }.to_string_lossy().to_uppercase() };
        let mut mine: Vec<_> = elements.iter().filter(|e| e.buffer == 0 && e.per_instances == 0).collect();
        mine.sort_by_key(|e| e.location);
        // Vulkan has numbers only: the first is the position everywhere.
        let p = mine.iter().find(|e| name(e).contains("POSITION")).or(mine.first())?;
        let position = Format::of(p.format).filter(|f| matches!(f, Format::Float3 | Format::Half4 | Format::Snorm16))?;
        let n = mine.iter().find(|e| name(e).contains("NORMAL"));
        const BONES: [u32; 3] = [30, 12, 3]; // four whole numbers of 8, 16 or 32 bits
        let posed = elements.iter().any(|e| name(e).contains("BLENDIND") || name(e).contains("BONE") || BONES.contains(&e.format));
        triangles.then_some(Self { position: (position, p.offset), normal: n.and_then(|n| Some((Format::of(n.format)?, n.offset))).unwrap_or((Format::None, 0)), stride: p.stride, posed })
    }
}

/// One draw of the game's.
#[derive(Clone, Debug)]
pub struct Seen {
    pub mesh: MeshKey,
    pub source: Source,
    pub place: Matrix,
    /// Drawn onto a picture, not only into a depth map.
    pub colored: bool,
}

/// What the game showed in this frame.
pub struct Now<'a> {
    pub seen: Vec<Seen>,
    pub gaps: Vec<(Gap, u32)>,
    pub eye: Vec3,
    pub forward: Vec3,
    pub lens: Lens,
    pub up: Up,
    pub flip: bool,
    pub picture: &'a wgpu::Texture,
    pub depth: &'a wgpu::Texture,
    /// Drawn onto a picture with depth: tells a world from a menu.
    pub triangles: u64,
    /// Bytes to give up, from budget.rs.
    pub give_up: u64,
}
#[derive(Clone, Copy, Debug)]
pub struct Wish {
    pub set: TraceSettings,
    /// Of the traced light, along each side.
    pub scale: f32,
    pub show: Show,
    pub transfer: Transfer,
    pub strength: f32,
    /// Towards the sun, in the renderer's world with y up, and how much brighter it is than the open sky.
    pub to_sun: Vec3,
    pub sun: f32,
    pub distance: f32,
    /// Fewer triangles than this are a menu or a map.
    pub least: u64,
}

pub struct Live {
    gather: Gather,
    world: World,
    target: Option<Target>,
    composer: Composer,
    sources: HashMap<MeshKey, Source>,
    /// One name per mesh, whichever pass drew it: the same number of indices at the same place is the same thing.
    names: HashMap<([[u32; 4]; 3], u32), MeshKey>,
    gaps: Vec<(Gap, u32)>,
    draws: usize,
    moment: Moment,
    /// The last picture was left as it is.
    paused: bool,
}

/// The way to the sun in the renderer's world, from a line in the game's: the sun and the moon only light from above.
pub fn sunward(line: [f32; 3], up: Up) -> Vec3 {
    let v = turn(up).transform_vector3(Vec3::from(line));
    if v.y < 0.0 { -v } else { v }
}
fn turn(up: Up) -> Mat4 {
    match up {
        Up::Y => Mat4::IDENTITY,
        Up::Z => Mat4::from_cols(Vec4::X, -Vec4::Z, Vec4::Y, Vec4::W),
    }
}
fn full(m: &Matrix) -> Mat4 {
    Mat4::from_cols_array_2d(&[m[0], m[1], m[2], [0.0, 0.0, 0.0, 1.0]]).transpose()
}

impl Live {
    pub fn new(r: &Renderer) -> Self {
        Self { gather: Gather::new(r), world: World::default(), target: None, composer: Composer::new(r), sources: HashMap::new(), names: HashMap::new(), gaps: vec![], draws: 0, moment: Moment::default(), paused: false }
    }
    /// The view as the renderer has it.
    pub fn view(n: &Now) -> View {
        let t = turn(n.up);
        let v = |a: [f32; 3]| t.transform_vector3(Vec3::from(a));
        View { eye: t.transform_point3(n.eye), forward: t.transform_vector3(n.forward), right: v(n.lens.right), up: v(n.lens.up) * if n.flip { -1.0 } else { 1.0 } }
    }

    /// A frame without a camera: a map, a film, a loading screen. The world is kept for when play goes on.
    pub fn flat(&mut self) {
        self.paused = true;
        self.moment.frame(&Facts::default(), &Signs::default());
    }
    /// One frame. False if the picture wasn't changed: nothing to show yet.
    ///
    /// # Safety
    /// As for `Gather::frame`; the textures are in the states they were imported with.
    pub unsafe fn frame(&mut self, r: &Renderer, now: Now, wish: &Wish) -> bool {
        let view = Self::view(&now);
        (self.draws, self.gaps) = (now.seen.len(), now.gaps.clone());
        let signs = Signs { triangles: wish.least, ..Default::default() };
        let seen = moment::View { eye: view.eye.into(), forward: view.forward.normalize().into(), fov: 2.0 * view.up.length().atan().to_degrees() };
        let order = self.moment.frame(&Facts { camera: Some(seen), scene_triangles: now.triangles }, &signs);
        self.paused = order == Order::Pause;
        if now.triangles < wish.least {
            return false; // an object turning in a menu isn't the world
        }
        self.collect(&now, wish);

        let turn = turn(now.up);
        // Materials aren't read yet: a middling grey gives light back as most ground and walls do.
        let grey = matt(Vec3::splat(0.3));
        let things: Vec<_> = self.world.things().map(|t| (t.mesh, turn * full(&t.place), grey)).collect();
        unsafe { self.gather.frame(r, things) };

        let size = now.picture.size();
        let (w, h) = (((size.width as f32 * wish.scale) as u32).max(16), ((size.height as f32 * wish.scale) as u32).max(16));
        if self.target.as_ref().is_none_or(|t| (t.width, t.height) != (w, h)) {
            self.target = Some(r.target(w, h, true));
        }
        if self.paused {
            return false;
        }
        let Some(world) = self.gather.world().filter(|w| w.things() > 0) else { return false };
        let target = self.target.as_mut().unwrap();
        if order == Order::Fresh {
            target.forget();
        }
        // The open sky is 1 all around and without colour, so that only what is really there gives any.
        let sky = Vec3::ONE;
        let scene = Scene { view: Some(view), to_sun: wish.to_sun, sun: Vec3::splat(wish.sun * std::f32::consts::PI), sky, horizon: sky, ..Scene::dark(view.eye, view.eye + view.forward) };
        // Reflections need the surfaces' smoothness, which isn't read yet.
        let set = TraceSettings { flags: wish.set.flags | FLAG_ADDED, refl_roughness: 0.0, ..wish.set };
        r.frame(world, &scene, &set, target, true);

        let [a, b] = now.lens.depth;
        let how = How { show: wish.show, transfer: wish.transfer, strength: wish.strength, sky: [sky, sky], depth: [a, b, 1.0] };
        let mut encoder = r.device.create_command_encoder(&Default::default());
        let done = self.composer.run(r, &mut encoder, target, &view, now.picture, now.depth, &how);
        r.give_back(&mut encoder, now.picture, now.depth);
        r.queue.submit([encoder.finish()]);
        self.composer.submitted();
        done
    }

    /// Brings the world up to this frame.
    fn collect(&mut self, now: &Now, wish: &Wish) {
        let bits = |m: &Matrix| m.map(|r| r.map(f32::to_bits));
        if self.names.len() > 200_000 {
            self.names.clear();
        }
        // What was drawn onto the picture gives the names, so shadow maps don't add a second copy of everything.
        for colored in [true, false] {
            for s in now.seen.iter().filter(|s| s.colored == colored) {
                let mesh = *self.names.entry((bits(&s.place), s.source.index_count)).or_insert(s.mesh);
                if mesh == s.mesh {
                    self.sources.entry(mesh).or_insert_with(|| s.source.clone());
                }
                let far = self.gather.bounds(&mesh).map(|[lo, hi]| lo.abs().max(hi.abs()).length());
                self.world.draw(Draw {
                    mesh, triangles: s.source.index_count / 3, bytes: s.source.index_count as u64 * 24, radius: far.unwrap_or(5.0), place: s.place, posed: false,
                });
            }
        }
        let corner = (Vec3::from(now.lens.right) + Vec3::from(now.lens.up) + now.forward).normalize().dot(now.forward);
        let camera = Camera { eye: now.eye.into(), forward: now.forward.into(), corner };
        let work = self.world.end_frame(&camera, &Limits { distance: wish.distance, ..Default::default() }, now.give_up);
        work.free.iter().for_each(|k| self.gather.free(k));
        for k in &work.build {
            if let Some(s) = self.sources.get(k) {
                self.gather.add(*k, s.clone());
            }
        }
        if self.sources.len() > 50_000 {
            let used: HashSet<_> = self.world.things().map(|t| t.mesh).collect();
            self.sources.retain(|k, _| used.contains(k));
        }
    }

    /// The game destroys a buffer: call before it does.
    pub fn buffer_goes(&mut self, r: &Renderer, raw: u64) {
        self.gather.buffer_goes(r, raw);
        for k in self.world.buffer_goes(raw) {
            self.gather.free(&k);
        }
        self.names.retain(|_, k| k.index_buffer != raw && k.vertex_buffer != raw);
        let of = |f: &From| matches!(f, From::Card(b, _) if *b == raw);
        self.sources.retain(|_, s| !of(&s.indices) && !of(&s.vertices));
    }
    /// Bytes of video memory that the world and the traced light take, about.
    pub fn bytes(&self) -> u64 {
        // A compacted structure is about as large as the vertices and indices it is made from.
        self.gather.numbers().2 * 2 + self.target.as_ref().map_or(0, |t| Target::bytes((t.width, t.height), true))
    }
    pub fn text(&self) -> String {
        let (ready, coming, _) = self.gather.numbers();
        let mut s = format!("{} draws; {} things from {ready} meshes, {coming} on their way; {:.0} MB", self.draws, self.gather.world().map_or(0, |w| w.things()), self.bytes() as f64 / 1e6);
        if self.paused {
            s += "; paused: a menu, a map or a film";
        } else if let Some(m) = self.composer.matches {
            s += &format!("; the world for rays agrees with {:.0} % of the picture", m * 100.0);
        }
        let not: Vec<_> = self.gaps.iter().map(|(g, n)| format!("{} {n}", g.text())).chain(self.gather.refused.iter().map(|(why, n)| format!("{why} {n}"))).collect();
        if !not.is_empty() {
            s += &format!("\nLeft out: {}", not.join(", "));
        }
        s
    }
    pub fn matches(&self) -> Option<f32> {
        self.composer.matches
    }
}

/// From the sliders: degrees over the horizon, and around.
pub fn to_sun(height: f32, around: f32) -> Vec3 {
    let (h, a) = (height.to_radians(), around.to_radians());
    vec3(h.cos() * a.sin(), h.sin(), h.cos() * a.cos())
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn layouts_are_understood() {
        let e = |location, semantic: Option<&'static std::ffi::CStr>, format, buffer, offset| InputElement {
            location, semantic: semantic.map_or(std::ptr::null(), |s| s.as_ptr()), semantic_index: 0, format, buffer, offset, stride: 32, per_instances: 0,
        };
        let named = [e(0, Some(c"TEXCOORD"), 34, 0, 16), e(0, Some(c"POSITION"), 6, 0, 0), e(0, Some(c"NORMAL"), 31, 0, 12)];
        let l = Layout::of(&named, true).unwrap();
        assert_eq!((l.position, l.normal, l.stride, l.posed), ((Format::Float3, 0), (Format::Snorm8, 12), 32, false));
        let numbered = [e(3, None, 30, 0, 20), e(1, None, 28, 0, 12), e(0, None, 6, 0, 0)];
        let l = Layout::of(&numbered, true).unwrap();
        assert_eq!((l.position, l.normal.0, l.posed), ((Format::Float3, 0), Format::None, true));
        assert_eq!(Layout::of(&named, false), None, "strips and lines");
        assert_eq!(Layout::of(&[], true), None);
        assert_eq!(Layout::of(&[e(0, None, 28, 0, 0)], true), None, "colours aren't positions");
    }
    #[test]
    fn up_is_turned_to_y() {
        let t = turn(Up::Z);
        assert_eq!((t.transform_vector3(Vec3::Z), t.transform_vector3(Vec3::X), t.determinant()), (Vec3::Y, Vec3::X, 1.0));
        assert!((to_sun(90.0, 0.0) - Vec3::Y).length() < 1e-6 && (to_sun(0.0, 90.0) - Vec3::X).length() < 1e-6);
        let place: Matrix = [[0., -1., 0., 5.], [1., 0., 0., 6.], [0., 0., 1., 7.]];
        assert_eq!(full(&place).transform_point3(Vec3::X), vec3(5., 7., 7.));
    }
}
