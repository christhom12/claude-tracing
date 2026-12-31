//! What a draw reads: its constants with the matrices in them, its textures, its push constants. For the frame capture,
//! since that is where a game's object positions, camera and materials are to be found.
//!
//! Games fill their descriptor tables long before they draw with them, so the tables are followed from the start.
use crate::camera;
use crate::reshade::{BufferRange, SamplerAndView, TableCopy, TableUpdate, descriptor};
use crate::world::Map;
use std::fmt::Write;
use std::sync::Mutex;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Bound {
    View(u64),
    /// Buffer, offset, size, and whether the draw adds an offset of its own.
    Buffer(u64, u64, u64, bool),
}
/// Where a descriptor lies. Vulkan: the set, then binding and place in its array. Direct3D 12: the heap and the place in it.
pub type Place = (u64, u32);
pub fn vulkan_place(table: u64, binding: u32, array: u32) -> Option<Place> {
    (binding < 1 << 12 && array < MOST_ARRAY).then_some((table, binding << 8 | array))
}
/// Of long arrays (all textures of a game in one) only this many are followed.
const MOST_ARRAY: u32 = 64;

const SHARDS: usize = 64;
const MOST: usize = 30_000;
/// Many threads write here, so it is split into parts with a lock each.
pub struct Tables([Mutex<Map<Place, Bound>>; SHARDS]);
impl Default for Tables {
    fn default() -> Self {
        Self(std::array::from_fn(|_| Default::default()))
    }
}
impl Tables {
    fn shard(&self, p: Place) -> std::sync::MutexGuard<'_, Map<Place, Bound>> {
        let h = (p.0 ^ (p.1 >> 8) as u64).wrapping_mul(0x9E37_79B9_7F4A_7C15) >> 58;
        self.0[h as usize].lock().unwrap_or_else(|e| e.into_inner())
    }
    pub fn put(&self, p: Place, b: Bound) {
        let mut s = self.shard(p);
        if s.len() > MOST {
            s.clear(); // tables of pools that are gone are never reported: start over
        }
        s.insert(p, b);
    }
    pub fn get(&self, p: Place) -> Option<Bound> {
        self.shard(p).get(&p).copied()
    }
    pub fn clear(&self) {
        self.0.iter().for_each(|s| s.lock().unwrap_or_else(|e| e.into_inner()).clear());
    }
    /// `place` says where a table's binding lies; None for what isn't followed.
    ///
    /// # Safety
    /// As ReShade passes them: `u.descriptors` points to `u.count` of the kind that `u.kind` names.
    pub unsafe fn update(&self, u: &TableUpdate, place: impl Fn(u64, u32, u32) -> Option<Place>) {
        for i in 0..u.count.min(MOST_ARRAY) {
            if let (Some(b), Some(p)) = (unsafe { read(u, i) }, place(u.table, u.binding, u.array_offset + i)) {
                self.put(p, b);
            }
        }
    }
    pub fn copy(&self, c: &TableCopy, place: impl Fn(u64, u32, u32) -> Option<Place>) {
        for i in 0..c.count.min(MOST_ARRAY) {
            let from = place(c.source, c.source_binding, c.source_array + i).and_then(|p| self.get(p));
            if let (Some(b), Some(p)) = (from, place(c.dest, c.dest_binding, c.dest_array + i)) {
                self.put(p, b);
            }
        }
    }
    /// All that lies in a bound table, as (binding, place in its array, what).
    pub fn all_vulkan(&self, table: u64) -> Vec<(u32, u32, Bound)> {
        // Up to the first binding numbers any game uses; one lock for all, since they share a shard per binding.
        (0..64).flat_map(|b| (0..4).filter_map(move |a| Some((b, a, self.get(vulkan_place(table, b, a)?)?)))).collect()
    }
    pub fn all_heap(&self, heap: u64, first: u32) -> Vec<(u32, u32, Bound)> {
        (0..32).map_while(|i| self.get((heap, first + i)).map(|b| (i, 0, b))).collect()
    }
}
/// # Safety
/// As for `update`.
pub unsafe fn read(u: &TableUpdate, i: u32) -> Option<Bound> {
    if u.descriptors.is_null() {
        return None;
    }
    // SAFETY: the kind says what the array holds.
    unsafe {
        let i = i as usize;
        Some(match u.kind {
            descriptor::SAMPLER_AND_VIEW => Bound::View((*u.descriptors.cast::<SamplerAndView>().add(i)).view),
            2..=5 => Bound::View(*u.descriptors.cast::<u64>().add(i)),
            6..=9 => {
                let r = &*u.descriptors.cast::<BufferRange>().add(i);
                Bound::Buffer(r.buffer, r.offset, r.size, u.kind >= 8)
            }
            _ => return None,
        })
    }
}

