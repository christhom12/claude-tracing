//! How much a surface's shine gives back in all, by roughness and angle of view: a table the path tracer reads, so the
//! matt part below the shine gets exactly what is left. Known fits for this are up to 8 % off on ground, 20 % on metal.

/// Rows and columns. `SHINE_SIZE` in shaders/trace.wgsl.
pub const SIZE: usize = 32;

/// What comes back is `f0 * x + y`. Samples the normals that can be seen, the way the shader does (Heitz 2018).
fn exact(roughness: f32, nv: f32) -> [f32; 2] {
    const N: u32 = 2048;
    let a = (roughness * roughness).max(1e-3);
    let s = (1.0 - nv * nv).max(0.0).sqrt();
    let len = (a * a * s * s + nv * nv).sqrt();
    let (vx, vz) = (a * s / len, nv / len); // stretched view, in the plane y = 0
    let mut sum = [0f64; 2];
    for i in 0..N {
        let (u, w) = ((i as f32 + 0.5) / N as f32, (i as f64 * 0.618_033_988_749_894_9).fract() as f32);
        let (sin, cos) = (std::f32::consts::TAU * w).sin_cos();
        let r = u.sqrt();
        let (x, k) = (r * cos, 0.5 * (1.0 + vz));
        let y = (1.0 - k) * (1.0 - x * x).max(0.0).sqrt() + k * r * sin;
        let z = (1.0 - x * x - y * y).max(0.0).sqrt();
        // Across the view is (0, 1, 0); the third direction is view x across = (-vz, 0, vx).
        let n = [a * (z * vx - y * vz), a * x, y * vx + z * vz];
        let h = 1.0 / (n[0] * n[0] + n[1] * n[1] + n[2] * n[2]).sqrt();
        let vh = ((n[0] * s + n[2] * nv) * h).clamp(0.0, 1.0);
        let nl = 2.0 * vh * n[2] * h - nv;
        if nl > 0.0 {
            let g = 2.0 * nl / (nl + (a * a + (1.0 - a * a) * nl * nl).sqrt());
            let f = (1.0 - vh).powi(5);
            sum[0] += (g * (1.0 - f)) as f64;
            sum[1] += (g * f) as f64;
        }
    }
    sum.map(|v| (v / N as f64) as f32)
}

/// Rows by roughness, columns by the square root of the cosine: finer at low angles, where it changes fast.
pub fn table() -> Vec<[f32; 2]> {
    let at = |i: usize| i as f32 / (SIZE - 1) as f32;
    (0..SIZE * SIZE).map(|i| exact(at(i / SIZE), at(i % SIZE).powi(2).max(1e-4))).collect()
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn the_table_makes_sense() {
        let t = table();
        assert!(t.iter().all(|[a, b]| *a >= 0.0 && *b >= 0.0 && a + b <= 1.001));
        let [a, b] = t[SIZE - 1]; // a mirror from straight above returns f0
        assert!((a - 1.0).abs() < 0.01 && b < 0.01, "{a} {b}");
        assert!(t[0][1] > 0.9, "a mirror at the lowest angle returns nearly everything: {}", t[0][1]);
        assert!(t[(SIZE - 1) * SIZE][1] < 0.5, "rough ground doesn't");
    }
}
