//! Frame capture: every pass of a frame with its targets, shaders and inputs. That is how a game's profile gets filled in.
//!
//! Each command list records its own passes, and they join the frame when the list is executed, so games that record
//! on many threads come out in the right order. Candidates are judged by what a pass does, never by texture format:
//! RenoDX upgrades formats.
use crate::inputs::{self, Sample};
use crate::reshade::{ResourceDesc, kind};
use std::collections::{HashMap, HashSet};
use std::fmt::Write;

#[derive(Clone, Copy, Debug, Default, PartialEq, Eq, Hash)]
pub struct Shaders {
    pub vs: u32,
    pub ps: u32,
    pub cs: u32,
}

#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub struct MeshKey {
    pub index_buffer: u64,
    pub index_offset: u64,
    pub first_index: u32,
    pub index_count: u32,
    pub vertex_buffer: u64,
    pub vertex_offset: i64,
    pub stride: u32,
}

/// Draws in a row with the same targets and shaders, or one dispatch.
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Pass {
    pub compute: bool,
    pub shaders: Shaders,
    /// Resources, not views.
    pub color: Vec<u64>,
    pub depth: Option<u64>,
    pub draws: u32,
    pub indirect: u32,
    pub instanced: u32,
    pub triangles: u64,
    pub max_vertices: u32,
    pub meshes: Vec<MeshKey>,
    pub groups: [u32; 3],
    /// Textures made readable or writable since the pass before.
    pub reads: Vec<u64>,
    pub writes: Vec<u64>,
    /// What a few of its draws read.
    pub samples: Vec<Sample>,
    /// Which command list it was in, in the order they were handed to the card.
    pub list: u32,
}

