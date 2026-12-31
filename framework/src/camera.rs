//! Finds perspective projections in the game's upload buffers, the way the Far Cry 6 add-on does:
//!   row vectors       [sx 0 0 0] [0 sy 0 0] [jx jy a +-1] [0 0 b 0]
//!   column vectors    the same, transposed
//! sy / sx is the picture's shape, jx and jy are the sub-pixel jitter (in clip space).

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Projection {
    pub offset: usize,
    pub transposed: bool,
    pub sx: f32,
    pub sy: f32,
    pub jitter: [f32; 2],
    pub a: f32,
    pub b: f32,
}

impl Projection {
    pub fn vertical_fov(&self) -> f32 {
        2.0 * (1.0 / self.sy).atan().to_degrees()
    }
    /// Near and far plane, None where it is at infinity. The usual and the reversed depth range both work.
    pub fn planes(&self, w: f32) -> [Option<f32>; 2] {
        // depth = (a z + b) / (w z) at view depth z along the camera's axis: solve for 0 and for 1.
        let z = |d: f32| Some(self.b / (d * w - self.a)).filter(|z| z.is_finite()).map(f32::abs);
        let (p, q) = (z(0.0), z(1.0));
        if p.unwrap_or(f32::INFINITY) < q.unwrap_or(f32::INFINITY) { [p, q] } else { [q, p] }
    }
}

pub fn test(m: &[f32; 16], aspect: f32) -> Option<Projection> {
    let (sx, sy) = (m[0], m[5]);
    let scale = 0.05..20.0;
    let zero = |i: usize| m[i].abs() < 1e-6;
    if !scale.contains(&sx) || !scale.contains(&sy.abs()) || (sy.abs() / sx - aspect).abs() > 0.02 * aspect || !zero(1) || !zero(4) || !zero(15) {
        return None;
    }
    let shape = |w: usize, jx: usize, jy: usize, b: usize, zeros: [usize; 4]| {
        (m[w].abs() - 1.0).abs() < 1e-4 && zeros.iter().all(|&i| zero(i)) && m[jx].abs() < 0.05 && m[jy].abs() < 0.05 && m[b].is_finite() && m[b] != 0.0 && m[10].is_finite()
    };
    let hit = |transposed, jx: usize, jy: usize, b: usize| Projection { offset: 0, transposed, sx, sy: sy.abs(), jitter: [m[jx], m[jy]], a: m[10], b: m[b] };
    if shape(11, 8, 9, 14, [3, 7, 12, 13]) {
        Some(hit(false, 8, 9, 14))
    } else if shape(14, 2, 6, 11, [12, 13, 3, 7]) {
        Some(hit(true, 2, 6, 11))
    } else {
        None
    }
}

/// Every projection in `data`, at 16-byte steps from `base`.
pub fn scan(data: &[u8], base: usize, aspect: f32, out: &mut Vec<Projection>) {
    let float = |o: usize| f32::from_le_bytes(data[o..o + 4].try_into().unwrap());
    for o in (0..data.len().saturating_sub(63)).step_by(16) {
        if float(o) == 0.0 || float(o + 4) != 0.0 {
            continue; // almost everything ends here
        }
        let m = std::array::from_fn(|i| float(o + i * 4));
        out.extend(test(&m, aspect).map(|p| Projection { offset: base + o, ..p }));
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    const ASPECT: f32 = 5120.0 / 2160.0;

    fn reversed_infinite(near: f32) -> [f32; 16] {
        let sy = 1.0 / 25f32.to_radians().tan();
        let mut m = [0.0; 16];
        (m[0], m[5], m[8], m[9], m[11], m[14]) = (sy / ASPECT, sy, 0.0004, -0.0003, 1.0, near);
        m
    }
    fn transpose(m: [f32; 16]) -> [f32; 16] {
        std::array::from_fn(|i| m[i % 4 * 4 + i / 4])
    }
    #[test]
    fn finds_both_layouts_and_reads_them() {
        for (m, transposed) in [(reversed_infinite(0.1), false), (transpose(reversed_infinite(0.1)), true)] {
            let p = test(&m, ASPECT).expect("a projection");
            assert_eq!(p.transposed, transposed);
            assert_eq!(p.jitter, [0.0004, -0.0003]);
            assert!((p.vertical_fov() - 50.0).abs() < 0.01);
            let [near, far] = p.planes(1.0);
            assert!((near.unwrap() - 0.1).abs() < 1e-5 && far.is_none());
        }
    }
    #[test]
    fn reads_a_usual_depth_range() {
        let (n, f) = (0.5, 1000.0);
        let mut m = reversed_infinite(0.1);
        (m[10], m[14]) = (f / (f - n), -n * f / (f - n));
        let [near, far] = test(&m, ASPECT).unwrap().planes(1.0);
        assert!((near.unwrap() - n).abs() < 1e-3 && (far.unwrap() / f - 1.0).abs() < 0.01);
    }
    #[test]
    fn finds_it_in_a_buffer_and_nothing_else() {
        let mut data: Vec<u8> = (0..4096u32).flat_map(|i| (i.wrapping_mul(2654435761) >> 7).to_le_bytes()).collect();
        for (i, v) in reversed_infinite(0.1).iter().enumerate() {
            data[0x480 + i * 4..][..4].copy_from_slice(&v.to_le_bytes());
        }
        let mut hits = vec![];
        scan(&data, 0x10000, ASPECT, &mut hits);
        assert_eq!(hits.iter().map(|h| h.offset).collect::<Vec<_>>(), [0x10480]);
        hits.clear();
        scan(&data, 0, 1.0, &mut hits); // a square view, such as a shadow or probe: another shape
        assert!(hits.is_empty());
    }
}