/// One thing a sampled draw read.
#[derive(Clone, Debug, PartialEq)]
pub enum Read {
    /// Of a texture or another view: the resource.
    Resource(u64),
    /// Its first bytes as they were at the draw; empty when the processor can't see them.
    /// `own`: the bound set and the place in its row of offsets that the draw's own offset came from.
    Constants { buffer: u64, offset: u64, size: u64, bytes: Vec<u8>, own: Option<(u32, u32)> },
}
#[derive(Clone, Debug, Default, PartialEq)]
pub struct Sample {
    /// Set, binding, place in its array.
    pub reads: Vec<([u32; 3], Read)>,
    pub push: Vec<u8>,
}
/// How much of each constant buffer is kept.
pub const KEPT: usize = 1024;

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Matrix {
    /// Where an object stands, and how it is written: three rows with the position at their ends, or four rows with the
    /// position in the last.
    Object { at: [f32; 3], scale: f32, rows: u8 },
    /// Straight from the world to the screen.
    Camera { eye: [f32; 3], forward: [f32; 3], vertical_fov: f32, columns: bool, lens: Lens },
    Projection { vertical_fov: f32, columns: bool },
}
/// The rest of a camera: how `render::View` has it, except that which way is up in the picture isn't known from it.
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Lens {
    pub right: [f32; 3],
    pub up: [f32; 3],
    /// depth = a + b / z
    pub depth: [f32; 2],
}
type V3 = [f32; 3];
fn dot(a: V3, b: V3) -> f32 {
    a[0] * b[0] + a[1] * b[1] + a[2] * b[2]
}
fn cross(a: V3, b: V3) -> V3 {
    [a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]]
}

