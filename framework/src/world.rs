//! The world for rays: every mesh the game draws and every place it stands, also when it is out of view.
//!
//! The game only draws what the camera, the sun's shadow map or a probe sees. Rays go everywhere, so what was seen stays
//! until there is a reason to think it is gone. This file decides that, what is built next, and what is given up when
//! video memory runs short. It holds no graphics objects, so it can be tested without a game.
use crate::capture::MeshKey;
use std::collections::HashMap;
use std::hash::{BuildHasherDefault, Hasher};

/// The standard hash resists attackers, which costs more than everything else here. These keys are the game's own.
#[derive(Default)]
pub struct Quick(u64);
impl Quick {
    fn mix(&mut self, v: u64) {
        self.0 = (self.0.rotate_left(5) ^ v).wrapping_mul(0x517c_c1b7_2722_0a95);
    }
}
impl Hasher for Quick {
    fn finish(&self) -> u64 {
        self.0 ^ self.0 >> 32
    }
    fn write(&mut self, bytes: &[u8]) {
        for c in bytes.chunks(8) {
            let mut b = [0; 8];
            b[..c.len()].copy_from_slice(c);
            self.mix(u64::from_le_bytes(b));
        }
    }
    fn write_u32(&mut self, v: u32) {
        self.mix(v as u64);
    }
    fn write_i32(&mut self, v: i32) {
        self.mix(v as u32 as u64);
    }
    fn write_u64(&mut self, v: u64) {
        self.mix(v);
    }
}
/// For keys that are the game's own handles.
pub type Map<K, V> = HashMap<K, V, BuildHasherDefault<Quick>>;

pub type Matrix = [[f32; 4]; 3];

#[derive(Clone, Copy, Debug)]
pub struct Draw {
    pub mesh: MeshKey,
    pub triangles: u32,
    /// Size of the add-on's own copy with its acceleration structure.
    pub bytes: u64,
    /// Radius around the mesh's origin, before `place`.
    pub radius: f32,
    pub place: Matrix,
    /// Posed each frame: people, horses, animals. Rebuilt every frame, and never kept in a pose that is over.
    pub posed: bool,
}

/// Draws that can't become geometry for rays. Counted, so that a gap in the world is seen and not guessed.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash)]
pub enum Gap {
    DecidedOnCard,
    NoTransform,
    UnknownVertices,
    /// Many at once, each at a place that the shader looks up itself: grass, stones.
    Instanced,
    /// Bent by bones: people, horses, animals.
    Posed,
}
impl Gap {
    pub fn text(self) -> &'static str {
        match self {
            Self::DecidedOnCard => "decided on the card",
            Self::NoTransform => "place not found",
            Self::UnknownVertices => "vertices not understood",
            Self::Instanced => "many at once",
            Self::Posed => "moved by bones",
        }
    }
}

#[derive(Clone, Copy, Debug)]
pub struct Camera {
    pub eye: [f32; 3],
    pub forward: [f32; 3],
    /// Cosine of the angle from the middle of the view to its corner.
    pub corner: f32,
}
impl Camera {
    fn distance(&self, p: [f32; 3]) -> f32 {
        length(sub(p, self.eye))
    }
    /// Is all of it well inside the view? Judged by a cone, so a little is missed near the edges, which errs towards keeping.
    fn sees(&self, p: [f32; 3], radius: f32) -> bool {
        let to = sub(p, self.eye);
        let d = length(to);
        d > radius * 2.0 && {
            let c = (0..3).map(|i| to[i] * self.forward[i]).sum::<f32>() / d;
            // The view's inner cone: about the cosine of half the corner's angle.
            c > ((1.0 + self.corner) * 0.5).sqrt() + radius / d
        }
    }
}
fn sub(a: [f32; 3], b: [f32; 3]) -> [f32; 3] {
    std::array::from_fn(|i| a[i] - b[i])
}
fn length(v: [f32; 3]) -> f32 {
    v.iter().map(|x| x * x).sum::<f32>().sqrt()
}
fn position(m: &Matrix) -> [f32; 3] {
    std::array::from_fn(|i| m[i][3])
}
fn stretch(m: &Matrix) -> f32 {
    (0..3).map(|c| length([m[0][c], m[1][c], m[2][c]])).fold(0.0, f32::max)
}

struct Mesh {
    triangles: u32,
    bytes: u64,
    built: bool,
}
#[derive(Clone, Debug)]
pub struct Thing {
    pub mesh: MeshKey,
    pub place: Matrix,
    /// Where it was a frame ago, for motion.
    pub before: Matrix,
    pub posed: bool,
    radius: f32,
    seen: u64,
}

