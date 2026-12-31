//! The way back into a game's picture. A made-up game lights its scene as games do: sun, shadows, and sky light that is
//! the same everywhere. With the traced light on top the picture must become what a full path tracer gives, whatever the
//! colours of things are, and stay exactly as it was where the traced world has nothing to say.
use claude_tracing::compose::{Composer, How, Show, Transfer};
use claude_tracing::settings::{FLAG_ADDED, FLAG_AMBIENT, TraceSettings};
use glam::{Vec3, vec3};
use half::f16;
use lab::*;
use std::sync::LazyLock;
use wgpu::{TextureFormat as F, TextureUsages as T};

static LAB: LazyLock<Lab> = LazyLock::new(Lab::new);
const SIZE: (u32, u32) = (240, 160);

/// Walls around a yard, with colours from dark to light: occlusion in the corners, coloured light from the wall.
fn scene() -> Scene {
    let mut s = Scene::dark(vec3(0.5, 3.0, 8.0), vec3(0.0, 0.9, 0.0));
    (s.to_sun, s.sun, s.sky, s.horizon) = (vec3(0.5, 0.75, 0.45), Vec3::splat(3.0), vec3(0.35, 0.55, 0.95), Vec3::splat(0.7));
    s.with(Mesh::default().quad(Vec3::ZERO, vec3(0., 0., 30.), vec3(30., 0., 0.)), matt(vec3(0.35, 0.3, 0.25)))
        .with(Mesh::default().block(vec3(-3.0, 1.5, 0.0), vec3(0.2, 1.5, 3.0)), matt(vec3(0.75, 0.15, 0.1)))
        .with(Mesh::default().block(vec3(0.0, 1.5, -3.0), vec3(3.2, 1.5, 0.2)), matt(vec3(0.7, 0.7, 0.65)))
        .with(Mesh::default().block(vec3(0.5, 0.6, 0.0), vec3(0.6, 0.6, 0.6)), matt(vec3(0.1, 0.25, 0.1)))
        .with(Mesh::default().ball(vec3(-1.6, 0.7, 0.6), 0.7), matt(vec3(0.6, 0.6, 0.6)))
}
fn average(s: &Scene, set: &TraceSettings, frames: u32) -> Vec<Vec3> {
    LAB.render(s, set, SIZE, frames)
}
/// As a game has it: no bounces, and the sky's light as if nothing stood in its way.
fn games_own(s: &Scene, frames: u32) -> Vec<Vec3> {
    average(s, &TraceSettings { rays: 4, bounces: 0, flags: preset("Balanced").flags | FLAG_AMBIENT, ao_distance: 1e-3, firefly: 0.0, refl_roughness: 0.0, ..preset("Balanced") }, frames)
}
const NEAR: f32 = 0.1;
/// The game's depth: reversed, without an end.
fn depth(s: &Scene) -> Vec<f32> {
    let v = s.seen(SIZE.0 as f32 / SIZE.1 as f32);
    let mut t = LAB.target(SIZE.0, SIZE.1, true);
    LAB.frame(&LAB.world(s), s, &preset("Light"), &mut t, true);
    LAB.read_distance(&t).iter().enumerate().map(|(i, d)| {
        let p = [(i as u32 % SIZE.0) as f32, (i as u32 / SIZE.0) as f32];
        let ray = v.forward + v.right * ((p[0] + 0.5) / SIZE.0 as f32 * 2.0 - 1.0) - v.up * ((p[1] + 0.5) / SIZE.1 as f32 * 2.0 - 1.0);
        if *d > 0.0 { NEAR * ray.length() / d } else { 0.0 }
    }).collect()
}
fn texture(format: F, bytes: &[u8], usage: T) -> wgpu::Texture {
    let size = wgpu::Extent3d { width: SIZE.0, height: SIZE.1, depth_or_array_layers: 1 };
    let t = LAB.device.create_texture(&wgpu::TextureDescriptor { label: None, size, mip_level_count: 1, sample_count: 1, dimension: wgpu::TextureDimension::D2, format, usage: usage | T::COPY_DST | T::COPY_SRC, view_formats: &[], texture_binding_view_dimension: None });
    LAB.queue.write_texture(t.as_image_copy(), bytes, wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(bytes.len() as u32 / SIZE.1), rows_per_image: None }, size);
    t
}
fn halves(p: &[Vec3]) -> Vec<u8> {
    p.iter().flat_map(|c| c.extend(1.0).to_array()).flat_map(|v| f16::from_f32(v).to_le_bytes()).collect()
}
fn from_halves(b: &[u8]) -> Vec<Vec3> {
    b.chunks_exact(8).map(|p| Vec3::from_array([0, 2, 4].map(|i| f16::from_le_bytes([p[i], p[i + 1]]).to_f32()))).collect()
}
/// The game's `picture` with the light of `world` on top, and how much of it matched. `scale`: of the traced light.
fn composed(world: &Scene, seen: &Scene, picture: &[Vec3], how: impl Fn(&mut How), scale: u32, frames: u32) -> (Vec<Vec3>, f32) {
    let color = texture(F::Rgba16Float, &halves(picture), T::RENDER_ATTACHMENT);
    let far = texture(F::R32Float, bytemuck::cast_slice(&depth(seen)), T::TEXTURE_BINDING);
    let set = TraceSettings { rays: 2, bounces: 4, flags: preset("Path tracing").flags | FLAG_ADDED, refl_roughness: 0.0, ..preset("Path tracing") };
    let (w, mut t) = (LAB.world(world), LAB.target(SIZE.0 / scale, SIZE.1 / scale, true));
    for _ in 0..frames {
        LAB.frame(&w, world, &set, &mut t, true);
        LAB.wait();
    }
    let mut h = How { show: Show::On, transfer: Transfer::Light, strength: 1.0, sky: [world.sky, world.horizon], depth: [0.0, NEAR, 1.0] };
    how(&mut h);
    let mut c = Composer::new(&LAB);
    let run = |c: &mut Composer, onto: &wgpu::Texture| {
        let mut e = LAB.device.create_command_encoder(&Default::default());
        assert!(c.run(&LAB, &mut e, &t, &seen.seen(SIZE.0 as f32 / SIZE.1 as f32), onto, &far, &h));
        LAB.queue.submit([e.finish()]);
        c.submitted();
        LAB.wait();
    };
    run(&mut c, &color);
    let out = LAB.read_texture(&color, 8);
    run(&mut c, &color); // the count comes with the next frame
    assert_eq!(LAB.fault(), None);
    (from_halves(&out), c.matches.expect("a count"))
}
fn error(a: &[Vec3], b: &[Vec3]) -> f32 {
    a.iter().zip(b).map(|(a, b)| (*a - *b).abs().element_sum()).sum::<f32>() / a.iter().map(|a| a.element_sum()).sum::<f32>()
}
fn save(name: &str, p: &[Vec3]) {
    if let Ok(dir) = std::env::var("LAB_OUT") {
        let b: Vec<u8> = p.iter().flat_map(|c| c.to_array()).map(|v| (v.max(0.0).powf(1.0 / 2.2) * 255.0).min(255.0) as u8).collect();
        image::save_buffer(format!("{dir}/{name}.png"), &b, SIZE.0, SIZE.1, image::ColorType::Rgb8).unwrap();
    }
}