/// Three directions at right angles, of about the same length each.
fn turned(r: [V3; 3]) -> Option<f32> {
    let l = r.map(|v| dot(v, v).sqrt());
    let ok = l.iter().all(|l| (0.01..100.0).contains(l)) && (0..3).all(|i| dot(r[i], r[(i + 1) % 3]).abs() < 0.002 * l[i] * l[(i + 1) % 3]);
    ok.then(|| (l[0] * l[1] * l[2]).cbrt())
}
/// `m` with the clip position as its columns: clip = [p, 1] * m.
fn camera_of(m: &[f32; 16], aspect: f32) -> Option<Matrix> {
    let col = |c: usize| [m[c], m[4 + c], m[8 + c]];
    let (x, y, z, w) = (col(0), col(1), col(2), col(3));
    let (lx, ly) = (dot(x, x).sqrt(), dot(y, y).sqrt());
    let unit = (dot(w, w) - 1.0).abs() < 1e-3;
    // The jitter tilts x and y a little.
    if !unit || !(0.05..20.0).contains(&lx) || (ly / lx / aspect - 1.0).abs() > 0.02 || dot(x, w).abs() > 0.02 * lx || dot(y, w).abs() > 0.02 * ly || dot(x, y).abs() > 0.01 * lx * ly {
        return None;
    }
    let zw = cross(z, w);
    if dot(zw, zw) > 1e-4 {
        return None;
    }
    // The eye is where x, y and w are all zero (Cramer's rule).
    let t = [-m[12], -m[13], -m[15]];
    let (yw, wx, xy) = (cross(y, w), cross(w, x), cross(x, y));
    let det = dot(x, yw);
    let eye: V3 = std::array::from_fn(|i| (t[0] * yw[i] + t[1] * wx[i] + t[2] * xy[i]) / det);
    // Without the jitter's tilt, and as long as the picture is wide at a distance of 1.
    let axis = |v: V3| {
        let along = dot(v, w);
        let v: V3 = std::array::from_fn(|i| v[i] - along * w[i]);
        v.map(|x| x / dot(v, v))
    };
    let a = dot(z, w);
    let lens = Lens { right: axis(x), up: axis(y), depth: [a, m[14] - a * m[15]] };
    Some(Matrix::Camera { eye, forward: w, vertical_fov: 2.0 * (1.0 / ly).atan().to_degrees(), columns: false, lens })
}
/// An object's place, as three rows with the position at their ends, if that is what `v` holds.
pub fn object(v: &[f32], rows: u8) -> Option<[[f32; 4]; 3]> {
    let m: [[f32; 4]; 3] = std::array::from_fn(|r| std::array::from_fn(|c| if rows == 4 { v[c * 4 + r] } else { v[r * 4 + c] }));
    let ok = m.iter().flatten().all(|x| x.is_finite() && x.abs() < 1e7);
    // Lengths belong to the columns here: that is how much each side of the object is stretched.
    let col = |c: usize| [m[0][c], m[1][c], m[2][c]];
    (ok && stretched([col(0), col(1), col(2)])).then_some(m)
}
/// At right angles, however long each is: objects can be stretched.
fn stretched(r: [V3; 3]) -> bool {
    let l = r.map(|v| dot(v, v).sqrt());
    l.iter().all(|l| (0.001..1000.0).contains(l)) && (0..3).all(|i| dot(r[i], r[(i + 1) % 3]).abs() < 0.01 * l[i] * l[(i + 1) % 3])
}
/// The camera, if that is what `v` holds.
pub fn camera(v: &[f32], columns: bool, aspect: f32) -> Option<Matrix> {
    let m: [f32; 16] = v.get(..16)?.try_into().ok()?;
    camera_of(&if columns { std::array::from_fn(|i| m[i % 4 * 4 + i / 4]) } else { m }, aspect)
}
/// The line along which a parallel camera looks, without telling which end is which: the sun's or the moon's, if a shadow
/// map is drawn with it. None for a camera with perspective, and for an object's place.
pub fn parallel(v: &[f32], columns: bool) -> Option<[f32; 3]> {
    let m: [f32; 16] = v.get(..16)?.try_into().ok()?;
    let m = if columns { m } else { std::array::from_fn(|i| m[i % 4 * 4 + i / 4]) };
    let r: [V3; 3] = std::array::from_fn(|i| [m[i * 4], m[i * 4 + 1], m[i * 4 + 2]]);
    let l = r.map(|v| dot(v, v).sqrt());
    let ends = (0..3).all(|i| m[12 + i].abs() < 1e-6) && (m[15] - 1.0).abs() < 1e-4;
    // A shadow map covers metres to kilometres with -1 to 1: its numbers are small, and its two sides alike.
    let map = l[0] < 0.7 && l[1] < 0.7 && l[0].max(l[1]) < 8.0 * l[0].min(l[1]) && l[2] > 1e-7 && l[2] < 0.7 && l[0].min(l[1]) > 1e-5;
    let square = (0..3).all(|i| dot(r[i], r[(i + 1) % 3]).abs() < 0.01 * l[i] * l[(i + 1) % 3]);
    (m.iter().all(|x| x.is_finite()) && ends && map && square).then(|| r[2].map(|x| x / l[2]))
}
/// Every matrix that can be told for certain, with its offset. `aspect`: of the screen.
pub fn matrices(bytes: &[u8], aspect: f32) -> Vec<(usize, Matrix)> {
    let v: Vec<f32> = bytes.chunks_exact(4).map(|b| f32::from_le_bytes(b.try_into().unwrap())).collect();
    let (mut out, mut i) = (vec![], 0);
    while i + 12 <= v.len() {
        let found = matrix(&v[i..], aspect);
        if let Some((m, n)) = found {
            out.push((i * 4, m));
            i += n;
        } else {
            i += 4;
        }
    }
    out
}
fn matrix(v: &[f32], aspect: f32) -> Option<(Matrix, usize)> {
    if !v[..12].iter().all(|x| x.is_finite() && x.abs() < 1e7) {
        return None;
    }
    let row = |r: usize| [v[r * 4], v[r * 4 + 1], v[r * 4 + 2]];
    let ends = [v[3], v[7], v[11]];
    if let Some(m) = v.get(..16).map(|s| <[f32; 16]>::try_from(s).unwrap()) {
        let turned_over = std::array::from_fn(|i| m[i % 4 * 4 + i / 4]);
        if let Some(p) = camera::test(&m, aspect) {
            return Some((Matrix::Projection { vertical_fov: p.vertical_fov(), columns: p.transposed }, 16));
        }
        if let Some(c) = camera_of(&m, aspect) {
            return Some((c, 16));
        }
        if let Some(Matrix::Camera { eye, forward, vertical_fov, lens, .. }) = camera_of(&turned_over, aspect) {
            return Some((Matrix::Camera { eye, forward, vertical_fov, columns: true, lens }, 16));
        }
        if ends == [0.0; 3] && m[15] == 1.0 {
            return turned([row(0), row(1), row(2)]).map(|scale| (Matrix::Object { at: [m[12], m[13], m[14]], scale, rows: 4 }, 16));
        }
    }
    // Written the other way, the lengths belong to the columns.
    let col = |c: usize| [v[c], v[4 + c], v[8 + c]];
    let whole = v.len() >= 16 && v[12..16] == [0.0, 0.0, 0.0, 1.0];
    let scale = turned([col(0), col(1), col(2)])?;
    // Plain unit matrices are everywhere, and say nothing by themselves; with a position they do.
    Some((Matrix::Object { at: ends, scale, rows: 3 }, if whole { 16 } else { 12 }))
}