pub struct Limits {
    /// Triangles built per frame.
    pub build: u32,
    /// Frames that a thing in plain view may go undrawn: something may stand in front of it.
    pub patience: u64,
    /// Frames that a thing out of view is kept.
    pub memory: u64,
    pub distance: f32,
}
impl Default for Limits {
    fn default() -> Self {
        Self { build: 500_000, patience: 120, memory: 60 * 120, distance: 2000.0 }
    }
}

#[derive(Default)]
pub struct World {
    frame: u64,
    meshes: Map<MeshKey, Mesh>,
    things: Vec<Thing>,
    drawn: Vec<Draw>,
    gaps: HashMap<Gap, u32>,
}

/// What to do on the card this frame.
#[derive(Default, Debug)]
pub struct Work {
    pub build: Vec<MeshKey>,
    pub free: Vec<MeshKey>,
    pub gaps: Vec<(Gap, u32)>,
}

impl World {
    pub fn draw(&mut self, d: Draw) {
        self.drawn.push(d);
    }
    pub fn gap(&mut self, g: Gap) {
        *self.gaps.entry(g).or_default() += 1;
    }
    /// The things that stand in the world and whose meshes are ready.
    pub fn things(&self) -> impl Iterator<Item = &Thing> {
        self.things.iter().filter(|t| self.meshes.get(&t.mesh).is_some_and(|m| m.built))
    }
    /// The game has destroyed a buffer: what was made from it is gone from the game, and its name can come back for
    /// something else. Returns the meshes to free.
    pub fn buffer_goes(&mut self, buffer: u64) -> Vec<MeshKey> {
        let of = |k: &MeshKey| k.index_buffer == buffer || k.vertex_buffer == buffer;
        let gone: Vec<_> = self.meshes.keys().filter(|k| of(k)).copied().collect();
        if !gone.is_empty() {
            self.meshes.retain(|k, _| !of(k));
            self.things.retain(|t| !of(&t.mesh));
        }
        gone
    }
    pub fn bytes(&self) -> u64 {
        self.meshes.values().filter(|m| m.built).map(|m| m.bytes).sum()
    }

    /// `give_up`: bytes to free, from budget.rs.
    pub fn end_frame(&mut self, camera: &Camera, limits: &Limits, give_up: u64) -> Work {
        self.frame += 1;
        let now = self.frame;
        self.place(now);
        self.forget(camera, limits, now);
        let mut work = Work { gaps: self.gaps.drain().collect(), ..Default::default() };
        work.gaps.sort_by_key(|g| std::cmp::Reverse(g.1));

        // How much each mesh matters: how large the nearest place looks. Out of view counts half.
        let mut worth: Map<MeshKey, f32> = Map::default();
        for t in &self.things {
            let p = position(&t.place);
            let looks = t.radius / camera.distance(p).max(1.0) * if t.seen == now { 1.0 } else { 0.5 };
            let w = worth.entry(t.mesh).or_default();
            *w = w.max(looks);
        }
        let gone: Vec<_> = self.meshes.keys().filter(|k| !worth.contains_key(k)).copied().collect();
        let mut freed = 0;
        for k in gone {
            let m = self.meshes.remove(&k).unwrap();
            if m.built {
                freed += m.bytes;
                work.free.push(k);
            }
        }
        let mut order: Vec<_> = worth.into_iter().collect();
        order.sort_by(|a, b| b.1.total_cmp(&a.1));
        for (k, _) in order.iter().rev() {
            if freed >= give_up {
                break;
            }
            let m = self.meshes.get_mut(k).unwrap();
            if std::mem::take(&mut m.built) {
                freed += m.bytes;
                work.free.push(*k);
            }
        }
        if give_up == 0 {
            let mut left = limits.build;
            for (k, _) in &order {
                let m = self.meshes.get_mut(k).unwrap();
                // One that is too large for any frame still gets its turn, alone.
                if !m.built && (m.triangles <= left || left == limits.build) {
                    left = left.saturating_sub(m.triangles);
                    m.built = true;
                    work.build.push(*k);
                }
            }
        }
        work
    }