impl Pass {
    pub fn continues(&self, next: &Pass) -> bool {
        !self.compute && !next.compute && self.list == next.list && self.shaders == next.shaders && self.color == next.color && self.depth == next.depth && next.reads.is_empty() && next.writes.is_empty()
    }
    pub fn absorb(&mut self, next: Pass) {
        self.draws += next.draws;
        self.indirect += next.indirect;
        self.instanced += next.instanced;
        self.triangles += next.triangles;
        self.max_vertices = self.max_vertices.max(next.max_vertices);
        self.meshes.extend(next.meshes);
        self.samples.extend(next.samples);
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Role {
    Scene,
    Shadow,
    TonemapCandidate,
    VolumetricCandidate,
    /// Reflections, occlusion and the like, worked out from the picture: where traced results can take over.
    ScreenSpaceCandidate,
}

pub type Resources = crate::world::Map<u64, ResourceDesc>;

/// What each pass seems to be. `screen` is the back buffer's size.
pub fn roles(passes: &[Pass], res: &Resources, screen: (u32, u32)) -> Vec<Option<Role>> {
    let desc = |id: &u64| res.get(id).filter(|d| d.kind != kind::BUFFER);
    // Same shape as the screen and at least this part of its width.
    let view_shaped = |d: &ResourceDesc, part: u32| {
        let shape = |w: u32, h: u32| w as f32 / h.max(1) as f32;
        d.kind != kind::TEXTURE_3D && d.width * part >= screen.0 && (shape(d.width, d.height) / shape(screen.0, screen.1) - 1.0).abs() < 0.03
    };
    let view_sized = |d: &ResourceDesc| view_shaped(d, 3); // includes what upscalers start from
    let mut out: Vec<Option<Role>> = passes
        .iter()
        .map(|p| {
            if p.compute {
                return p.writes.iter().filter_map(desc).any(|d| d.kind == kind::TEXTURE_3D).then_some(Role::VolumetricCandidate);
            }
            let depth = p.depth.as_ref().and_then(desc)?;
            (p.triangles > 0 || p.indirect > 0).then_some(if view_sized(depth) { Role::Scene } else { Role::Shadow })
        })
        .collect();
    let depths: HashSet<u64> = passes.iter().zip(&out).filter(|(_, r)| **r == Some(Role::Scene)).filter_map(|(p, _)| p.depth).collect();
    for (p, r) in passes.iter().zip(&mut out) {
        let to = if p.compute { &p.writes } else { &p.color };
        // An eighth: such passes often run at half or a quarter of the render resolution.
        if r.is_none() && p.reads.iter().any(|t| depths.contains(t)) && to.iter().filter_map(desc).any(|d| view_shaped(d, 8)) {
            *r = Some(Role::ScreenSpaceCandidate);
        }
    }
    let after_scene = out.iter().rposition(|r| *r == Some(Role::Scene)).map_or(0, |i| i + 1);
    for (p, r) in passes.iter().zip(&mut out).skip(after_scene) {
        let full_screen = !p.compute && p.depth.is_none() && p.indirect == 0 && p.max_vertices <= 6 && p.draws <= 2;
        if r.is_none() && full_screen && p.color.first().and_then(desc).is_some_and(view_sized) {
            *r = Some(Role::TonemapCandidate);
        }
    }
    out
}

fn format_name(f: u32) -> String {
    let known = [
        (2, "rgba32f"), (6, "rgb32f"), (13, "rgba16s"), (31, "rgba8s"), (30, "rgba8u"), (37, "rg16s"), (12, "rgba16u"), (10, "rgba16f"), (11, "rgba16"), (16, "rg32f"), (19, "r32g8x24"), (20, "d32fs8"), (24, "rgb10a2"), (26, "r11g11b10f"), (27, "rgba8_typeless"),
        (28, "rgba8"), (29, "rgba8_srgb"), (34, "rg16f"), (35, "rg16"), (39, "r32_typeless"), (40, "d32f"), (41, "r32f"), (42, "r32u"), (44, "r24g8"), (45, "d24s8"),
        (49, "rg8"), (54, "r16f"), (55, "d16"), (56, "r16"), (57, "r16u"), (61, "r8"), (62, "r8u"), (67, "rgb9e5"), (71, "bc1"), (72, "bc1_srgb"), (77, "bc3"),
        (78, "bc3_srgb"), (80, "bc4"), (83, "bc5"), (87, "bgra8"), (91, "bgra8_srgb"), (95, "bc6h"), (98, "bc7"), (99, "bc7_srgb"),
    ];
    known.iter().find(|k| k.0 == f).map_or_else(|| format!("fmt{f}"), |k| k.1.into())
}

pub fn describe(d: &ResourceDesc) -> String {
    if d.kind == kind::BUFFER {
        return "buffer".into();
    }
    let mut s = format!("{}x{}", d.width, d.height);
    if d.kind == kind::TEXTURE_3D {
        let _ = write!(s, "x{} 3D", d.depth_or_layers);
    } else if d.depth_or_layers > 1 {
        let _ = write!(s, " ({} layers)", d.depth_or_layers);
    }
    let _ = write!(s, " {}", format_name(d.format));
    if d.samples > 1 {
        let _ = write!(s, " msaa{}", d.samples);
    }
    s
}

/// What is known of the shaders and vertices of the game, by the CRC32 of the shader's code.
#[derive(Default)]
pub struct Notes {
    pub interface: HashMap<u32, String>,
    /// By vertex shader; one can be used with several.
    pub vertices: HashMap<u32, HashSet<String>>,
}
pub fn describe_vertices(e: &[crate::reshade::InputElement]) -> String {
    let part = |e: &crate::reshade::InputElement| {
        // SAFETY: ReShade passes a string or nothing.
        let name = if e.semantic.is_null() { String::new() } else { format!(" {}{}", unsafe { std::ffi::CStr::from_ptr(e.semantic) }.to_string_lossy(), e.semantic_index) };
        let instances = if e.per_instances > 0 { " per instance" } else { "" };
        format!("in {}{name} = buffer {} of {} bytes, +{} {}{instances}", e.location, e.buffer, e.stride, e.offset, format_name(e.format))
    };
    e.iter().map(part).collect::<Vec<_>>().join("; ")
}

pub struct Report<'a> {
    pub notes: &'a Notes,
    pub passes: &'a [Pass],
    pub resources: &'a Resources,
    pub screen: (u32, u32),
    pub head: String,
    pub camera: String,
}

impl Report<'_> {
    pub fn text(&self) -> String {
        let roles = roles(self.passes, self.resources, self.screen);
        let name = |id: &u64| self.resources.get(id).map_or("?".into(), describe);
        let list = |ids: &[u64]| ids.iter().map(name).collect::<Vec<_>>().join(", ");
        let mut s = format!("{}\nBack buffer {}x{}. VS, PS, CS: CRC32 of the shader's code.\n\n", self.head, self.screen.0, self.screen.1);

        // The scene for rays: can it be collected from the game's draws?
        let scene = || self.passes.iter().zip(&roles).filter(|(_, r)| **r == Some(Role::Scene)).map(|(p, _)| p);
        let sum = |f: fn(&Pass) -> u64| scene().map(f).sum::<u64>();
        let meshes: HashSet<_> = scene().flat_map(|p| &p.meshes).collect();
        let mut strides: HashMap<u32, usize> = HashMap::new();
        for m in &meshes {
            *strides.entry(m.stride).or_default() += 1;
        }
        let mut strides: Vec<_> = strides.into_iter().collect();
        strides.sort_by_key(|&(stride, n)| (std::cmp::Reverse(n), stride));
        let _ = writeln!(s, "SCENE GEOMETRY\n  {} draws, {} meshes, {} triangles, {} instanced draws, {} indirect draws (decided on the card)",
            sum(|p| p.draws as u64), meshes.len(), sum(|p| p.triangles), sum(|p| p.instanced as u64), sum(|p| p.indirect as u64));
        let _ = writeln!(s, "  Vertex sizes: {}\n", strides.iter().map(|(b, n)| format!("{b} bytes x{n}")).collect::<Vec<_>>().join(", "));

        for (role, title) in [(Role::TonemapCandidate, "TONEMAP CANDIDATES (full-screen, after the scene)"), (Role::VolumetricCandidate, "VOLUMETRIC CANDIDATES (compute, writes a 3D texture)"), (Role::ScreenSpaceCandidate, "SCREEN-SPACE CANDIDATES (reads the scene's depth, writes a view)")] {
            let _ = writeln!(s, "{title}");
            let mut seen = HashSet::new();
            for (i, p) in self.passes.iter().enumerate().filter(|(i, _)| roles[*i] == Some(role)) {
                let (crc, target) = if p.compute { (p.shaders.cs, list(&p.writes)) } else { (p.shaders.ps, list(&p.color)) };
                if seen.insert(crc) {
                    let _ = writeln!(s, "  {crc:08x} pass {i}, writes {target}");
                }
            }
            if seen.is_empty() {
                s.push_str("  none\n");
            }
            s.push('\n');
        }
        // How the scene's vertices become positions, and what the passes in question read.
        let mut draws: HashMap<(u32, u32), u32> = HashMap::new();
        scene().for_each(|p| *draws.entry((p.shaders.vs, p.shaders.ps)).or_default() += p.draws + p.indirect);
        let mut draws: Vec<_> = draws.into_iter().collect();
        draws.sort_by_key(|&(k, n)| (std::cmp::Reverse(n), k));
        let of_scene = draws.iter().take(24).flat_map(|&((vs, ps), n)| [(vs, format!("VS of {n} draws")), (ps, format!("PS of {n} draws"))]);
        let asked = self.passes.iter().zip(&roles).filter(|(_, r)| matches!(r, Some(Role::TonemapCandidate | Role::VolumetricCandidate | Role::ScreenSpaceCandidate)));
        let asked = asked.map(|(p, r)| (if p.compute { p.shaders.cs } else { p.shaders.ps }, format!("{:?}", r.unwrap())));
        // Compute passes that no rule has placed can still be the game's lighting.
        let other = self.passes.iter().zip(&roles).filter(|(p, r)| p.compute && r.is_none()).map(|(p, _)| (p.shaders.cs, "other compute".into()));
        let _ = writeln!(s, "SHADERS (what they take in and give out)");
        let mut seen = HashSet::new();
        for (crc, what) in of_scene.chain(asked).chain(other) {
            if crc == 0 || !seen.insert(crc) {
                continue;
            }
            let _ = writeln!(s, "  {crc:08x} {what}");
            let mut vertices: Vec<_> = self.notes.vertices.get(&crc).into_iter().flatten().collect();
            vertices.sort();
            vertices.iter().take(4).for_each(|v| s.push_str(&format!("    vertices: {v}\n")));
            match self.notes.interface.get(&crc) {
                Some(t) if !t.is_empty() => t.lines().for_each(|l| s.push_str(&format!("    {l}\n"))),
                _ => s.push_str("    not readable\n"),
            }
        }
        s.push('\n');

        let _ = writeln!(s, "WHAT DRAWS READ (up to three draws of each pair of shaders)");
        let aspect = self.screen.0 as f32 / self.screen.1.max(1) as f32;
        let mut shown: HashMap<Shaders, u32> = HashMap::new();
        for (i, (p, role)) in self.passes.iter().zip(&roles).enumerate() {
            for sample in &p.samples {
                let n = shown.entry(p.shaders).or_default();
                *n += 1;
                if *n <= 3 {
                    let _ = writeln!(s, "  pass {i} {}, VS {:08x} PS {:08x} CS {:08x}", role.map_or("-".into(), |r| format!("{r:?}")), p.shaders.vs, p.shaders.ps, p.shaders.cs);
                    s.push_str(&inputs::describe(sample, aspect, |id| name(&id)));
                }
            }
        }
        s.push('\n');
        let _ = writeln!(s, "CAMERA\n{}\nPASSES", if self.camera.is_empty() { "  not looked for\n" } else { &self.camera });
        let mut list_before = None;
        for (i, (p, role)) in self.passes.iter().zip(&roles).enumerate() {
            if list_before.replace(p.list) != Some(p.list) {
                let _ = writeln!(s, "  -- command list {}", p.list);
            }
            let _ = write!(s, "{i:4} ");
            if p.compute {
                let _ = write!(s, "compute CS {:08x} | {}x{}x{} groups", p.shaders.cs, p.groups[0], p.groups[1], p.groups[2]);
            } else {
                let _ = write!(s, "draw VS {:08x} PS {:08x} | to {} | depth {} | {} draws, {} triangles", p.shaders.vs, p.shaders.ps,
                    if p.color.is_empty() { "-".into() } else { list(&p.color) }, p.depth.as_ref().map_or("-".into(), name), p.draws, p.triangles);
            }
            if p.indirect > 0 {
                let _ = write!(s, ", {} indirect", p.indirect);
            }
            for (what, ids) in [("made readable", &p.reads), ("made writable", &p.writes)] {
                if !ids.is_empty() {
                    let _ = write!(s, " | {what}: {}", list(ids));
                }
            }
            let _ = writeln!(s, "{}", role.map_or(String::new(), |r| format!("   <-- {r:?}")));
        }
        s
    }
}