pub fn describe(s: &Sample, aspect: f32, resource: impl Fn(u64) -> String) -> String {
    let mut out = String::new();
    let place = |[set, binding, array]: [u32; 3]| if array > 0 { format!("set {set} binding {binding}[{array}]") } else { format!("set {set} binding {binding}") };
    let list = |bytes: &[u8], out: &mut String| {
        for (at, m) in matrices(bytes, aspect).into_iter().take(12) {
            let _ = match m {
                Matrix::Object { at: p, scale, rows } => writeln!(out, "        +{at}: OBJECT at {:.3} {:.3} {:.3}, scale {scale:.3}, {rows} rows", p[0], p[1], p[2]),
                Matrix::Camera { eye, forward, vertical_fov, columns, .. } => writeln!(out, "        +{at}: CAMERA at {:.3} {:.3} {:.3}, looks along {:.3} {:.3} {:.3}, vertical view {vertical_fov:.1}, {}",
                    eye[0], eye[1], eye[2], forward[0], forward[1], forward[2], if columns { "column vectors" } else { "row vectors" }),
                Matrix::Projection { vertical_fov, columns } => writeln!(out, "        +{at}: PROJECTION, vertical view {vertical_fov:.1}, {}", if columns { "column vectors" } else { "row vectors" }),
            };
        }
    };
    if !s.push.is_empty() {
        let _ = writeln!(out, "      push constants, {} bytes: {}", s.push.len(), numbers(&s.push));
        list(&s.push, &mut out);
    }
    for (at, r) in &s.reads {
        match r {
            Read::Resource(id) => drop(writeln!(out, "      {}: {}", place(*at), resource(*id))),
            Read::Constants { buffer, offset, size, bytes, .. } => {
                let size = if *size == u64::MAX { "the rest".into() } else { format!("{size} bytes") };
                let _ = writeln!(out, "      {}: buffer {buffer:x} +{offset}, {size}{}", place(*at), if bytes.is_empty() { ", only on the card" } else { "" });
                list(bytes, &mut out);
            }
        }
    }
    out
}
/// The first numbers, each as what it more likely is.
fn numbers(bytes: &[u8]) -> String {
    let one = |b: &[u8]| {
        let u = u32::from_le_bytes(b.try_into().unwrap());
        let f = f32::from_bits(u);
        if u != 0 && (1e-6..1e7).contains(&f.abs()) { format!("{f:.4}") } else { u.to_string() }
    };
    bytes.chunks_exact(4).take(32).map(one).collect::<Vec<_>>().join(" ")
}

