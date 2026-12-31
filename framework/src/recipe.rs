//! Where a game keeps its camera and the places of its objects, learned from a frame capture. So a new game needs no
//! work by hand for the traced light to find its scene.
use crate::capture::{MeshKey, Pass};
use crate::inputs::{Lens, Matrix, Read, matrices};
use std::collections::{HashMap, HashSet};

/// A place in what a draw reads.
#[derive(Clone, Copy, Debug, PartialEq, Eq, Hash, PartialOrd, Ord)]
pub enum Spot {
    /// In the push constants, in bytes.
    Push(u32),
    /// Set, binding, place in its array; where the draw's own offset comes from; and bytes from there.
    Constants { at: [u32; 3], own: Option<(u32, u32)>, offset: u32 },
}
#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Up {
    Y,
    Z,
}
#[derive(Clone, Debug, PartialEq)]
pub struct Recipe {
    pub camera: Spot,
    /// The camera's matrix is written for column vectors.
    pub columns: bool,
    pub up: Up,
    /// The matrix has the picture upside down, as Vulkan's own way is.
    pub flip: bool,
    /// By vertex shader: where the object's place is, and in how many rows.
    pub objects: crate::world::Map<u32, (Spot, u8)>,
    /// For shaders the capture hadn't seen.
    pub usual: (Spot, u8),
}

/// Which way is up in the world, and whether the picture's matrix points that way.
pub fn upright(lens: &Lens) -> (Up, bool) {
    let unit = |v: [f32; 3]| {
        let l = v.iter().map(|x| x * x).sum::<f32>().sqrt();
        v.map(|x| x / l)
    };
    let (r, u) = (unit(lens.right), unit(lens.up));
    // Cameras don't lean to the side: the picture's right is level.
    let up = if r[1].abs() < 0.02 && r[2].abs() < 0.02 {
        if u[1].abs() >= u[2].abs() { Up::Y } else { Up::Z }
    } else if r[1].abs() < r[2].abs() {
        Up::Y
    } else {
        Up::Z
    };
    (up, u[if up == Up::Y { 1 } else { 2 }] < 0.0)
}