#[test]
fn the_games_picture_becomes_the_true_one() {
    let s = scene();
    let own = games_own(&s, 24);
    let truth = average(&s, &TraceSettings { rays: 8, bounces: 4, firefly: 0.0, refl_roughness: 0.0, ..preset("Path tracing") }, 48);
    let (whole, matched) = composed(&s, &s, &own, |_| (), 1, 24);
    let (half, matched_half) = composed(&s, &s, &own, |_| (), 2, 24);
    let (before, after, after_half) = (error(&truth, &own), error(&truth, &whole), error(&truth, &half));
    println!("off by {:.1} % as the game has it, {:.1} % with the traced light, {:.1} % with it at half resolution; matched {:.1} % and {:.1} %",
        before * 100.0, after * 100.0, after_half * 100.0, matched * 100.0, matched_half * 100.0);
    ["game", "traced", "half", "truth"].iter().zip([&own, &whole, &half, &truth]).for_each(|(n, p)| save(n, p));
    assert!(matched > 0.99 && matched_half > 0.97, "{matched} {matched_half}");
    assert!(after < before * 0.25 && after_half < before * 0.3, "{before} {after} {after_half}");
}

/// Open ground under the sky is what games light correctly already: there the picture must not change.
#[test]
fn what_is_right_already_stays() {
    let mut s = scene();
    s.things.truncate(1);
    let own = games_own(&s, 24);
    let (after, _) = composed(&s, &s, &own, |_| (), 2, 16);
    let d = error(&own, &after);
    println!("open ground changes by {:.2} %", d * 100.0);
    assert!(d < 0.01, "{d}");
}

