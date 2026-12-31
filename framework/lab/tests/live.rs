//! The whole chain with a small game: its world has z up, it draws only what the camera sees, everything once more into a
//! shadow map from vertices of another kind, and the camera moves. The renderer gets what the add-on would: draws, raw
//! handles, the camera's matrix, and the depth. The picture must become the true one.
use claude_tracing::capture::MeshKey;
use claude_tracing::compose::{Show, Transfer};
use claude_tracing::gather::{Format, Source};
use claude_tracing::import;
use claude_tracing::inputs::{self, Matrix};
use claude_tracing::live::{Live, Now, Seen, Wish};
use claude_tracing::recipe::upright;
use claude_tracing::settings::TraceSettings;
use glam::{Mat4, Vec3, Vec4, vec3};
use lab::{*, game::*};
use std::sync::LazyLock;
use wgpu::{TextureFormat as F, TextureUsages as T};

static LAB: LazyLock<Lab> = LazyLock::new(Lab::new);
const ASPECT: f32 = SIZE.0 as f32 / SIZE.1 as f32;

/// In the renderer's world, y up. The game has it turned.
fn scene(step: u32) -> Scene {
    let mut s = Scene::dark(vec3(0.5 + step as f32 * 0.02, 3.0, 8.0), vec3(0.0, 0.9, 0.0));
    (s.to_sun, s.sun, s.sky, s.horizon) = (vec3(0.5, 0.75, 0.45).normalize(), Vec3::splat(3.0 * std::f32::consts::PI), Vec3::ONE, Vec3::ONE);
    let at = |x, y, z| Mat4::from_translation(vec3(x, y, z));
    let grey = |v: f32| matt(Vec3::splat(v));
    let ball = Mesh::default().ball(Vec3::ZERO, 0.7);
    s.things = vec![
        (Mesh::default().quad(Vec3::ZERO, vec3(0., 0., 30.), vec3(30., 0., 0.)), grey(0.3), Mat4::IDENTITY),
        (Mesh::default().block(Vec3::ZERO, vec3(0.2, 1.5, 3.0)), grey(0.3), at(-3.0, 1.5, 0.0)),
        (Mesh::default().block(Vec3::ZERO, vec3(3.2, 1.5, 0.2)), grey(0.3), at(0.0, 1.5, -3.0)),
        (Mesh::default().block(Vec3::ZERO, vec3(0.6, 0.6, 0.6)), grey(0.3), at(0.5, 0.6, 0.0)),
        (ball.clone(), grey(0.3), at(-1.6, 0.7, 0.6 + step as f32 * 0.01)),
        (ball, grey(0.3), at(0.5, 0.7, 40.0)), // behind the camera
    ];
    s
}
/// The renderer's world to the game's: y up to z up.
fn to_game() -> Mat4 {
    Mat4::from_cols(Vec4::X, Vec4::Z, -Vec4::Y, Vec4::W)
}

struct Played {
    live: Live,
    picture: wgpu::Texture,
    step: u32,
}
impl Played {
    fn frame(&mut self, colored: &[(MeshKey, Source)], shadow: &[(MeshKey, Source)], own: Option<&[Vec3]>, wish: &Wish) -> bool {
        let s = scene(self.step);
        // The camera as the game's shaders get it, with the picture upside down as in Vulkan.
        let mut lens = Mat4::perspective_infinite_reverse_rh(2.0 * s.tan.atan(), ASPECT, NEAR);
        lens.y_axis *= -1.0;
        let m = lens * Mat4::look_at_rh(s.eye, s.look_at, Vec3::Y) * to_game().inverse();
        let Some(Matrix::Camera { eye, forward, lens, .. }) = inputs::camera(&m.transpose().to_cols_array(), true, ASPECT) else { panic!("the camera isn't recognised") };
        let (up, flip) = upright(&lens);

        let mut seen = vec![];
        for (list, onto) in [(shadow, false), (colored, true)] {
            for (i, ((mesh, source), t)) in list.iter().zip(&s.things).enumerate() {
                if onto && i == 5 {
                    continue; // out of view: only the shadow map shows it
                }
                let g = (to_game() * t.2 * to_game().inverse()).transpose().to_cols_array_2d();
                seen.push(Seen { mesh: *mesh, source: source.clone(), place: [g[0], g[1], g[2]], colored: onto });
            }
        }
        if let Some(p) = own {
            let bytes = halves(p);
            LAB.queue.write_texture(self.picture.as_image_copy(), &bytes, wgpu::TexelCopyBufferLayout { offset: 0, bytes_per_row: Some(SIZE.0 * 8), rows_per_image: None }, self.picture.size());
        }
        let far = texture(&LAB, F::R32Float, bytemuck::cast_slice(&depth(&LAB, &s)), T::TEXTURE_BINDING);
        // As the add-on finds them: by handle, in the states that ReShade put them in.
        let to = |t, state| wgpu::TextureTransition { texture: t, selector: None, state };
        let mut e = LAB.device.create_command_encoder(&Default::default());
        e.transition_resources(std::iter::empty(), [to(&self.picture, wgpu::TextureUses::COLOR_TARGET), to(&far, wgpu::TextureUses::RESOURCE)].into_iter());
        LAB.queue.submit([e.finish()]);
        let done = unsafe {
            let picture = import::texture(&LAB, raw_texture(&self.picture), SIZE, F::Rgba16Float).expect("the picture");
            self.live.frame(&LAB, Now { seen, gaps: vec![], eye: eye.into(), forward: forward.into(), lens, up, flip, picture: &picture, depth: &far, give_up: 0, triangles: 1 }, wish)
        };
        LAB.wait();
        assert_eq!(LAB.fault(), None);
        self.step += 1;
        done
    }
}