/// `aspect`: of the picture. The error says what is missing.
pub fn learn(passes: &[Pass], aspect: f32) -> Result<Recipe, String> {
    let bits = |p: [f32; 3]| p.map(f32::to_bits);
    // Every matrix in what drawing passes read, by where it was.
    let mut cameras: HashMap<(Spot, bool, [u32; 3]), (u32, Lens)> = HashMap::new();
    let mut places: HashMap<(Spot, u8), HashSet<[u32; 3]>> = HashMap::new();
    let mut by_shader: HashMap<u32, HashSet<(Spot, u8)>> = HashMap::new();
    for p in passes.iter().filter(|p| !p.compute && p.depth.is_some()) {
        for s in &p.samples {
            let push = (!s.push.is_empty()).then(|| (Spot::Push(0), &s.push));
            let constants = s.reads.iter().filter_map(|(at, r)| match r {
                Read::Constants { bytes, own, .. } => Some((Spot::Constants { at: *at, own: *own, offset: 0 }, bytes)),
                _ => None,
            });
            for (spot, bytes) in push.into_iter().chain(constants) {
                for (n, m) in matrices(bytes, aspect) {
                    let spot = match spot {
                        Spot::Push(_) => Spot::Push(n as u32),
                        Spot::Constants { at, own, .. } => Spot::Constants { at, own, offset: n as u32 },
                    };
                    match m {
                        // Only passes onto the picture show the player's camera.
                        Matrix::Camera { eye, columns, lens, .. } if !p.color.is_empty() => cameras.entry((spot, columns, bits(eye))).or_insert((0, lens)).0 += 1,
                        Matrix::Object { at, rows, .. } => {
                            places.entry((spot, rows)).or_default().insert(bits(at));
                            by_shader.entry(p.shaders.vs).or_default().insert((spot, rows));
                        }
                        _ => {}
                    }
                }
            }
        }
    }
    // The camera is the same for many draws; a matrix with an object's place already in it isn't.
    let (&(camera, columns, _), &(_, lens)) = cameras.iter().max_by_key(|(k, v)| (v.0, std::cmp::Reverse(k.0))).ok_or("no camera in the constants of the draws")?;
    // Objects stand in many places; what stands in one place for all draws is something else.
    let many = |s: &(Spot, u8)| (places[s].len(), std::cmp::Reverse(s.0));
    let usual = *places.keys().max_by_key(|s| many(s)).ok_or("no object positions in the constants of the draws")?;
    if places[&usual].len() < 2 {
        return Err("no object positions that differ from draw to draw".into());
    }
    let objects = by_shader.into_iter().filter_map(|(vs, spots)| {
        let best = spots.into_iter().max_by_key(|s| many(s))?;
        (places[&best].len() > 1).then_some((vs, best))
    }).collect();
    let (up, flip) = upright(&lens);
    Ok(Recipe { camera, columns, up, flip, objects, usual })
}
impl Recipe {
    pub fn text(&self) -> String {
        let spot = |s: &Spot| match s {
            Spot::Push(n) => format!("push constants +{n}"),
            Spot::Constants { at, own, offset } => format!("set {} binding {} +{offset}{}", at[0], at[1], if own.is_some() { " with the draw's own offset" } else { "" }),
        };
        format!("camera at {} ({} vectors), {:?} is up{}; objects at {} ({} rows), {} vertex shaders known", spot(&self.camera), if self.columns { "column" } else { "row" }, self.up,
            if self.flip { ", picture upside down in the matrix" } else { "" }, spot(&self.usual.0), self.usual.1, self.objects.len())
    }
}
/// How many different meshes the drawing passes used, for the log.
pub fn meshes(passes: &[Pass]) -> usize {
    passes.iter().filter(|p| p.depth.is_some()).flat_map(|p| &p.meshes).collect::<HashSet<&MeshKey>>().len()
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::capture::Shaders;
    use crate::inputs::Sample;
    use glam::{Mat4, Vec3, vec3};

    const ASPECT: f32 = 16.0 / 9.0;
    fn bytes(ms: &[Mat4]) -> Vec<u8> {
        ms.iter().flat_map(|m| m.to_cols_array()).flat_map(f32::to_le_bytes).collect()
    }
    /// A frame as RAGE-like engines draw it: the camera with the inverse view beside it, a matrix per object, shadows apart.
    fn frame(up: Vec3, flip: bool) -> Vec<Pass> {
        let eye = up * 3.0 + vec3(100.0, 7.0, 7.0);
        let ahead = vec3(0.8, 0.5, 0.5) - up * 0.6;
        let view = Mat4::look_at_rh(eye, eye + ahead, up);
        let mut lens = Mat4::perspective_infinite_reverse_rh(0.9, ASPECT, 0.1);
        if flip {
            lens.y_axis *= -1.0;
        }
        let camera = lens * view;
        let draw = |vs: u32, i: u32, colored: bool| {
            let object = Mat4::from_rotation_translation(glam::Quat::from_rotation_z(i as f32), vec3(i as f32 * 3.0, 5.0, 1.0));
            let first = Read::Constants { buffer: 1, offset: 0, size: 256, bytes: bytes(&[view.inverse(), camera.transpose()]), own: None };
            let own = Read::Constants { buffer: 2, offset: 0, size: 128, bytes: bytes(&[camera * object, object.transpose()]), own: Some((1, 0)) };
            Pass {
                shaders: Shaders { vs, ps: 1, cs: 0 }, color: if colored { vec![1] } else { vec![] }, depth: Some(2),
                samples: vec![Sample { reads: vec![([0, 0, 0], first), ([1, 2, 0], own)], push: vec![] }], ..Default::default()
            }
        };
        (0..20).map(|i| draw(10 + i % 3, i, true)).chain((0..30).map(|i| draw(50, i, false))).collect()
    }

    #[test]
    fn camera_and_objects_are_found() {
        for (axis, up) in [(Vec3::Y, Up::Y), (Vec3::Z, Up::Z)] {
            for flip in [false, true] {
                let r = learn(&frame(axis, flip), ASPECT).unwrap();
                println!("{}", r.text());
                assert_eq!((r.camera, r.columns, r.up, r.flip), (Spot::Constants { at: [0; 3], own: None, offset: 64 }, true, up, flip));
                let place = (Spot::Constants { at: [1, 2, 0], own: Some((1, 0)), offset: 64 }, 3);
                assert_eq!(r.usual, place);
                assert_eq!((r.objects.len(), r.objects[&10], r.objects[&50]), (4, place, place));
            }
        }
    }
    #[test]
    fn what_is_missing_is_said() {
        assert!(learn(&[], ASPECT).unwrap_err().contains("camera"));
        let mut f = frame(Vec3::Y, false);
        f.truncate(1);
        assert!(learn(&f, ASPECT).unwrap_err().contains("differ"));
    }
}
