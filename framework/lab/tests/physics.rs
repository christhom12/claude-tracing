//! The path tracer against answers known on paper.
use claude_tracing::settings::{FLAG_AMBIENT, TraceSettings};
use glam::{Mat4, Vec3, vec3};
use lab::*;
use std::f32::consts::PI;
use std::sync::LazyLock;

static LAB: LazyLock<Lab> = LazyLock::new(Lab::new);
const SIZE: (u32, u32) = (32, 32);

fn average(s: &Scene, set: &TraceSettings, frames: u32) -> Vec3 {
    let p = LAB.render(s, set, SIZE, frames);
    assert!(p.iter().all(|c| c.is_finite() && c.min_element() >= 0.0), "a pixel is broken");
    p.iter().sum::<Vec3>() / p.len() as f32
}
#[track_caller]
fn near(got: Vec3, want: Vec3, part: f32) {
    assert!((got - want).abs().cmple(want.abs() * part + 1e-3).all(), "got {got}, want {want}");
}
fn floor() -> Mesh {
    Mesh::default().quad(Vec3::ZERO, Vec3::Z * 50., Vec3::X * 50.)
}
/// Looks at a small spot of the floor from above.
fn over_floor(m: Material) -> Scene {
    let mut s = Scene::dark(vec3(0., 5., 0.), Vec3::ZERO).with(floor(), m);
    s.tan = 0.01;
    s
}
/// The path tracing preset, but `matt` things are perfectly matt: the preset gives them the faint shine real ones have.
fn paths() -> TraceSettings {
    TraceSettings { refl_roughness: 0.99, ..preset("Path tracing") }
}

#[test]
fn white_things_in_white_light_disappear() {
    // Nothing is lost or made up: a surface that returns everything looks like the sky around it.
    let ball = |m| Scene::dark(vec3(0., 0., 3.), Vec3::ZERO).sky(Vec3::ONE).with(Mesh::default().ball(Vec3::ZERO, 1.), m);
    near(average(&ball(matt(Vec3::ONE)), &paths(), 8), Vec3::ONE, 0.002);
    // And with the ambient light in place of bounces.
    near(average(&ball(matt(Vec3::ONE)), &preset("Light"), 8), Vec3::ONE, 0.002);
    // Shiny ones never return more than they get.
    for (roughness, metal, least) in [(0.03, 1., 0.98), (0.3, 1., 0.9), (0.3, 0., 0.9), (0.03, 0., 0.95)] {
        let c = average(&ball(Material { roughness, metal, ..matt(Vec3::ONE) }), &paths(), 64);
        assert!(c.max_element() < 1.01 && c.min_element() > least, "roughness {roughness}, metal {metal}: {c}");
    }
}

#[test]
fn rough_ground_stays_bright_towards_the_horizon() {
    // The path tracing preset as it is, so with the faint shine. Seen from above and at 5 and 2 degrees.
    let ground = Material { roughness: 0.95, ..matt(Vec3::ONE) };
    for angle in [90f32, 5., 2.] {
        let mut s = over_floor(ground).sky(Vec3::ONE);
        s.eye = vec3(angle.to_radians().cos(), angle.to_radians().sin(), 0.) * 5.;
        let c = average(&s, &preset("Path tracing"), 64);
        assert!(c.min_element() > 0.95 && c.max_element() < 1.02, "{angle} degrees: {c}");
    }
}

#[test]
fn sunlight_on_the_ground() {
    let albedo = vec3(0.5, 0.3, 0.1);
    let mut s = over_floor(matt(albedo));
    (s.to_sun, s.sun) = (vec3(1., 1., 0.), Vec3::splat(PI));
    near(average(&s, &paths(), 32), albedo * 0.5f32.sqrt(), 0.01);
}

#[test]
fn a_roof_shades_unless_shadows_are_off() {
    let mut s = over_floor(matt(Vec3::ONE));
    s.eye.y = 1.;
    (s.to_sun, s.sun) = (Vec3::Y, Vec3::ONE);
    let s = s.with(Mesh::default().block(vec3(0., 3., 0.), vec3(2., 0.1, 2.)), matt(Vec3::ZERO));
    let mut set = paths();
    near(average(&s, &set, 4), Vec3::ZERO, 0.);
    set.flags = 0;
    near(average(&s, &set, 4), Vec3::splat(1. / PI), 0.01);
}

#[test]
fn a_lamp_fades_with_the_square_of_its_distance() {
    let at = |y| {
        let mut s = over_floor(matt(Vec3::ONE));
        s.lamps.push(Lamp { pos: vec3(0., y, 0.), radius: 0., power: Vec3::splat(PI * 4.), pad: 0. });
        average(&s, &paths(), 8)
    };
    near(at(2.), Vec3::ONE, 0.01);
    near(at(4.), Vec3::splat(0.25), 0.01);
}

