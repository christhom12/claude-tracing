//! `cargo run --release -p lab -- [folder]`: a picture of the test yard with each preset, and the translated shaders.
use lab::*;

fn main() {
    let dir = std::path::PathBuf::from(std::env::args().nth(1).unwrap_or("out".into()));
    std::fs::create_dir_all(&dir).unwrap();
    for (name, code) in [("trace", TRACE), ("denoise", DENOISE)] {
        let (spv, hlsl) = translate(code);
        std::fs::write(dir.join(format!("{name}.spv")), bytemuck::cast_slice(&spv)).unwrap();
        std::fs::write(dir.join(format!("{name}.hlsl")), hlsl).unwrap();
    }
    let lab = Lab::new();
    println!("Card: {}", lab.card);
    let (w, h) = (640, 360);
    if std::env::args().nth(2).is_some_and(|a| a == "denoiser") {
        return denoiser(&lab, (w, h), &dir);
    }
    if std::env::args().nth(2).is_some_and(|a| a == "water") {
        return water(&lab, (w, h), &dir);
    }
    let mut sheet = image::RgbImage::new(w * 2, h * 2);
    for (i, p) in claude_tracing::settings::PRESETS.iter().enumerate() {
        let t = std::time::Instant::now();
        let picture = lab.render(&yard(), &preset(p.name), (w, h), 64);
        println!("{}: {:.1} s", p.name, t.elapsed().as_secs_f32());
        for (n, c) in picture.iter().enumerate() {
            sheet.put_pixel(n as u32 % w + (i as u32 % 2) * w, n as u32 / w + (i as u32 / 2) * h, colour(*c));
        }
    }
    sheet.save(dir.join("presets.png")).unwrap();
}

fn colour(c: glam::Vec3) -> image::Rgb<u8> {
    image::Rgb(c.to_array().map(|v| ((v / (v + 0.8) * 1.15).clamp(0., 1.).powf(1. / 2.2) * 255.) as u8))
}
/// One ray per pixel, the same denoised, denoised while the camera moves, and 256 rays per pixel.
fn denoiser(lab: &Lab, (w, h): (u32, u32), dir: &std::path::Path) {
    let set = claude_tracing::settings::TraceSettings { rays: 1, ..preset("Balanced") };
    let mut s = yard();
    let (world, mut still, mut moving, mut truth) = (lab.world(&s), lab.target(w, h, true), lab.target(w, h, true), lab.target(w, h, false));
    (0..32).for_each(|_| drop(lab.frame(&world, &s, &set, &mut still, true)));
    let end = s.eye;
    for i in (0..24).rev() {
        s.eye = end - glam::vec3(0.05, 0., -0.02) * i as f32;
        lab.frame(&world, &s, &set, &mut moving, true);
    }
    (0..256).for_each(|_| {
        lab.frame(&world, &s, &set, &mut truth, false);
        lab.wait();
    });
    let mut sheet = image::RgbImage::new(w * 2, h * 2);
    for (i, picture) in [lab.read_traced(&still), lab.read(&still), lab.read(&moving), lab.read(&truth)].iter().enumerate() {
        for (n, c) in picture.iter().enumerate() {
            sheet.put_pixel(n as u32 % w + (i as u32 % 2) * w, n as u32 / w + (i as u32 / 2) * h, colour(*c));
        }
    }
    sheet.save(dir.join("denoiser.png")).unwrap();
}
/// The pond without real water, with it, with caustics too, and that denoised from one ray per pixel.
fn water(lab: &Lab, (w, h): (u32, u32), dir: &std::path::Path) {
    use claude_tracing::settings::{FLAG_CAUSTICS, FLAG_WATER, TraceSettings};
    let (p, s) = (TraceSettings { rays: 1, ..preset("Balanced") }, pond());
    let with = |f| TraceSettings { flags: p.flags | f, caustics_range: 8., ..p };
    let world = lab.world(&s);
    let mut sheet = image::RgbImage::new(w * 2, h * 2);
    for (i, (set, frames, denoise)) in [(with(0), 12, false), (with(FLAG_WATER), 12, false), (with(FLAG_WATER | FLAG_CAUSTICS), 12, false), (with(FLAG_WATER | FLAG_CAUSTICS), 12, true)].into_iter().enumerate() {
        let mut t = lab.target(w, h, denoise);
        for _ in 0..frames {
            lab.frame(&world, &s, &set, &mut t, denoise);
            lab.wait();
        }
        for (n, c) in lab.read(&t).iter().enumerate() {
            sheet.put_pixel(n as u32 % w + (i as u32 % 2) * w, n as u32 / w + (i as u32 / 2) * h, colour(*c));
        }
    }
    sheet.save(dir.join("water.png")).unwrap();
}
