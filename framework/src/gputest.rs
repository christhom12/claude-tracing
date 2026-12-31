//! The graphics test: does ray tracing work on this card and device, are its answers right, and how fast is each preset?
//! It draws a made-up scene into memory of its own, so the game's picture isn't touched. One small step per frame, each far
//! shorter than the two seconds after which Windows takes a card for hung.
use crate::render::{Mesh, Renderer, Scene, Target, World, matt, pond, yard};
use crate::settings::{self, FLAG_CAUSTICS, FLAG_WATER, PRESETS, TraceSettings};
use glam::{Vec3, vec3};
use std::time::Instant;

/// A preset whose frame would take longer than this isn't run at full size.
const LONGEST_MS: f32 = 250.0;
const FRAMES: u32 = 16;

/// What is run for its speed, here and in the safe test: each preset, and water, which no preset switches on.
pub const PARTS: usize = PRESETS_LEN + 1;
const PRESETS_LEN: usize = 4;
pub fn part(i: usize) -> (&'static str, TraceSettings, Scene) {
    match PRESETS.get(i) {
        Some(p) => (p.name, of_preset(i), yard()),
        None => {
            let p = of_preset(1);
            ("Balanced, water, caustics", TraceSettings { flags: p.flags | FLAG_WATER | FLAG_CAUSTICS, ..p }, pond())
        }
    }
}

enum Step {
    Right(usize),
    /// Which preset, and how many frames of it are done.
    Speed(usize, u32),
    Done,
}
pub struct Test {
    step: Step,
    size: (u32, u32),
    running: Option<(World, Target, TraceSettings, Scene, f32)>,
    pub report: String,
    pub passed: bool,
    /// Milliseconds a frame for each preset; none for those too slow to run.
    pub speeds: Vec<Option<f32>>,
}

/// Scenes with an answer known on paper.
fn known(i: usize) -> Option<(&'static str, Scene, Vec3)> {
    let floor = || Mesh::default().quad(Vec3::ZERO, Vec3::Z * 50., Vec3::X * 50.);
    let above = || Scene { tan: 0.01, ..Scene::dark(vec3(0., 5., 0.), Vec3::ZERO) };
    Some(match i {
        0 => ("a white ball in white light can't be seen", Scene::dark(vec3(0., 0., 4.), Vec3::ZERO).with(Mesh::default().ball(Vec3::ZERO, 1.), matt(Vec3::ONE)).sky(Vec3::ONE), Vec3::ONE),
        1 => {
            // Lit at 45 degrees, and in the shadow of a roof.
            let s = above().with(floor(), matt(vec3(0.5, 0.3, 0.1)));
            ("sunlight on the ground", Scene { to_sun: vec3(1., 1., 0.), sun: Vec3::splat(std::f32::consts::PI), ..s }, vec3(0.5, 0.3, 0.1) * 0.5f32.sqrt())
        }
        2 => {
            let s = above().with(floor(), matt(Vec3::ONE)).with(Mesh::default().block(vec3(5., 5., 0.), Vec3::ONE), matt(Vec3::ONE));
            ("shadow under a block", Scene { to_sun: vec3(1., 1., 0.), sun: Vec3::splat(std::f32::consts::PI), ..s }, Vec3::ZERO)
        }
        _ => return None,
    })
}

impl Test {
    /// `size`: of the traced light, so half the screen for a render scale of 50 %.
    pub fn new(size: (u32, u32), card: &str) -> Self {
        let report = format!("Claude Tracing {} graphics test\nCard: {card}\nTraced light: {} x {}, one made-up scene with each preset\n", env!("CARGO_PKG_VERSION"), size.0, size.1);
        Self { step: Step::Right(0), size, running: None, report, passed: true, speeds: vec![] }
    }
    fn say(&mut self, line: String) {
        self.report += &line;
        self.report.push('\n');
    }
    pub fn done(&self) -> bool {
        matches!(self.step, Step::Done)
    }
    pub fn progress(&self) -> f32 {
        match self.step {
            Step::Right(i) => i as f32 * 0.05,
            Step::Speed(p, n) => 0.15 + 0.85 * (p as f32 + n as f32 / FRAMES as f32) / PARTS as f32,
            Step::Done => 1.0,
        }
    }