/// The meshes as the game writes them: turned to its own up.
fn written(things: &[(Mesh, Material, Mat4)], how: impl Fn(usize) -> Written) -> (wgpu::Buffer, Vec<(MeshKey, Source)>) {
    let mut g = Game::default();
    things.iter().enumerate().for_each(|(i, t)| g.add(&t.0.clone().moved(to_game()), &how(i)));
    let (b, mut s) = g.load(&LAB);
    s.iter_mut().for_each(|(k, _)| (k.index_buffer, k.vertex_buffer) = (raw(&b), raw(&b)));
    (b, s)
}

#[test]
fn a_small_game_gets_true_light() {
    let s = scene(0);
    let w = |position, normal, wide| Written { position, normal, wide, ahead: 0, seen: false };
    let (buffer, colored) = written(&s.things, |i| w(if i % 2 == 0 { Format::Float3 } else { Format::Half4 }, Format::Snorm16, i % 3 == 0));
    let (_shadows, shadow) = written(&s.things, |_| w(Format::Float3, Format::None, false));
    let picture = texture(&LAB, F::Rgba16Float, &vec![0; (SIZE.0 * SIZE.1 * 8) as usize], T::RENDER_ATTACHMENT);
    let mut g = Played { live: Live::new(&LAB), picture, step: 0 };
    let wish = Wish {
        least: 1,
        set: TraceSettings { rays: 2, bounces: 4, ..preset("Path tracing") }, scale: 0.5, show: Show::On, transfer: Transfer::Light, strength: 1.0, to_sun: s.to_sun, sun: 3.0, distance: 2000.0,
    };
    // Nothing to show at once, but soon.
    let first = (0..10).position(|_| g.frame(&colored, &shadow, None, &wish)).expect("light within ten frames");
    (0..12).for_each(|_| assert!(g.frame(&colored, &shadow, None, &wish)));

    let s = scene(g.step);
    let own = games_own(&LAB, &s, 24);
    assert!(g.frame(&colored, &shadow, Some(&own), &wish));
    let truth = average(&LAB, &s, &TraceSettings { rays: 8, bounces: 4, firefly: 0.0, refl_roughness: 0.0, ..preset("Path tracing") }, 48);
    let after = from_halves(&LAB.read_texture(&g.picture, 8));
    ["live_game", "live_traced", "live_truth"].iter().zip([&own, &after, &truth]).for_each(|(n, p)| save(n, p));
    let (before, now) = (error(&truth, &own), error(&truth, &after));
    g.frame(&colored, &shadow, None, &wish);
    println!("first light after {first} frames; off by {:.1} % before and {:.1} % with the traced light\n{}", before * 100.0, now * 100.0, g.live.text());
    // The shadow map's copies got no memory of their own, and what is behind the camera is there through it.
    assert!(g.live.text().contains("6 things from 6 meshes, 0 on their way"));
    assert!(g.live.matches().unwrap() > 0.97);
    assert!(now < before * 0.35, "{before} {now}");

    // The game unloads it all, and draws something else from a new buffer.
    g.live.buffer_goes(&LAB, raw(&buffer));
    buffer.destroy();
    let (_again, colored) = written(&s.things, |_| w(Format::Snorm16, Format::Snorm16, false));
    (0..6).for_each(|_| {
        g.frame(&colored, &colored, None, &wish);
    });
    println!("{}", g.live.text());
    assert!(g.live.text().contains("6 things from 6 meshes, 0 on their way") && g.live.matches().unwrap() > 0.97);
}