#[cfg(test)]
mod tests {
    use super::*;
    use glam::{Mat4, Vec3, vec3};
    const ASPECT: f32 = 5120.0 / 2160.0;

    fn bytes(m: &[f32]) -> Vec<u8> {
        m.iter().flat_map(|v| v.to_le_bytes()).collect()
    }
    fn near(a: [f32; 3], b: Vec3) -> bool {
        (Vec3::from(a) - b).length() < 0.02
    }

    #[test]
    fn the_sun_is_read_from_its_shadow_camera() {
        let to_sun = vec3(0.5, 0.7, -0.3).normalize();
        let view = Mat4::look_at_rh(vec3(900.0, 50.0, 20.0) + to_sun * 300.0, vec3(900.0, 50.0, 20.0), Vec3::Y);
        for size in [8.0, 60.0, 2000.0] {
            let whole = Mat4::orthographic_rh(-size, size, -size, size, 0.0, 800.0) * view;
            for (m, columns) in [(whole.transpose(), true), (whole, false)] {
                let line = parallel(&m.to_cols_array(), columns).unwrap();
                assert!((Vec3::from(line).dot(to_sun).abs() - 1.0).abs() < 1e-4, "{line:?}");
                assert_eq!(parallel(&m.to_cols_array(), !columns), None);
            }
        }
        // The player's camera, a view alone, an object, and nothing.
        let player = Mat4::perspective_infinite_reverse_rh(1.0, ASPECT, 0.1) * view;
        for m in [player, view, Mat4::from_scale(Vec3::splat(2.0)), Mat4::ZERO, Mat4::NAN] {
            assert_eq!(parallel(&m.transpose().to_cols_array(), true), None);
        }
    }
    #[test]
    fn matrices_are_told_apart_and_read() {
        let (at, eye) = (vec3(12.5, 3.0, -40.0), vec3(100.0, 25.0, -300.0));
        let object = Mat4::from_scale_rotation_translation(Vec3::splat(2.0), glam::Quat::from_rotation_y(0.7), at);
        let view = Mat4::look_at_lh(eye, eye + vec3(0.6, -0.2, 0.5), Vec3::Y);
        let projection = Mat4::perspective_infinite_reverse_lh(50f32.to_radians(), ASPECT, 0.1);
        let whole = projection * view;
        // glam keeps columns together: as an array that is the row-vector form, and turned over the column-vector form.
        let mut data = vec![0.0f32; 8];
        for m in [object, object.transpose(), whole, whole.transpose(), projection] {
            data.extend(m.to_cols_array());
        }
        let found = matrices(&bytes(&data), ASPECT);
        assert_eq!(found.iter().map(|f| f.0).collect::<Vec<_>>(), [32, 96, 160, 224, 288], "{found:?}");
        let Matrix::Object { at: a, scale, rows: 4 } = found[0].1 else { panic!("{found:?}") };
        assert!(near(a, at) && (scale - 2.0).abs() < 1e-3);
        let Matrix::Object { at: a, rows: 3, .. } = found[1].1 else { panic!("{found:?}") };
        assert!(near(a, at));
        for (i, turned) in [(2, false), (3, true)] {
            let Matrix::Camera { eye: e, forward, vertical_fov, columns, lens } = found[i].1 else { panic!("{found:?}") };
            assert!(near(e, eye) && near(forward, vec3(0.6, -0.2, 0.5).normalize()) && (vertical_fov - 50.0).abs() < 0.01 && columns == turned, "{found:?}");
            // A point seen at the picture's upper right corner, 7 away.
            let p = Vec3::from(e) + 7.0 * (Vec3::from(forward) + Vec3::from(lens.right) + Vec3::from(lens.up));
            let c = whole * p.extend(1.0);
            assert!((c.x / c.w - 1.0).abs() < 1e-3 && (c.y / c.w - 1.0).abs() < 1e-3 && (c.z / c.w - (lens.depth[0] + lens.depth[1] / 7.0)).abs() < 1e-4, "{c}");
        }
        assert!(matches!(found[4].1, Matrix::Projection { .. }));
    }
    #[test]
    fn noise_and_colours_are_not_matrices() {
        let mut seed = 7u32;
        let mut random = || {
            seed = seed.wrapping_mul(747796405).wrapping_add(2891336453);
            (seed >> 8) as f32 / 16777216.0 * 2.0 - 1.0
        };
        let noise: Vec<f32> = (0..40_000).map(|_| random()).collect();
        assert_eq!(matrices(&bytes(&noise), ASPECT).len(), 0);
        assert_eq!(matrices(&bytes(&[0.0; 64]), ASPECT).len(), 0);
        assert_eq!(matrices(&bytes(&[1.0; 64]), ASPECT).len(), 0);
        assert_eq!(matrices(&bytes(&[f32::NAN; 64]), ASPECT).len(), 0);
        assert_eq!(matrices(&[1, 2, 3], ASPECT).len(), 0);
    }
    #[test]
    fn tables_are_followed_through_updates_and_copies() {
        let t = Tables::default();
        let ranges = [BufferRange { buffer: 5, offset: 256, size: 64 }, BufferRange { buffer: 6, offset: 0, size: 128 }];
        let views = [70u64, 71, 72];
        let place = |a, b, c| vulkan_place(a, b, c);
        unsafe {
            t.update(&TableUpdate { table: 1, binding: 0, array_offset: 0, count: 2, kind: 8, descriptors: ranges.as_ptr().cast() }, place);
            t.update(&TableUpdate { table: 1, binding: 3, array_offset: 1, count: 3, kind: 2, descriptors: views.as_ptr().cast() }, place);
            t.update(&TableUpdate { table: 1, binding: 4, array_offset: 0, count: 1, kind: 2, descriptors: std::ptr::null() }, place);
        }
        t.copy(&TableCopy { source: 1, source_binding: 3, source_array: 2, dest: 2, dest_binding: 9, dest_array: 0, count: 2 }, place);
        assert_eq!(t.all_vulkan(1), [(0, 0, Bound::Buffer(5, 256, 64, true)), (0, 1, Bound::Buffer(6, 0, 128, true)), (3, 1, Bound::View(70)), (3, 2, Bound::View(71)), (3, 3, Bound::View(72))]);
        assert_eq!(t.all_vulkan(2), [(9, 0, Bound::View(71)), (9, 1, Bound::View(72))]);
        // Direct3D 12: one heap, tables are places in it.
        let heap = |table: u64, b: u32, a: u32| Some((99, table as u32 + b + a));
        unsafe { t.update(&TableUpdate { table: 1000, binding: 0, array_offset: 0, count: 3, kind: 2, descriptors: views.as_ptr().cast() }, heap) };
        assert_eq!(t.all_heap(99, 1001), [(0, 0, Bound::View(71)), (1, 0, Bound::View(72))]);
    }
}