/// Something the world for rays doesn't have, as people before their poses are known: left as it is.
#[test]
fn what_rays_dont_know_is_left_alone() {
    let (s, mut less) = (scene(), scene());
    less.things.pop(); // the ball
    let own = games_own(&s, 4);
    let (after, matched) = composed(&less, &s, &own, |_| (), 2, 6);
    let far = depth(&s);
    let (with, without) = (depth(&less), far);
    let (mut ball, mut same) = (0, 0);
    for i in 0..own.len() {
        if (with[i] - without[i]).abs() > 0.1 * without[i] {
            ball += 1;
            same += ((own[i] - after[i]).abs().max_element() < 2e-3 * own[i].max_element().max(0.01)) as u32;
        }
    }
    println!("{same} of the ball's {ball} pixels unchanged; matched {:.1} %", matched * 100.0);
    assert!(ball > 500 && same as f32 > 0.97 * ball as f32 && matched < 0.99);
}

#[test]
fn strength_and_views() {
    let s = scene();
    let own = games_own(&s, 4);
    let run = |how: &dyn Fn(&mut How)| composed(&s, &s, &own, how, 2, 6).0;
    let off = run(&|h| h.strength = 0.0);
    assert!(error(&own, &off) < 1e-3, "strength 0 changes nothing");
    let (on, split) = (run(&|_| ()), run(&|h| h.show = Show::Split));
    let (left, right): (Vec<_>, Vec<_>) = (0..own.len()).partition(|i| i % (SIZE.0 as usize) < SIZE.0 as usize / 2);
    let of = |p: &[Vec3], i: &[usize]| i.iter().map(|&i| p[i]).collect::<Vec<_>>();
    assert!(error(&of(&own, &left), &of(&split, &left)) < 1e-3 && error(&of(&on, &right), &of(&split, &right)) < 1e-3);
    // The same light through sRGB and PQ numbers gives the same picture.
    let coded = |f: &dyn Fn(f32) -> f32, back: &dyn Fn(f32) -> f32, transfer| {
        let scaled: Vec<_> = own.iter().map(|c| Vec3::from_array(c.to_array().map(|v| f(v * 0.1)))).collect();
        let out = composed(&s, &s, &scaled, |h| h.transfer = transfer, 2, 6).0;
        out.iter().map(|c| Vec3::from_array(c.to_array().map(|v| back(v) * 10.0))).collect::<Vec<_>>()
    };
    let srgb = coded(&|v| if v <= 0.0031308 { v * 12.92 } else { 1.055 * v.powf(1.0 / 2.4) - 0.055 }, &|v| if v <= 0.04045 { v / 12.92 } else { ((v + 0.055) / 1.055).powf(2.4) }, Transfer::Srgb);
    let (m1, m2, c1, c2, c3) = (0.1593017578125f64, 78.84375f64, 0.8359375f64, 18.8515625f64, 18.6875f64);
    let pq = coded(&|v| { let p = (v.max(0.0) as f64).powf(m1); ((c1 + c2 * p) / (1.0 + c3 * p)).powf(m2) as f32 }, &|v| { let p = (v as f64).powf(1.0 / m2); ((p - c1).max(0.0) / (c2 - c3 * p)).powf(1.0 / m1) as f32 }, Transfer::Pq);
    println!("sRGB {:.2} %, PQ {:.2} %", error(&on, &srgb) * 100.0, error(&on, &pq) * 100.0);
    assert!(error(&on, &srgb) < 0.01 && error(&on, &pq) < 0.02);
    let (spv, hlsl) = translate(claude_tracing::compose::COMPOSE);
    assert!(!spv.is_empty() && !hlsl.is_empty());
}
