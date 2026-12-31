//! The built-in denoiser: closer to the truth, no light lost, edges kept, nothing lingers.
use claude_tracing::settings::TraceSettings;
use glam::{Vec3, vec3};
use lab::*;
use std::sync::LazyLock;

static LAB: LazyLock<Lab> = LazyLock::new(Lab::new);
const SIZE: (u32, u32) = (160, 90);

/// Of the whole picture, and of the 95 % of pixels that are closest. The rest are outlines: just uncovered, or thinner than
/// a pixel, with no neighbours to learn from. In a picture this small they are most of the whole error.
fn error(a: &[Vec3], b: &[Vec3]) -> [f32; 2] {
    // On the scale of a picture, so that a few very bright spots don't decide.
    let seen = |c: Vec3| c / (c + 0.8);
    let mut e: Vec<f32> = a.iter().zip(b).map(|(a, b)| (seen(*a) - seen(*b)).length_squared()).collect();
    e.sort_by(f32::total_cmp);
    [e.len(), e.len() * 95 / 100].map(|n| (e[..n].iter().sum::<f32>() / n as f32).sqrt())
}
fn mean(p: &[Vec3]) -> Vec3 {
    assert!(p.iter().all(|c| c.is_finite() && c.min_element() >= 0.0), "a pixel is broken");
    p.iter().sum::<Vec3>() / p.len() as f32
}
fn set() -> TraceSettings {
    TraceSettings { rays: 1, ..preset("Balanced") }
}
/// The true picture, with rays through the middle of each pixel as the denoiser has them.
fn truth(s: &Scene, frames: u32) -> Vec<Vec3> {
    let (world, mut t) = (LAB.world(s), LAB.target(SIZE.0, SIZE.1, true));
    let mut sum = vec![Vec3::ZERO; (SIZE.0 * SIZE.1) as usize];
    let many = TraceSettings { rays: 16, ..set() };
    for _ in 0..frames {
        LAB.frame(&world, s, &many, &mut t, true);
        for (a, b) in sum.iter_mut().zip(LAB.read_traced(&t)) {
            *a += b;
        }
    }
    sum.iter().map(|c| *c / frames as f32).collect()
}

#[test]
fn it_comes_closer_to_the_truth_and_keeps_the_light() {
    let s = yard();
    let (truth, world, mut t) = (truth(&s, 24), LAB.world(&s), LAB.target(SIZE.0, SIZE.1, true));
    let mut errors = vec![];
    for i in 1..=32 {
        LAB.frame(&world, &s, &set(), &mut t, true);
        if [1, 4, 32].contains(&i) {
            errors.push((error(&LAB.read_traced(&t), &truth), error(&LAB.read(&t), &truth)));
        }
    }
    let (clean, want) = (mean(&LAB.read(&t)), mean(&truth));
    println!("error of (one frame, denoised) after 1, 4 and 32 frames: {errors:?}; light {clean} of {want}");
    let part = |(raw, clean): ([f32; 2], [f32; 2]), i| clean[i] / raw[i];
    assert!(part(errors[0], 0) < 0.7 && part(errors[1], 0) < 0.5 && part(errors[2], 0) < 0.3, "{errors:?}");
    assert!(part(errors[2], 1) < 0.2, "{errors:?}");
    assert!(((clean - want) / want).abs().max_element() < 0.03, "{clean}, want {want}");
}
#[test]
fn it_stays_clean_while_the_camera_moves() {
    let mut s = yard();
    let (world, mut t) = (LAB.world(&s), LAB.target(SIZE.0, SIZE.1, true));
    for _ in 0..24 {
        s.eye += vec3(0.05, 0., -0.02);
        LAB.frame(&world, &s, &set(), &mut t, true);
    }
    let truth = truth(&s, 24);
    let (raw, clean) = (error(&LAB.read_traced(&t), &truth), error(&LAB.read(&t), &truth));
    println!("moving: one frame {raw:?}, denoised {clean:?}");
    assert!(clean[0] < raw[0] * 0.6 && clean[1] < raw[1] * 0.3, "{clean:?} of {raw:?}");
}
#[test]
fn a_flash_does_not_linger() {
    // A lamp in the dark goes out, as a muzzle flash does.
    let mut s = Scene::dark(vec3(0., 5., 0.1), Vec3::ZERO).with(Mesh::default().quad(Vec3::ZERO, Vec3::Z * 50., Vec3::X * 50.), matt(Vec3::ONE)).sky(Vec3::splat(0.05));
    s.lamps.push(Lamp { pos: vec3(0., 2., 0.), radius: 0.1, power: Vec3::splat(20.), pad: 0. });
    let (world, mut t) = (LAB.world(&s), LAB.target(SIZE.0, SIZE.1, true));
    let mut frame = |s: &Scene| {
        LAB.frame(&world, s, &set(), &mut t, true);
        mean(&LAB.read(&t)).y
    };
    let lit = (0..30).map(|_| frame(&s)).last().unwrap();
    s.lamps[0].power = Vec3::ZERO;
    let after: Vec<f32> = (0..12).map(|_| frame(&s)).collect();
    let dark = (0..60).map(|_| frame(&s)).last().unwrap();
    let left: Vec<f32> = after.iter().map(|v| (v - dark) / (lit - dark)).collect();
    println!("lit {lit}, dark {dark}, of the flash left per frame: {left:.3?}");
    assert!(left[5] < 0.3 && left[11] < 0.08, "{left:?}");
}
#[test]
fn edges_and_patterns_stay_sharp() {
    // Black and white tiles, evenly lit: the borders must be as in the true picture.
    let mut s = Scene::dark(vec3(0., 3., 0.1), Vec3::ZERO).sky(Vec3::ONE);
    for i in 0..64 {
        let at = vec3((i % 8) as f32 - 3.5, 0., (i / 8) as f32 - 3.5) * 0.5;
        let c = if (i % 8 + i / 8) % 2 == 0 { 0.8 } else { 0.05 };
        s = s.with(Mesh::default().quad(at, Vec3::Z * 0.25, Vec3::X * 0.25), matt(Vec3::splat(c)));
    }
    let (truth, world, mut t) = (truth(&s, 16), LAB.world(&s), LAB.target(SIZE.0, SIZE.1, true));
    (0..16).for_each(|_| drop(LAB.frame(&world, &s, &set(), &mut t, true)));
    let clean = LAB.read(&t);
    mean(&clean);
    let worst = clean.iter().zip(&truth).map(|(a, b)| (*a - *b).abs().max_element()).fold(0., f32::max);
    println!("largest difference at any pixel: {worst}");
    assert!(worst < 0.06, "{worst}");
}
