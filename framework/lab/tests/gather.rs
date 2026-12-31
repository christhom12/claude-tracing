//! The world taken from a game's own buffers. The test plays the game: its meshes lie in big shared buffers, written in
//! the many ways games do, and the renderer only gets the raw handles. The light must be the same as with the same scene
//! handed over directly.
use claude_tracing::capture::MeshKey;
use claude_tracing::gather::{Format, Gather};
use glam::{Mat4, Quat, Vec3, vec3};
use lab::{*, game::{Game, Written, error, raw}};
use std::sync::LazyLock;

static LAB: LazyLock<Lab> = LazyLock::new(Lab::new);

/// Frames until everything is there and compacted.
fn settle(g: &mut Gather, things: &[(MeshKey, Mat4, Material)]) -> u32 {
    for frame in 1..200 {
        unsafe { g.frame(&LAB, things.iter().copied()) };
        LAB.wait();
        if things.iter().all(|t| g.ready(&t.0)) && g.compacted() == g.numbers().0 {
            unsafe { g.frame(&LAB, things.iter().copied()) };
            return frame;
        }
    }
    panic!("never ready: {:?}, refused {:?}", g.numbers(), g.refused);
}
const SIZE: (u32, u32) = (120, 80);
fn picture(world: &World, s: &Scene) -> Vec<Vec3> {
    let mut t = LAB.target(SIZE.0, SIZE.1, false);
    for _ in 0..8 {
        LAB.frame(world, s, &preset("Path tracing"), &mut t, false);
        LAB.wait();
    }
    LAB.read(&t)
}
fn scene() -> Scene {
    let mut s = Scene::dark(vec3(0., 3.5, 9.), vec3(0., 0.8, 0.));
    (s.to_sun, s.sun, s.sky, s.horizon) = (vec3(0.4, 0.8, 0.3), Vec3::splat(4.0), vec3(0.3, 0.5, 0.9), Vec3::splat(0.7));
    let shiny = Material { albedo: vec3(0.9, 0.7, 0.4), roughness: 0.3, glow: Vec3::ZERO, metal: 1.0 };
    let ball = Mesh::default().ball(Vec3::ZERO, 1.0);
    let ground = Mesh::default().waves(Vec3::ZERO, 12.0, 60, |x, z| vec3(0.2 * (x * 0.8).sin() * (z * 0.6).cos(), 0.16 * (x * 0.8).cos() * (z * 0.6).cos(), -0.12 * (x * 0.8).sin() * (z * 0.6).sin()));
    let turned = |angle, scale, at| Mat4::from_scale_rotation_translation(scale, Quat::from_rotation_y(angle), at);
    s.things = vec![
        (ground, matt(vec3(0.5, 0.4, 0.3)), Mat4::IDENTITY),
        (ball.clone(), matt(vec3(0.7, 0.2, 0.2)), turned(0.0, Vec3::ONE, vec3(-3.4, 1.2, 0.0))),
        (ball.clone(), shiny, turned(0.4, vec3(1.0, 0.6, 1.2), vec3(-1.0, 0.9, 1.0))),
        (Mesh::default().block(vec3(0., 0.5, 0.), vec3(0.6, 1.4, 0.3)), matt(vec3(0.2, 0.6, 0.3)), turned(0.7, Vec3::ONE, vec3(1.3, 0.5, 0.2))),
        (ball.clone(), matt(vec3(0.3, 0.3, 0.8)), turned(1.0, Vec3::splat(0.8), vec3(3.4, 1.0, 0.8))),
        (ball, matt(vec3(0.8, 0.8, 0.2)), turned(1.0, Vec3::splat(0.5), vec3(0.4, 0.8, 3.0))),
    ];
    s
}
fn written() -> [Written; 6] {
    let w = |position, normal, wide, ahead, seen| Written { position, normal, wide, ahead, seen };
    [
        w(Format::Float3, Format::Snorm16, true, 0, false),
        w(Format::Half4, Format::Unorm10, false, 100, false),
        w(Format::Snorm16, Format::Snorm16, false, 0, false),
        w(Format::Float3, Format::None, false, 7, false),
        w(Format::Unorm16, Format::Float3, true, 50_000, false),
        w(Format::Float3, Format::Unorm8, false, 3, true),
    ]
}