    /// Matches this frame's draws with what stands in the world.
    fn place(&mut self, now: u64) {
        /// The furthest a thing moves in a frame, and the size of the grid that finds it again.
        const STEP: f32 = 5.0;
        let cell = |p: [f32; 3]| p.map(|v| (v / STEP).floor() as i32);
        let bits = |m: &Matrix| m.map(|r| r.map(f32::to_bits));
        let mut exact: Map<(MeshKey, [[u32; 4]; 3]), usize> = Map::default();
        exact.reserve(self.things.len());
        exact.extend(self.things.iter().enumerate().map(|(i, t)| ((t.mesh, bits(&t.place)), i)));

        // Most things stand still, and are found at once.
        let mut rest: Vec<Draw> = vec![];
        for d in std::mem::take(&mut self.drawn) {
            match exact.get(&(d.mesh, bits(&d.place))) {
                Some(&i) => {
                    let t = &mut self.things[i];
                    (t.before, t.seen) = (t.place, now);
                }
                None => rest.push(d),
            }
        }
        if rest.is_empty() {
            return;
        }
        // The others may have moved: what stood within a step, and isn't drawn there any more.
        let mut missing: Map<(MeshKey, [i32; 3]), Vec<usize>> = Map::default();
        for (i, t) in self.things.iter().enumerate().filter(|(_, t)| t.seen < now) {
            missing.entry((t.mesh, cell(position(&t.place)))).or_default().push(i);
        }
        let mut new_places: Map<[i32; 3], Vec<[f32; 3]>> = Map::default();
        for d in rest {
            // Drawn again in another pass (depth, colour, shadow): already placed.
            if exact.contains_key(&(d.mesh, bits(&d.place))) {
                continue;
            }
            self.meshes.entry(d.mesh).or_insert(Mesh { triangles: d.triangles, bytes: d.bytes, built: false });
            let p = position(&d.place);
            let c = cell(p);
            let near = (0..27).filter_map(|n| missing.get(&(d.mesh, [c[0] + n % 3 - 1, c[1] + n / 3 % 3 - 1, c[2] + n / 9 - 1]))).flatten().copied();
            let found = near
                .filter(|&i| {
                    let t = &self.things[i];
                    t.seen < now && (t.seen + 2 > now || close(&t.place, &d.place))
                })
                .map(|i| (i, length(sub(position(&self.things[i].place), p))))
                .filter(|(_, d)| *d < STEP)
                .min_by(|a, b| a.1.total_cmp(&b.1));
            let i = match found {
                Some((i, _)) => {
                    let t = &mut self.things[i];
                    (t.before, t.place, t.seen) = (t.place, d.place, now);
                    i
                }
                None => {
                    new_places.entry(c).or_default().push(p);
                    self.things.push(Thing { mesh: d.mesh, place: d.place, before: d.place, posed: d.posed, radius: d.radius * stretch(&d.place), seen: now });
                    self.things.len() - 1
                }
            };
            exact.insert((d.mesh, bits(&d.place)), i);
        }
        // Another level of detail: something new stands exactly where an old thing isn't drawn any more. Parts of one object
        // share a place too, but those are drawn in the same frame.
        self.things.retain(|t| {
            let p = position(&t.place);
            t.seen == now || !new_places.get(&cell(p)).is_some_and(|v| v.iter().any(|q| length(sub(*q, p)) < 0.01))
        });
    }

    fn forget(&mut self, camera: &Camera, l: &Limits, now: u64) {
        self.things.retain(|t| {
            let (age, p) = (now - t.seen, position(&t.place));
            let too_old = if t.posed { age > 1 } else if camera.sees(p, t.radius) { age > l.patience } else { age > l.memory };
            !too_old && camera.distance(p) - t.radius < l.distance
        });
    }
}
fn close(a: &Matrix, b: &Matrix) -> bool {
    a.iter().flatten().zip(b.iter().flatten()).all(|(x, y)| (x - y).abs() < 1e-3)
}

#[cfg(test)]
mod tests {
    use super::*;

    fn key(n: u64) -> MeshKey {
        MeshKey { index_buffer: n, index_offset: 0, first_index: 0, index_count: 300, vertex_buffer: n, vertex_offset: 0, stride: 32 }
    }
    fn at(n: u64, x: f32, z: f32) -> Draw {
        Draw { mesh: key(n), triangles: 100, bytes: 1000, radius: 1.0, place: [[1., 0., 0., x], [0., 1., 0., 0.], [0., 0., 1., z]], posed: false }
    }
    /// Looks along +z; the corner is 50 degrees out.
    const AHEAD: Camera = Camera { eye: [0.; 3], forward: [0., 0., 1.], corner: 0.64 };
    const BACK: Camera = Camera { forward: [0., 0., -1.], ..AHEAD };
    fn run(w: &mut World, c: &Camera, frames: u32, draws: &[Draw]) -> Work {
        let mut last = Work::default();
        for _ in 0..frames {
            draws.iter().for_each(|d| w.draw(*d));
            last = w.end_frame(c, &Limits::default(), 0);
        }
        last
    }
    fn meshes(w: &World) -> Vec<u64> {
        let mut v: Vec<_> = w.things().map(|t| t.mesh.index_buffer).collect();
        v.sort();
        v
    }