#[test]
fn a_town_of_lamps_adds_up_and_gets_calmer_with_more_candidates() {
    // 100 lamps of different colours: the sum is known, whichever of them are looked at.
    let mut s = over_floor(matt(Vec3::ONE));
    let mut want = Vec3::ZERO;
    for i in 0..100 {
        let (x, z) = ((i % 10) as f32 * 3. - 12.5, (i / 10) as f32 * 3. - 14.5);
        let (pos, power) = (vec3(x, 2. + (i % 3) as f32, z), vec3(1. + (i % 2) as f32, 1., 0.3 + (i % 5) as f32 * 0.2) * 3.);
        s.lamps.push(Lamp { pos, radius: 0.05, power, pad: 0. });
        want += power * pos.y / pos.length().powi(3) / PI;
    }
    let mut noise = vec![];
    for (lamp_candidates, frames) in [(1, 512), (8, 64), (32, 64), (100, 16)] {
        let set = TraceSettings { lamp_candidates, bounces: 0, ..paths() };
        near(average(&s, &set, frames), want, 0.02);
        let one = LAB.render(&s, &TraceSettings { rays: 1, ..set }, SIZE, 1);
        noise.push(one.iter().map(|c| (c.y - want.y).powi(2)).sum::<f32>() / one.len() as f32);
    }
    println!("noise with 1, 8, 32 and all: {noise:?}");
    assert!(noise[1] < noise[0] / 4. && noise[2] < noise[1] / 2., "{noise:?}");
}

#[test]
fn a_closed_room_sums_its_bounces() {
    // Inside a glowing box every bounce adds albedo times the one before: glow / (1 - albedo).
    let room = Material { glow: Vec3::splat(0.5), ..matt(Vec3::splat(0.5)) };
    let s = Scene::dark(vec3(0.1, 0.2, 0.3), Vec3::X).with(Mesh::default().block(Vec3::ZERO, Vec3::splat(2.)), room);
    let set = |bounces| TraceSettings { bounces, flags: 0, firefly: 0., ..paths() };
    near(average(&s, &set(0), 4), Vec3::splat(0.5), 0.01);
    near(average(&s, &set(1), 4), Vec3::splat(0.75), 0.01);
    near(average(&s, &set(16), 64), Vec3::ONE, 0.01);
    // The strength slider scales what bounces, not what is seen directly.
    near(average(&s, &TraceSettings { gi_strength: 0., ..set(8) }, 4), Vec3::splat(0.5), 0.01);
}

#[test]
fn a_mirror_shows_what_is_out_of_view() {
    // The camera looks down at a mirror; the green ceiling is behind it, where screen-space effects see nothing.
    let mut s = over_floor(Material { roughness: 0., metal: 1., ..matt(Vec3::ONE) });
    s.things.push((floor(), Material { glow: vec3(0., 1., 0.), ..matt(Vec3::ZERO) }, Mat4::from_translation(Vec3::Y * 9.)));
    near(average(&s, &paths(), 8), vec3(0., 1., 0.), 0.01);
    let c = average(&s, &TraceSettings { refl_strength: 0., ..paths() }, 8);
    near(c, Vec3::ZERO, 0.);
}

#[test]
fn occlusion_reaches_as_far_as_it_is_told() {
    let s = over_floor(matt(Vec3::ONE)).sky(Vec3::ONE).with(Mesh::default().block(vec3(0., 13., 0.), vec3(500., 1., 500.)), matt(Vec3::ZERO));
    let set = |ao_distance| TraceSettings { flags: FLAG_AMBIENT, bounces: 0, ao_distance, ..paths() };
    near(average(&s, &set(2.), 4), Vec3::ONE, 0.01);
    near(average(&s, &set(5000.), 4), Vec3::ZERO, 0.);
}

#[test]
fn stretched_things_are_lit_by_their_real_shape() {
    // A slope of 45 degrees made by squashing a steeper one.
    let slope = Mesh::default().quad(Vec3::ZERO, vec3(1., 2., 0.) * 9., Vec3::NEG_Z * 9.);
    let mut s = Scene::dark(vec3(0., 5., 0.), Vec3::ZERO);
    (s.tan, s.to_sun, s.sun) = (0.01, Vec3::Y, Vec3::splat(PI));
    s.things.push((slope, matt(Vec3::ONE), Mat4::from_scale(vec3(1., 0.5, 1.))));
    near(average(&s, &TraceSettings { bounces: 0, flags: 0, ..paths() }, 8), Vec3::splat(0.5f32.sqrt()), 0.01);
}

#[test]
fn far_from_the_origin_nothing_shades_itself() {
    let far = vec3(6000., 100., -4000.);
    let mut s = Scene::dark(far + vec3(3., 4., 0.), far).with(Mesh::default().ball(far, 1.), matt(Vec3::ONE));
    (s.tan, s.to_sun, s.sun) = (0.1, vec3(3., 4., 0.), Vec3::splat(PI));
    let near_origin = {
        let mut s = Scene::dark(vec3(3., 4., 0.), Vec3::ZERO).with(Mesh::default().ball(Vec3::ZERO, 1.), matt(Vec3::ONE));
        (s.tan, s.to_sun, s.sun) = (0.1, vec3(3., 4., 0.), Vec3::splat(PI));
        average(&s, &paths(), 16)
    };
    near(average(&s, &paths(), 16), near_origin, 0.02);
}

#[test]
fn translates_for_both_apis() {
    for code in [TRACE, DENOISE] {
        let (spv, hlsl) = translate(code);
        assert_eq!(spv[0], 0x0723_0203);
        assert_eq!(hlsl.contains("RayQuery"), code == TRACE);
    }
}
