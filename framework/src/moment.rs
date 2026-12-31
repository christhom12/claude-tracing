//! What the game is showing right now: play, a cutscene, or a flat screen such as the map, the journal, a menu or loading.
//!
//! Three rules. Tracing pauses when there is no world in the picture, and comes back by itself. The denoiser forgets at
//! every cut of the camera, so that a cutscene's shots don't smear into each other. And the HUD is never touched, since
//! light goes into the game's lighting, which comes before it.
//! Only what a frame is made of is looked at, no game's screens are known by name. The numbers that differ from game to
//! game are in `Signs`, for the profile.

/// What a frame was made of, from the draws of its scene pass and the camera.
#[derive(Clone, Copy, Debug, Default)]
pub struct Facts {
    pub camera: Option<View>,
    /// Triangles drawn with depth at the game's render resolution.
    pub scene_triangles: u64,
}
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct View {
    pub eye: [f32; 3],
    pub forward: [f32; 3],
    /// Vertical view in degrees.
    pub fov: f32,
}

#[derive(Clone, Copy, Debug)]
pub struct Signs {
    /// Fewer triangles than this isn't a world: an object turning in a menu, a map on a table.
    pub triangles: u64,
    /// Metres and degrees the camera can move within one frame of play. More is a cut.
    pub metres: f32,
    pub degrees: f32,
    /// Frames that a change of screen must last, so one odd frame doesn't make the light flicker.
    pub settle: u32,
}
impl Default for Signs {
    fn default() -> Self {
        Self { triangles: 20_000, metres: 4.0, degrees: 25.0, settle: 3 }
    }
}

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Order {
    /// The game's own picture, untouched.
    Pause,
    /// Trace, with nothing remembered: after a pause, or a cut.
    Fresh,
    Go,
}

#[derive(Default)]
pub struct Moment {
    running: bool,
    /// Frames in a row that speak against `running`.
    doubt: u32,
    before: Option<View>,
}
impl Moment {
    pub fn frame(&mut self, f: &Facts, s: &Signs) -> Order {
        let world = f.camera.filter(|_| f.scene_triangles >= s.triangles);
        let before = std::mem::replace(&mut self.before, world);
        self.doubt = if world.is_some() == self.running { 0 } else { self.doubt + 1 };
        if self.doubt >= s.settle {
            (self.running, self.doubt) = (!self.running, 0);
            if self.running {
                return Order::Fresh;
            }
        }
        match (self.running, world) {
            (true, Some(now)) if before.is_some_and(|b| !is_cut(&b, &now, s)) => Order::Go,
            (true, Some(_)) => Order::Fresh,
            // Without a camera there is nothing to trace from, whatever the last frames were.
            _ => Order::Pause,
        }
    }
}

fn is_cut(a: &View, b: &View, s: &Signs) -> bool {
    let moved = (0..3).map(|i| (a.eye[i] - b.eye[i]).powi(2)).sum::<f32>().sqrt();
    let turned = (0..3).map(|i| a.forward[i] * b.forward[i]).sum::<f32>().clamp(-1.0, 1.0).acos().to_degrees();
    // A scope zooms in at once. The world stays the same, but nothing of the old picture fits the new one.
    let zoomed = a.fov.max(b.fov) > a.fov.min(b.fov) * 1.3;
    moved > s.metres || turned > s.degrees || zoomed
}

#[cfg(test)]
mod tests {
    use super::*;
    use Order::*;

    fn play(x: f32) -> Facts {
        Facts { camera: Some(View { eye: [x, 2., 0.], forward: [0., 0., 1.], fov: 50. }), scene_triangles: 3_000_000 }
    }
    /// Orders with how often each was given in a row.
    fn run(m: &mut Moment, frames: impl IntoIterator<Item = Facts>) -> Vec<(Order, u32)> {
        let mut out: Vec<(Order, u32)> = vec![];
        for f in frames {
            let o = m.frame(&f, &Signs::default());
            match out.last_mut() {
                Some(l) if l.0 == o => l.1 += 1,
                _ => out.push((o, 1)),
            }
        }
        out
    }
    fn playing() -> Moment {
        let mut m = Moment::default();
        run(&mut m, (0..10).map(|_| play(0.)));
        m
    }

    #[test]
    fn a_ride_is_never_interrupted() {
        // 20 m/s on a horse at 30 frames, turning the camera quickly all the while.
        let ride = (0..200).map(|i| {
            let a = (i as f32 * 8.).to_radians();
            Facts { camera: Some(View { eye: [i as f32 * 0.67, 2., 0.], forward: [a.sin(), 0., a.cos()], fov: 50. }), scene_triangles: 3_000_000 }
        });
        assert_eq!(run(&mut Moment::default(), ride), [(Pause, 2), (Fresh, 1), (Go, 197)]);
    }
    #[test]
    fn every_cut_of_a_cutscene_starts_fresh() {
        let shots = (0..60).map(|i| play((i / 20) as f32 * 30.));
        assert_eq!(run(&mut playing(), shots), [(Go, 20), (Fresh, 1), (Go, 19), (Fresh, 1), (Go, 19)]);
    }
    #[test]
    fn a_map_or_journal_pauses_and_play_comes_back_by_itself() {
        let map = Facts { camera: None, scene_triangles: 0 };
        // A menu with one turning object: a camera and depth, but no world.
        let satchel = Facts { scene_triangles: 4_000, ..play(0.) };
        let frames = [play(0.); 5].into_iter().chain([map; 30]).chain([satchel; 30]).chain([play(0.); 5]);
        assert_eq!(run(&mut playing(), frames), [(Go, 5), (Pause, 62), (Fresh, 1), (Go, 2)]);
    }
    #[test]
    fn a_paused_world_behind_a_menu_keeps_its_light() {
        // The pause menu over a still world: nothing about the world changed, so its light mustn't either.
        assert_eq!(run(&mut playing(), [play(0.); 100]), [(Go, 100)]);
    }
    #[test]
    fn one_odd_frame_does_not_switch_off_for_longer() {
        let frames = [play(0.), Facts::default(), play(0.), play(0.)];
        assert_eq!(run(&mut playing(), frames), [(Go, 1), (Pause, 1), (Fresh, 1), (Go, 1)]);
    }
    #[test]
    fn a_scope_starts_fresh() {
        let mut zoom = play(0.);
        zoom.camera.as_mut().unwrap().fov = 12.;
        assert_eq!(run(&mut playing(), [play(0.), zoom, zoom]), [(Go, 1), (Fresh, 1), (Go, 1)]);
    }
}