    /// Call once per frame until `done`.
    pub fn step(&mut self, r: &Renderer) {
        self.step = match self.step {
            Step::Right(i) => match known(i) {
                Some((name, scene, want)) => {
                    // Perfectly matt surfaces, as the answers assume.
                    let set = TraceSettings { refl_roughness: 0.99, bounces: if i == 0 { 4 } else { 0 }, sun_cos: 1.0, ..of_preset(3) };
                    let p = r.render(&scene, &set, (32, 32), 8);
                    let got = p.iter().sum::<Vec3>() / p.len().max(1) as f32;
                    let ok = !p.is_empty() && got.is_finite() && (got - want).abs().max_element() < 0.02;
                    self.passed &= ok;
                    self.say(format!("{} {name}: {:.3} {:.3} {:.3}, should be {:.3} {:.3} {:.3}", if ok { "[right]" } else { "[WRONG]" }, got.x, got.y, got.z, want.x, want.y, want.z));
                    Step::Right(i + 1)
                }
                None => Step::Speed(0, 0),
            },
            Step::Speed(p, _) if p >= PARTS => {
                self.say(format!("Result: {}", if self.passed { "ray tracing works on this device" } else { "FAILED, see above" }));
                Step::Done
            }
            Step::Speed(p, 0) => self.begin(r, p),
            Step::Speed(p, n) => self.measure(r, p, n),
            Step::Done => Step::Done,
        };
    }

    /// A sixteenth of the pixels first: that says how long the whole would take.
    fn begin(&mut self, r: &Renderer, p: usize) -> Step {
        let (name, set, scene) = part(p);
        let world = r.world(&scene);
        let mut small = r.target((self.size.0 / 4).max(1), (self.size.1 / 4).max(1), true);
        let time = |t: &mut Target| {
            let from = Instant::now();
            r.frame(&world, &scene, &set, t, true);
            r.wait();
            from.elapsed().as_secs_f32() * 1000.0
        };
        time(&mut small);
        let guess = time(&mut small).min(time(&mut small)) * 16.0;
        if guess > LONGEST_MS {
            self.say(format!("{name:<26} about {guess:.0} ms a frame, too slow to run whole"));
            self.speeds.push(None);
            return Step::Speed(p + 1, 0);
        }
        self.running = Some((world, r.target(self.size.0, self.size.1, true), set, scene, 0.0));
        Step::Speed(p, 1)
    }
    fn measure(&mut self, r: &Renderer, p: usize, n: u32) -> Step {
        let Some((world, target, set, scene, sum)) = &mut self.running else { return Step::Speed(p + 1, 0) };
        // The camera moves, as in a game: a still picture would flatter the denoiser.
        scene.eye.x += 0.03;
        let from = Instant::now();
        r.frame(world, scene, set, target, true);
        r.wait();
        if n > 2 {
            *sum += from.elapsed().as_secs_f32() * 1000.0;
        }
        if n < FRAMES {
            return Step::Speed(p, n + 1);
        }
        let ms = *sum / (FRAMES - 2) as f32;
        let whole = r.read(target).iter().all(|c| c.is_finite() && c.min_element() >= 0.0);
        self.running = None;
        self.passed &= whole;
        self.speeds.push(whole.then_some(ms));
        self.say(format!("{:<26} {ms:7.2} ms a frame with the built-in denoiser, {} MB{}", part(p).0, Target::bytes(self.size, true) >> 20, if whole { "" } else { ", BROKEN PIXELS" }));
        Step::Speed(p + 1, 0)
    }
}
fn of_preset(i: usize) -> TraceSettings {
    settings::trace_settings(|id| settings::preset_value(&PRESETS[i], id))
}

#[cfg(test)]
mod tests {
    #[test]
    fn every_preset_is_a_part() {
        assert_eq!(super::PRESETS_LEN, super::PRESETS.len());
        assert!((0..super::PARTS).all(|i| super::part(i).2.things.len() > 2));
    }
}