#[test]
fn the_games_meshes_give_the_same_light() {
    let s = scene();
    let mut game = Game::default();
    s.things.iter().zip(&written()).for_each(|((m, _, _), w)| game.add(m, w));
    let (buffer, sources) = game.load(&LAB);
    let mut g = Gather::new(&LAB);
    let things: Vec<_> = sources.iter().zip(&s.things).map(|((k, _), t)| (*k, t.2, t.1)).collect();
    sources.iter().for_each(|(k, s)| g.add(*k, s.clone()));
    let frames = settle(&mut g, &things);
    assert!(g.refused.is_empty(), "{:?}", g.refused);
    let world = g.world().unwrap();
    assert_eq!(world.things(), 6);
    let (truth, here) = (picture(&LAB.world(&s), &s), picture(world, &s));
    let d = error(&truth, &here);
    // A yardstick: how much it differs when one small ball is missing.
    let mut less = scene();
    less.things.pop();
    let missing = error(&truth, &picture(&LAB.world(&less), &less));
    let furthest = truth.iter().zip(&here).map(|(a, b)| (*a - *b).abs().max_element()).fold(0.0, f32::max);
    println!("ready after {frames} frames; light differs by {:.4} % (at most {furthest:.4} in one pixel, mean light {:.2}), without one ball {:.2} %", d * 100.0, truth.iter().map(|t| t.element_sum()).sum::<f32>() / truth.len() as f32 / 3.0, missing * 100.0);
    assert_eq!(LAB.fault(), None);
    assert!(d < 0.0005 && missing > 20.0 * d, "{d} {missing}");
    for ((k, _), t) in sources.iter().zip(&s.things) {
        let [lo, hi] = g.bounds(k).expect("known by now");
        let (l, h) = t.0.positions().fold((Vec3::MAX, Vec3::MIN), |(l, h), p| (l.min(p), h.max(p)));
        assert!((lo - l).abs().max_element() < 1e-2 && (hi - h).abs().max_element() < 1e-2, "{lo} {hi} instead of {l} {h}");
    }
    // Only what is used is kept: the junk, the texture coordinates and other meshes' vertices are not.
    let exact: usize = s.things.iter().map(|t| t.0.positions().count() * 16 + t.0.indices().len() * 4).sum();
    assert_eq!(g.numbers(), (6, 0, exact as u64));

    // The game throws its buffer away. What was taken over stays, and things go on moving.
    g.buffer_goes(&LAB, raw(&buffer));
    buffer.destroy();
    let mut s = s;
    s.things.remove(2);
    s.things[1].2 = Mat4::from_translation(vec3(-2.0, 2.0, 1.0));
    g.free(&things[2].0);
    let things: Vec<_> = [0, 1, 3, 4, 5].iter().zip(&s.things).map(|(&i, t)| (sources[i].0, t.2, t.1)).collect();
    unsafe { g.frame(&LAB, things.iter().copied()) };
    LAB.wait();
    assert_eq!(g.world().unwrap().things(), 5);
    let d = error(&picture(&LAB.world(&s), &s), &picture(g.world().unwrap(), &s));
    println!("after moving things: {:.2} %", d * 100.0);
    assert!(d < 0.001);
    assert_eq!(LAB.fault(), None);
}

/// Buffers and meshes come and go while work is under way, as when the player rides through the world.
#[test]
fn coming_and_going_leaves_nothing_behind() {
    let mut g = Gather::new(&LAB);
    let ball = Mesh::default().ball(Vec3::ZERO, 1.0);
    let mut held = std::collections::VecDeque::new();
    let how = written();
    for round in 0..40 {
        let mut game = Game::default();
        (0..3).for_each(|i| game.add(&ball, &how[1 + (round + i) % 5]));
        let (buffer, mut sources) = game.load(&LAB);
        // Each round has names of its own, except that every fifth takes those of the round before, which are still in use.
        sources.iter_mut().for_each(|(k, _)| k.index_buffer = if round % 5 == 4 { round as u64 - 1 } else { round as u64 });
        if round % 5 == 4 {
            sources.iter().for_each(|(k, _)| g.free(k));
        }
        sources.iter().for_each(|(k, s)| g.add(*k, s.clone()));
        held.push_back((buffer, sources));
        let things: Vec<_> = held.iter().flat_map(|h| &h.1).enumerate().map(|(i, (k, _))| (*k, Mat4::from_translation(vec3(i as f32 * 3.0, 0., 0.)), matt(Vec3::ONE))).collect();
        unsafe { g.frame(&LAB, things) };
        if held.len() > 4 {
            let (buffer, sources) = held.pop_front().unwrap();
            g.buffer_goes(&LAB, raw(&buffer));
            buffer.destroy();
            sources.iter().for_each(|(k, _)| g.free(k));
        }
        assert_eq!(LAB.fault(), None, "round {round}");
    }
    held.iter().flat_map(|h| &h.1).for_each(|(k, _)| g.free(k));
    LAB.wait();
    (0..3).for_each(|_| unsafe { g.frame(&LAB, []) });
    assert_eq!((g.numbers(), g.world().unwrap().things()), ((0, 0, 0), 0));
    assert_eq!(LAB.fault(), None);
}

#[test]
fn broken_meshes_are_refused() {
    let mut g = Gather::new(&LAB);
    let mut game = Game::default();
    let ball = Mesh::default().ball(Vec3::ZERO, 1.0);
    written().iter().skip(1).take(4).for_each(|w| game.add(&ball, w));
    let (_buffer, mut s) = game.load(&LAB);
    s[0].1.index_count = 0;
    s[1].1.index_count = 1 << 21; // past the end
    s[2].1.vertex_offset += 1 << 20; // only seen when the indices are read
    s[3].1.position.0 = Format::None;
    s.iter().for_each(|(k, s)| g.add(*k, s.clone()));
    for _ in 0..6 {
        unsafe { g.frame(&LAB, []) };
        LAB.wait();
    }
    assert_eq!(g.numbers(), (0, 0, 0));
    assert_eq!(g.refused.values().sum::<u32>(), 4, "{:?}", g.refused);
    assert_eq!(LAB.fault(), None);
}

#[test]
fn the_shader_is_right_for_both() {
    let (spv, hlsl) = translate(claude_tracing::gather::GATHER);
    assert!(!spv.is_empty() && hlsl.contains("void measure("));
}
