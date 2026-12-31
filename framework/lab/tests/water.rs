//! Water against answers known on paper.
use claude_tracing::settings::{FLAG_CAUSTICS, FLAG_WATER, TraceSettings};
use glam::{Vec3, vec3};
use lab::*;
use std::f32::consts::PI;
use std::sync::LazyLock;

static LAB: LazyLock<Lab> = LazyLock::new(Lab::new);
const N: f32 = 1.33;

fn mean(p: &[Vec3]) -> Vec3 {
    assert_eq!(LAB.fault(), None);
    assert!(p.iter().all(|c| c.is_finite() && c.min_element() >= 0.0), "a pixel is broken");
    p.iter().sum::<Vec3>() / p.len() as f32
}
fn set(bounces: u32) -> TraceSettings {
    let p = preset("Path tracing");
    TraceSettings { refl_roughness: 0.99, bounces, sun_cos: 1.0, flags: p.flags | FLAG_WATER, ..p }
}
/// How much smooth water lets in, for light at this angle to straight down (Fresnel).
fn lets_in(angle: f32) -> f32 {
    let t = (angle.sin() / N).asin();
    let (a, b) = ((angle.cos() - N * t.cos()) / (angle.cos() + N * t.cos()), (t.cos() - N * angle.cos()) / (t.cos() + N * angle.cos()));
    1.0 - 0.5 * (a * a + b * b)
}
/// A pool of this depth, looked into from straight above.
fn pool(depth: f32, floor: Vec3, water: Material, squares: u32, waves: impl Fn(f32, f32) -> Vec3) -> Scene {
    let s = Scene::dark(vec3(0., 5., 0.), Vec3::ZERO)
        .with(Mesh::default().quad(vec3(0., -depth, 0.), Vec3::Z * 60., Vec3::X * 60.), matt(floor))
        .with(Mesh::default().waves(Vec3::ZERO, 30., squares, waves), water);
    Scene { tan: 0.02, ..s }
}
fn flat(_: f32, _: f32) -> Vec3 {
    Vec3::ZERO
}

#[test]
fn clear_water_over_a_white_floor_disappears() {
    // Whatever water mirrors or keeps in for a while, nothing is lost: white floor, white sky, white picture.
    for eye in [vec3(0., 5., 0.), vec3(9., 2., 0.)] {
        let s = Scene { eye, ..pool(1., Vec3::ONE, water(Vec3::ZERO, Vec3::ZERO), 2, flat) }.sky(Vec3::ONE);
        let c = mean(&LAB.render(&s, &TraceSettings { bounces: 16, firefly: 0., ..set(16) }, (32, 32), 64));
        assert!((c - Vec3::ONE).abs().max_element() < 0.02, "from {eye}: {c}");
    }
}

#[test]
fn sunlight_on_the_ground_under_water() {
    let (depth, takes, floor) = (2., vec3(0.4, 0.1, 0.05), vec3(0.5, 0.4, 0.3));
    for angle in [0f32, 45., 70.] {
        let a = angle.to_radians();
        let below = (a.sin() / N).asin();
        let mut s = pool(depth, floor, water(takes, Vec3::ZERO), 2, flat);
        (s.to_sun, s.sun) = (vec3(a.sin(), a.cos(), 0.), Vec3::splat(PI));
        // In through the surface, down at the bent angle, up again to the eye, out through the surface.
        let want = floor * a.cos() * lets_in(a) * lets_in(0.) * (-takes * depth * (1. / below.cos() + 1.)).exp();
        for caustics in [0, FLAG_CAUSTICS] {
            let set = set(0);
            let c = mean(&LAB.render(&s, &TraceSettings { flags: set.flags | caustics, ..set }, (32, 32), 24));
            assert!((c - want).abs().cmple(want * 0.03 + 1e-3).all(), "sun at {angle}, caustics {caustics}: {c}, want {want}");
        }
    }
}

