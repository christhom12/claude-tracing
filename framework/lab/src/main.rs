//! `cargo run --release -p lab -- [folder]`: a picture of the test yard with each preset, and the translated shaders.
use glam::{Mat4, Vec3, vec3};
use lab::*;

/// A made-up yard with a bit of everything: dry and wet ground, a puddle, painted and metal things, an open shed, a lamp.
fn yard() -> Scene {
    let ground = |r| Material { roughness: r, ..matt(vec3(0.30, 0.21, 0.14)) };
    let mut s = Scene::dark(vec3(-7.5, 3.2, 9.5), vec3(0.3, 1.1, -0.5))
        .with(Mesh::default().quad(vec3(0., 0., 0.), Vec3::Z * 60., Vec3::X * 60.), ground(0.95))
        .with(Mesh::default().quad(vec3(-3.2, 0.01, 4.2), Vec3::Z * 1.7, Vec3::X * 2.6), ground(0.22)) // wet mud
        .with(Mesh::default().quad(vec3(1.6, 0.02, 4.0), Vec3::Z * 1.4, Vec3::X * 1.6), Material { roughness: 0.03, ..matt(vec3(0.02, 0.03, 0.03)) }) // puddle
        .with(Mesh::default().block(vec3(-2.6, 1.5, -2.), vec3(0.1, 1.5, 2.)), matt(vec3(0.75, 0.10, 0.07))) // the shed: red wall, pale back, roof
        .with(Mesh::default().block(vec3(0., 1.5, -4.), vec3(2.7, 1.5, 0.1)), matt(vec3(0.75, 0.72, 0.65)))
        .with(Mesh::default().block(vec3(2.6, 1.5, -2.), vec3(0.1, 1.5, 2.)), matt(vec3(0.12, 0.35, 0.60)))
        .with(Mesh::default().block(vec3(0., 3.1, -2.), vec3(2.9, 0.1, 2.3)), matt(vec3(0.45, 0.33, 0.22)))
        .with(Mesh::default().ball(vec3(-0.9, 0.7, -1.6), 0.7), matt(vec3(0.8, 0.8, 0.78)))
        .with(Mesh::default().ball(vec3(4.3, 0.8, 0.6), 0.8), Material { roughness: 0.12, metal: 1.0, ..matt(vec3(0.95, 0.70, 0.42)) })
        .with(Mesh::default().ball(vec3(1.3, 1.9, -2.2), 0.16), Material { glow: vec3(14., 8., 3.), ..matt(Vec3::ZERO) });
    let post = Mesh::default().block(Vec3::ZERO, Vec3::ONE);
    for i in 0..5 {
        s.things.push((post.clone(), matt(vec3(0.42, 0.30, 0.2)), Mat4::from_translation(vec3(4.2 + i as f32 * 1.4, 0.7, -3.4)) * Mat4::from_scale(vec3(0.08, 0.7, 0.08))));
    }
    s.lamps.push(Lamp { pos: vec3(1.3, 1.9, -2.2), radius: 0.2, power: vec3(5., 2.8, 1.1), pad: 0. });
    (s.to_sun, s.sun, s.sky, s.horizon) = (vec3(-0.75, 0.5, 0.55), vec3(7.5, 5.8, 4.0), vec3(0.22, 0.38, 0.75), vec3(0.85, 0.75, 0.65));
    s
}

fn main() {
    let dir = std::path::PathBuf::from(std::env::args().nth(1).unwrap_or("out".into()));
    std::fs::create_dir_all(&dir).unwrap();
    let (spv, hlsl) = translate();
    std::fs::write(dir.join("trace.spv"), bytemuck::cast_slice(&spv)).unwrap();
    std::fs::write(dir.join("trace.hlsl"), hlsl).unwrap();
    let lab = Lab::new();
    println!("Card: {}", lab.card);
    let (w, h) = (640, 360);
    let mut sheet = image::RgbImage::new(w * 2, h * 2);
    for (i, p) in claude_tracing::settings::PRESETS.iter().enumerate() {
        let t = std::time::Instant::now();
        let picture = lab.render(&yard(), &preset(p.name), (w, h), 64);
        println!("{}: {:.1} s", p.name, t.elapsed().as_secs_f32());
        for (n, c) in picture.iter().enumerate() {
            let c = c.to_array().map(|v| ((v / (v + 0.8) * 1.15).clamp(0., 1.).powf(1. / 2.2) * 255.) as u8);
            sheet.put_pixel(n as u32 % w + (i as u32 % 2) * w, n as u32 / w + (i as u32 / 2) * h, image::Rgb(c));
        }
    }
    sheet.save(dir.join("presets.png")).unwrap();
}