pub fn crc32(data: &[u8]) -> u32 {
    static TABLE: [u32; 256] = {
        let mut t = [0u32; 256];
        let mut i = 0;
        while i < 256 {
            let (mut c, mut k) = (i as u32, 0);
            while k < 8 {
                c = if c & 1 != 0 { 0xEDB8_8320 ^ (c >> 1) } else { c >> 1 };
                k += 1;
            }
            t[i] = c;
            i += 1;
        }
        t
    };
    !data.iter().fold(!0u32, |c, b| TABLE[((c ^ *b as u32) & 0xFF) as usize] ^ (c >> 8))
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::reshade::usage;

    #[test]
    fn crc_is_the_usual_one() {
        assert_eq!(crc32(b"123456789"), 0xCBF4_3926);
    }
    #[test]
    fn roles_do_not_depend_on_formats() {
        for color_format in [26, 10, 28] {
            let tex = |k, w, h, d| ResourceDesc::texture(k, w, h, d, color_format, usage::RENDER_TARGET);
            let res = Resources::from_iter([(1, tex(3, 2560, 1080, 1)), (2, tex(3, 2560, 1080, 1)), (3, tex(3, 4096, 4096, 1)), (4, tex(4, 160, 68, 128)), (5, tex(3, 5120, 2160, 1)), (6, tex(3, 1280, 540, 1))]);
            let passes = [
                Pass { depth: Some(3), draws: 9, triangles: 900, ..Default::default() },
                Pass { color: vec![1], depth: Some(2), draws: 50, triangles: 9000, ..Default::default() },
                Pass { compute: true, writes: vec![4], ..Default::default() },
                Pass { compute: true, reads: vec![2], writes: vec![6], ..Default::default() },
                Pass { compute: true, writes: vec![1], ..Default::default() },
                Pass { color: vec![5], draws: 1, max_vertices: 3, triangles: 1, ..Default::default() },
                Pass { color: vec![5], draws: 40, max_vertices: 6, triangles: 80, ..Default::default() }, // the HUD
            ];
            use Role::*;
            assert_eq!(roles(&passes, &res, (5120, 2160)), [Some(Shadow), Some(Scene), Some(VolumetricCandidate), Some(ScreenSpaceCandidate), None, Some(TonemapCandidate), None]);
        }
    }
}
