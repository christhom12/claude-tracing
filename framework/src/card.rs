//! The renderer inside a running game: put on the game's device when asked for, one step of work per frame, gone when done.
//! A fault in it ends its own work, not the game, and is written to the log.
use crate::import;
use crate::live::{Live, Now, Wish};
use crate::memory::Usage;
use crate::render::{Renderer, Scene, Target, World};
use crate::reshade::{GraphicsApi, Obj};
use crate::settings::{self, Id, TraceSettings};
use crate::trial::{Limits, Order, Trial};
use crate::{gputest::{PARTS, Test, part}, guard::{Guard, TEST}};
use std::cell::Cell;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::path::Path;
use std::sync::Mutex;
use std::sync::atomic::{AtomicBool, Ordering::Relaxed};
use std::time::Instant;

thread_local! { static OURS: Cell<bool> = const { Cell::new(false) }; }
/// True while this thread makes something of the add-on's own. ReShade reports that as if the game had made it.
pub fn ours() -> bool {
    OURS.get()
}
/// Runs work of the add-on's own. None if it failed.
fn own<T>(work: impl FnOnce() -> T) -> Option<T> {
    let was = OURS.replace(true);
    let r = catch_unwind(AssertUnwindSafe(work));
    OURS.set(was);
    r.ok()
}

#[derive(Default)]
enum State {
    #[default]
    Idle,
    /// With the safe test after the graphics test, or without.
    Asked(bool),
    Testing(Box<(Renderer, Test, bool)>),
    Trying(Box<Load>),
}
/// The safe test: each preset draws the made-up scene in every frame beside the game, into memory of its own.
struct Load {
    r: Renderer,
    trial: Trial,
    /// What is fast enough to be run, in the trial's order.
    parts: Vec<usize>,
    running: Option<(usize, World, Target, TraceSettings, Scene)>,
    /// The frame before, so that never more than two wait on the card.
    before: Option<wgpu::SubmissionIndex>,
    began: Instant,
    head: String,
    at: Order,
}
impl Load {
    fn new(r: Renderer, t: Test) -> Self {
        let parts: Vec<_> = (0..PARTS).filter(|&i| t.speeds.get(i).copied().flatten().is_some()).collect();
        let names = parts.iter().map(|&i| format!("+ {}", part(i).0)).collect();
        Self { r, trial: Trial::new(names, Limits::seconds(settings::get(Id::SafeSeconds) as f64)), parts, running: None, before: None, began: Instant::now(), head: t.report, at: Order::Alone }
    }
    fn report(&self) -> String {
        format!("{}\nBeside the game, whose picture isn't changed. With a frame limit or V-Sync a cost only shows once it is past the limit.\n{}", self.head, self.trial.report())
    }
    /// True when another part of the test has begun.
    fn step(&mut self, size: (u32, u32), u: &Usage) -> bool {
        let order = self.trial.frame(self.began.elapsed().as_secs_f64(), u);
        let changed = order != self.at;
        self.at = order;
        if changed {
            self.r.wait();
            (self.running, self.before) = (None, None);
            self.r.wait(); // what was dropped is freed now, not at some later frame
        }
        if let Order::Run(i) = order {
            let (r, which) = (&self.r, self.parts[i]);
            let (_, world, target, set, scene) = self.running.get_or_insert_with(|| {
                let (_, set, scene) = part(which);
                (i, r.world(&scene), r.target(size.0, size.1, true), set, scene)
            });
            scene.eye.x += if target.frame % 200 < 100 { 0.02 } else { -0.02 };
            let work = r.frame(world, scene, set, target, true);
            if let Some(b) = std::mem::replace(&mut self.before, work) {
                r.wait_for(b);
            }
        }
        changed
    }
}
#[derive(Default)]
struct Card {
    state: State,
    /// The last result or the reason why there is none, for the window.
    said: String,
}
static CARD: Mutex<Option<Card>> = Mutex::new(None);
fn with<T>(f: impl FnOnce(&mut Card) -> T) -> T {
    f(CARD.lock().unwrap_or_else(|e| e.into_inner()).get_or_insert_default())
}

/// `whole`: the safe test too, which takes about a minute.
pub fn ask_test(whole: bool) {
    with(|c| if matches!(c.state, State::Idle) { c.state = State::Asked(whole) });
}
/// How far the test is, and what there is to say.
pub fn status() -> (Option<f32>, String) {
    with(|c| (match &c.state { State::Idle => None, State::Asked(_) => Some(0.0), State::Testing(t) => Some(t.1.progress()), State::Trying(l) => Some(l.trial.progress()) }, c.said.clone()))
}