    #[test]
    fn what_is_behind_the_camera_stays() {
        let mut w = World::default();
        run(&mut w, &AHEAD, 1, &[at(1, 0., 20.), at(2, 3., 30.)]);
        run(&mut w, &BACK, 600, &[at(3, 0., -20.)]);
        assert_eq!(meshes(&w), [1, 2, 3]);
    }
    #[test]
    fn what_was_taken_away_in_plain_view_goes_but_not_at_once() {
        let mut w = World::default();
        run(&mut w, &AHEAD, 1, &[at(1, 0., 20.), at(2, 3., 30.)]);
        run(&mut w, &AHEAD, 60, &[at(2, 3., 30.)]); // perhaps something is in front of it
        assert_eq!(meshes(&w), [1, 2]);
        let mut freed = vec![];
        for _ in 0..100 {
            freed.extend(run(&mut w, &AHEAD, 1, &[at(2, 3., 30.)]).free);
        }
        assert_eq!((meshes(&w), freed), (vec![2], vec![key(1)]));
    }
    #[test]
    fn a_new_level_of_detail_replaces_the_old_one_but_parts_stay_together() {
        let mut w = World::default();
        run(&mut w, &AHEAD, 3, &[at(1, 0., 20.), at(2, 0., 20.)]); // two parts of a house
        assert_eq!(meshes(&w), [1, 2]);
        run(&mut w, &AHEAD, 1, &[at(3, 0., 20.)]); // the coarse house
        assert_eq!(meshes(&w), [3]);
    }
    #[test]
    fn a_wagon_rolls_and_leaves_no_copies() {
        let mut w = World::default();
        for i in 0..50 {
            run(&mut w, &AHEAD, 1, &[at(1, i as f32 * 0.2, 20.), at(1, i as f32 * 0.2 + 8., 20.)]);
        }
        assert_eq!(meshes(&w), [1, 1]);
        for t in w.things() {
            assert!((t.place[0][3] - t.before[0][3] - 0.2).abs() < 1e-4, "motion of one frame");
        }
    }
    #[test]
    fn several_passes_over_one_thing_count_once() {
        let mut w = World::default();
        for _ in 0..2 {
            run(&mut w, &AHEAD, 1, &[at(1, 0., 20.), at(1, 5., 20.), at(1, 0., 20.), at(1, 5., 20.), at(1, 0., 20.)]);
            assert_eq!(meshes(&w), [1, 1]);
        }
    }
    #[test]
    fn a_pose_is_not_kept() {
        let mut w = World::default();
        run(&mut w, &AHEAD, 2, &[Draw { posed: true, ..at(1, 0., 20.) }]);
        run(&mut w, &BACK, 2, &[]);
        assert!(meshes(&w).is_empty());
    }
    #[test]
    fn near_things_are_built_first_and_far_ones_given_up_first() {
        let mut w = World::default();
        let limits = Limits { build: 250, ..Default::default() };
        let draws: Vec<_> = (1..=6).map(|i| at(i, 0., i as f32 * 20.)).collect();
        let mut built = vec![];
        for _ in 0..3 {
            draws.iter().for_each(|d| w.draw(*d));
            built.push(w.end_frame(&AHEAD, &limits, 0).build.iter().map(|k| k.index_buffer).collect::<Vec<_>>());
        }
        assert_eq!(built, [[1, 2], [3, 4], [5, 6]]);
        draws.iter().for_each(|d| w.draw(*d));
        let work = w.end_frame(&AHEAD, &limits, 1500);
        assert_eq!(work.free, [key(6), key(5)]);
        assert!(work.build.is_empty(), "nothing is built while memory is short");
        assert_eq!((w.bytes(), meshes(&w)), (4000, vec![1, 2, 3, 4]));
    }
    #[test]
    fn gaps_are_reported() {
        let mut w = World::default();
        (0..3).for_each(|_| w.gap(Gap::DecidedOnCard));
        w.gap(Gap::NoTransform);
        assert_eq!(w.end_frame(&AHEAD, &Limits::default(), 0).gaps, [(Gap::DecidedOnCard, 3), (Gap::NoTransform, 1)]);
        assert!(w.end_frame(&AHEAD, &Limits::default(), 0).gaps.is_empty());
    }
    #[test]
    fn a_large_world_is_quick() {
        // 30 000 things in view, as in a town with grass around it: this must not grow with the square of their number.
        let draws: Vec<_> = (0..30_000).map(|i| at(i % 300, (i % 173) as f32 * 7., 20. + (i / 173) as f32 * 9.)).collect();
        let mut w = World::default();
        let mut times = vec![];
        for _ in 0..12 {
            let t = std::time::Instant::now();
            run(&mut w, &AHEAD, 1, &draws);
            times.push(t.elapsed().as_secs_f32() * 1000.0);
        }
        // The first frame places everything at once, as after loading. The others are what play feels like.
        let first = times.remove(0);
        times.sort_by(f32::total_cmp);
        let ms = times[times.len() / 2];
        println!("{first:.1} ms for the first frame, then {ms:.1} ms a frame");
        assert_eq!(w.things.len(), 30_000);
        assert!(ms < if cfg!(debug_assertions) { 500.0 } else { 15.0 }, "{ms} ms");
    }
}
