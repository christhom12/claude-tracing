//! The renderer inside a running game: put on the game's device when asked for, one step of work per frame, gone when done.
//! A fault in it ends its own work, not the game, and is written to the log.
use crate::render::Renderer;
use crate::reshade::{GraphicsApi, Obj};
use crate::{gputest::Test, guard::Guard};
use std::cell::Cell;
use std::panic::{AssertUnwindSafe, catch_unwind};
use std::path::Path;
use std::sync::Mutex;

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
    Asked,
    Testing(Box<(Renderer, Test)>),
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

pub fn ask_test() {
    with(|c| if matches!(c.state, State::Idle) { c.state = State::Asked });
}
/// How far the test is, and what there is to say.
pub fn status() -> (Option<f32>, String) {
    with(|c| (match &c.state { State::Idle => None, State::Asked => Some(0.0), State::Testing(t) => Some(t.1.progress()) }, c.said.clone()))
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

/// Called while the game presents, when its queue is free to use. `size`: of the traced light. Returns lines for the log.
pub fn frame(device: Obj, queue: Obj, size: (u32, u32), dir: &Path) -> Vec<String> {
    let state = with(|c| std::mem::take(&mut c.state));
    let guard = Guard::new(dir);
    let mut lines = vec![];
    let mut end = |said: String| {
        guard.end();
        lines.push(format!("[test] {said}"));
        with(|c| c.said = said);
        State::Idle
    };
    let next = match state {
        State::Idle => return lines,
        State::Asked if !guard.begin("the graphics test") => end("Not run: the add-on's folder can't be written to.".into()),
        State::Asked => match own(|| renderer(device, queue, dir)) {
            Some(Ok((r, card))) => {
                with(|c| c.said = format!("Testing {card}"));
                State::Testing(Box::new((r, Test::new(size, &card))))
            }
            Some(Err(e)) => end(format!("Not run: {e}.")),
            None => end("Failed while the renderer was made.".into()),
        },
        State::Testing(mut t) => match own(|| {
            t.1.step(&t.0);
            t.0.fault()
        }) {
            Some(None) if !t.1.done() => State::Testing(t),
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
    };
    with(|c| c.state = next);
    lines
}

/// The game's device goes: everything of ours on it goes first.
pub fn device_gone(dir: &Path) {
    let state = with(|c| std::mem::take(&mut c.state));
    if let State::Testing(t) = state {
        own(|| drop(t));
        Guard::new(dir).end();
    }
}