static STAND_IN: Mutex<Option<(Renderer, String)>> = Mutex::new(None);
/// The game is made up: it has no device of its own to fall back on.
static MADE_UP: AtomicBool = AtomicBool::new(false);
pub fn stand_in(r: Renderer, name: String) {
    MADE_UP.store(true, Relaxed);
    *STAND_IN.lock().unwrap_or_else(|e| e.into_inner()) = Some((r, name));
}
/// For the traced light: only on the game's own device, since it uses the game's own things.
fn game_renderer(device: Obj, queue: Obj, dir: &Path) -> Result<(Renderer, String), String> {
    match STAND_IN.lock().unwrap_or_else(|e| e.into_inner()).take() {
        Some(r) => Ok(r),
        None if cfg!(windows) && !MADE_UP.load(Relaxed) => renderer(device, queue, dir),
        None => Err("there is no game here".into()),
    }
}
#[cfg(windows)]
fn renderer(device: Obj, queue: Obj, dir: &Path) -> Result<(Renderer, String), String> {
    use ash::vk::Handle;
    match device.api() {
        GraphicsApi::Vulkan => {
            let (made, loader, w) = crate::hook::made().ok_or("ray tracing isn't switched on in the game's Vulkan device. Tick \"Ray tracing in the game's device\" and start the game again")?;
            if made.as_raw() != device.native() {
                return Err("the game draws with another Vulkan device than the one ray tracing was switched on in".into());
            }
            // SAFETY: the device was made through the hook, and this is called while the game presents.
            unsafe { crate::vulkan::attach(&loader, &w, made) }
        }
        GraphicsApi::D3d12 => {
            let dxc = dir.join("dxcompiler.dll");
            let dxc = if dxc.exists() { dxc.to_string_lossy().into_owned() } else { "dxcompiler.dll".into() };
            // SAFETY: ReShade's handles of the game's device and queue.
            unsafe { crate::d3d12::attach(device.native() as _, queue.native() as _, Some(dxc)) }
        }
        GraphicsApi::Other => Err("this game uses another graphics API".into()),
    }
}
/// Outside Windows there is only the stand-in game of the tests: the renderer takes a device of its own.
#[cfg(not(windows))]
fn renderer(_: Obj, _: Obj, _: &Path) -> Result<(Renderer, String), String> {
    let _ = GraphicsApi::Other;
    crate::device::own(false, false, None)
}

/// The traced light in the game's picture.
struct Running {
    r: Renderer,
    live: Live,
    card: String,
    /// Frames that must still go well before a crash is no longer blamed on this.
    unsure: u32,
    guard: Guard,
    textures: [u64; 2],
}
static LIVE: Mutex<Option<Box<Running>>> = Mutex::new(None);
fn live() -> std::sync::MutexGuard<'static, Option<Box<Running>>> {
    LIVE.lock().unwrap_or_else(|e| e.into_inner())
}
/// The game's texture by its handle, with its size and format.
#[derive(Clone, Copy, Debug)]
pub struct Texture {
    pub raw: u64,
    pub size: (u32, u32),
    pub format: wgpu::TextureFormat,
}
/// Makes the renderer for the traced light. The error says why it can't be.
pub fn live_start(device: Obj, queue: Obj, dir: &Path) -> Result<String, String> {
    if with(|c| !matches!(c.state, State::Idle)) {
        return Err("a test is running".into());
    }
    let guard = Guard::new(dir, TEST);
    if !guard.begin("the first frames of the traced light") {
        return Err("the add-on's folder can't be written to".into());
    }
    match own(|| game_renderer(device, queue, dir).map(|(r, card)| (Live::new(&r), r, card))) {
        Some(Ok((l, r, card))) if r.fault().is_none() => {
            *live() = Some(Box::new(Running { r, live: l, card: card.clone(), unsure: 100, guard, textures: [0; 2] }));
            Ok(card)
        }
        other => {
            guard.end();
            Err(match other {
                Some(Err(e)) => e,
                Some(Ok((_, r, _))) => r.fault().unwrap_or_default(),
                None => "the renderer gave up".into(),
            })
        }
    }
}
/// Is a test asked for or running? The traced light makes room for it.
pub fn testing() -> bool {
    with(|c| !matches!(c.state, State::Idle))
}
pub fn live_runs() -> bool {
    live().is_some()
}
pub fn live_text() -> Option<String> {
    live().as_ref().map(|l| format!("{}: {}", l.card, l.live.text()))
}
/// A frame without a camera.
pub fn live_flat() {
    if let Some(l) = live().as_mut() {
        l.live.flat();
    }
}
pub fn live_bytes() -> u64 {
    live().as_ref().map_or(0, |l| l.live.bytes())
}
/// Everything of it goes, also from video memory.
pub fn live_stop() {
    if let Some(l) = live().take() {
        l.guard.end();
        own(|| {
            l.r.wait();
            drop(l);
        });
    }
}
/// One frame. `now` is made from the two textures; `alive`: does the game still have this buffer? An error ends it.
///
/// # Safety
/// The textures are as `import::texture` wants them, and the queue is free to use.
pub unsafe fn live_frame(picture: Texture, depth: Texture, wish: &Wish, alive: impl Fn(u64) -> bool, now: impl for<'a> FnOnce(&'a wgpu::Texture, &'a wgpu::Texture) -> Now<'a>) -> Result<bool, String> {
    let mut guard = live();
    let Some(l) = guard.as_mut() else { return Ok(false) };
    let done = own(|| unsafe {
        let p = import::texture(&l.r, picture.raw, picture.size, picture.format).ok_or("the picture's format can't be used")?;
        let d = import::texture(&l.r, depth.raw, depth.size, depth.format).ok_or("the depth's format can't be used")?;
        l.textures = [picture.raw, depth.raw];
        let mut n = now(&p, &d);
        n.seen.retain(|s| alive(s.mesh.index_buffer) && alive(s.mesh.vertex_buffer));
        let done = l.live.frame(&l.r, n, wish);
        l.r.fault().map_or(Ok(done), Err)
    });
    if l.unsure > 0 {
        l.unsure -= 1;
        if l.unsure == 0 {
            l.guard.end();
        }
    }
    done.unwrap_or(Err("the renderer gave up".into()))
}
/// The game destroys something of its own: work that uses it ends first.
pub fn goes(raw: u64, buffer: bool) {
    if ours() {
        return;
    }
    if let Some(l) = live().as_mut() {
        own(|| {
            if l.textures.contains(&raw) {
                l.r.wait();
                l.textures = [0; 2];
            } else if buffer {
                l.live.buffer_goes(&l.r, raw);
            }
        });
    }
}