#[test]
fn it_mirrors_the_sky_more_towards_the_horizon() {
    // No light from below: a black floor. What is seen is the mirrored sky alone.
    for angle in [0f32, 60., 80.] {
        let a = angle.to_radians();
        let mut s = pool(1., Vec3::ZERO, water(Vec3::ZERO, Vec3::ZERO), 2, flat).sky(Vec3::ONE);
        s.eye = vec3(a.sin(), a.cos(), 0.) * 8.;
        s.tan = 0.002;
        let c = mean(&LAB.render(&s, &set(0), (32, 32), 64)).x;
        let want = 1. - lets_in(a);
        assert!((c - want).abs() < 0.012, "{angle}: {c}, want {want}");
    }
}

#[test]
fn waves_gather_sunlight_and_lose_none() {
    // Waves in one direction, sun overhead. For gentle ones the light on the ground is known: 1 / |1 + depth * curve * (1 - 1/n)|.
    let (depth, length, height) = (1.5f32, 2.0f32, 0.05f32);
    let k = 2. * PI / length;
    let mut s = pool(depth, Vec3::ONE, water(Vec3::ZERO, Vec3::ZERO), 400, move |x, _| vec3(height * (k * x).cos(), -height * k * (k * x).sin(), 0.));
    (s.to_sun, s.sun) = (Vec3::Y, Vec3::splat(PI));
    // Seen from under the water, so that the waves don't bend the view.
    s.eye = vec3(0., -0.3, 0.);
    s.look_at = vec3(0., -depth, 0.);
    s.tan = 2.0 / (depth - 0.3);
    let set = set(0);
    let (w, h) = (128u32, 128u32);
    let look = |flags| LAB.render(&s, &TraceSettings { flags: set.flags | flags, ..set }, (w, h), 24);
    let (plain, net) = (look(0), look(FLAG_CAUSTICS));
    let level = mean(&plain).x;
    assert!((mean(&net).x / level - 1.).abs() < 0.03, "none lost: {} of {level}", mean(&net).x);
    // The columns across two whole waves.
    let column = |x: u32| (0..h).map(|y| net[(y * w + x) as usize].x).sum::<f32>() / h as f32 / level;
    let all: Vec<f32> = (0..w).map(column).collect();
    let bend = depth * height * k * k * (1. - 1. / N);
    let (brightest, darkest) = (all.iter().copied().fold(0., f32::max), all.iter().copied().fold(9., f32::min));
    println!("brightest {brightest:.2} of {:.2}, darkest {darkest:.2} of {:.2}", 1. / (1. - bend), 1. / (1. + bend));
    assert!((darkest * (1. + bend) - 1.).abs() < 0.08 && (brightest * (1. - bend) - 1.).abs() < 0.12);
}

#[test]
fn a_boat_shades_the_ground_below_it() {
    let mut s = pool(2., Vec3::ONE, water(Vec3::ZERO, Vec3::ZERO), 2, flat).with(Mesh::default().block(vec3(0., 0.5, 0.), vec3(2., 0.1, 2.)), matt(Vec3::ONE));
    (s.to_sun, s.sun) = (Vec3::Y, Vec3::ONE);
    (s.eye, s.look_at) = (vec3(0., -0.5, 0.), vec3(0., -2., 0.));
    for caustics in [0, FLAG_CAUSTICS] {
        let set = set(0);
        assert_eq!(mean(&LAB.render(&s, &TraceSettings { flags: set.flags | caustics, ..set }, (32, 32), 4)), Vec3::ZERO);
    }
}

#[test]
fn switched_off_nothing_goes_through_it() {
    let mut s = pool(1., Vec3::ONE, water(Vec3::ONE, Vec3::ZERO), 2, flat);
    (s.to_sun, s.sun) = (vec3(0.6, 0.8, 0.), Vec3::ONE);
    let set = set(2);
    let c = mean(&LAB.render(&s, &TraceSettings { flags: set.flags & !FLAG_WATER, ..set }, (32, 32), 8));
    assert!(c.max_element() < 0.01, "a dark mirror under a black sky: {c}");
}