/// Called while the game presents, when its queue is free to use. `size`: of the traced light. Returns lines for the log.
pub fn frame(device: Obj, queue: Obj, size: (u32, u32), usage: &Usage, about: impl FnOnce() -> String, dir: &Path) -> Vec<String> {
    let state = with(|c| std::mem::take(&mut c.state));
    let guard = Guard::new(dir, TEST);
    let mut lines = vec![];
    let mut end = |said: String| {
        guard.end();
        lines.push(format!("[test] {said}"));
        with(|c| c.said = said);
        State::Idle
    };
    let next = match state {
        State::Idle => return lines,
        State::Asked(_) if !guard.begin("the graphics test") => end("Not run: the add-on's folder can't be written to.".into()),
        State::Asked(whole) => match own(|| renderer(device, queue, dir)) {
            Some(Ok((r, card))) => {
                with(|c| c.said = format!("Testing {card}"));
                let mut t = Test::new(size, &card);
                t.report += &about();
                State::Testing(Box::new((r, t, whole)))
            }
            Some(Err(e)) => end(format!("Not run: {e}.")),
            None => end("Failed while the renderer was made.".into()),
        },
        State::Testing(mut t) => match own(|| {
            t.1.step(&t.0);
            t.0.fault()
        }) {
            Some(None) if !t.1.done() => State::Testing(t),
            Some(None) if t.2 && t.1.passed => {
                let (r, test, _) = *t;
                with(|c| c.said = "Safe test beside the game. Stand still until it is done.".into());
                State::Trying(Box::new(Load::new(r, test)))
            }
            Some(None) => {
                let file = dir.join("claudetracing_gputest.txt");
                let written = std::fs::write(&file, &t.1.report).is_ok();
                let result = if t.1.passed { "Passed" } else { "FAILED" };
                own(|| drop(t));
                end(format!("{result}. {}", if written { "Details are in claudetracing_gputest.txt." } else { "The report could not be written." }))
            }
            fault => {
                let report = std::mem::take(&mut t.1.report);
                own(|| drop(t));
                end(format!("FAILED: {}. Until then: {}", fault.flatten().unwrap_or("the renderer gave up".into()), report.replace('\n', " | ")))
            }
        },
        State::Trying(mut l) => {
            let file = dir.join("claudetracing_safetest.txt");
            let (r, faulty) = match own(|| (l.step(size, usage), l.r.fault())) {
                Some((changed, None)) => (changed, None),
                Some((_, fault)) => (true, fault),
                None => (true, Some("the renderer gave up".into())),
            };
            // Written after every part: if the game doesn't survive the next one, this much is known.
            let said = faulty.as_ref().map_or(String::new(), |e| format!("FAILED: {e}\n"));
            let written = !r || std::fs::write(&file, l.report() + &said).is_ok();
            if faulty.is_none() && l.at != Order::Done {
                State::Trying(l)
            } else {
                let result = if faulty.is_some() { "FAILED" } else if l.trial.all_ran() { "Passed" } else { "Done, but not every preset could stay on" };
                own(|| drop(l));
                end(format!("{result}. {}", if written { "Details are in claudetracing_safetest.txt." } else { "The report could not be written." }))
            }
        }
    };
    with(|c| c.state = next);
    lines
}

/// The game's device goes: everything of ours on it goes first.
pub fn device_gone(dir: &Path) {
    live_stop();
    let state = with(|c| std::mem::take(&mut c.state));
    if !matches!(state, State::Idle | State::Asked(_)) {
        own(|| drop(state));
        Guard::new(dir, TEST).end();
    }
}
