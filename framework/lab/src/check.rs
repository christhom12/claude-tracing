//! claudetracing-check: the graphics test without any game, on Vulkan and Direct3D 12. For a first look at a card.
//! `claudetracing-check [width height]`: the size of the traced light, 2560 1080 if not given (5120x2160 at 50 %).
use claude_tracing::{device, gputest::Test};
use std::panic::{AssertUnwindSafe, catch_unwind};

fn run(dx12: bool, size: (u32, u32)) -> Result<(String, bool), String> {
    let software = std::env::var("LAB_API").is_ok(); // GitHub's machine has no card
    let beside = std::env::current_exe().ok().and_then(|p| Some(p.parent()?.join("dxcompiler.dll"))).filter(|p| p.exists());
    let dxc = std::env::var("LAB_DXC").ok().or(beside.map(|p| p.to_string_lossy().into_owned())).or(Some("dxcompiler.dll".into()));
    let (r, card) = device::own(dx12, dx12 && software, dxc)?;
    let mut t = Test::new(size, &card);
    while !t.done() {
        t.step(&r);
        if let Some(e) = r.fault() {
            return Err(format!("{e}\nUntil then:\n{}", t.report));
        }
    }
    Ok((t.report, t.passed))
}

fn main() {
    let n: Vec<u32> = std::env::args().skip(1).filter_map(|a| a.parse().ok()).collect();
    let size = if n.len() == 2 { (n[0].clamp(64, 7680), n[1].clamp(64, 4320)) } else { (2560, 1080) };
    println!("Testing ray tracing with a made-up scene, on Vulkan and on Direct3D 12. This takes about a minute.\n");
    let (mut report, mut works) = (String::new(), 0);
    for (name, dx12) in [("Vulkan", false), ("Direct3D 12", true)] {
        if dx12 && !cfg!(windows) {
            continue;
        }
        let text = match catch_unwind(AssertUnwindSafe(|| run(dx12, size))) {
            Ok(Ok((text, passed))) => {
                works += passed as i32;
                text
            }
            Ok(Err(e)) => format!("Doesn't run: {e}\n"),
            Err(_) => "The test itself failed.\n".into(),
        };
        let text = format!("==== {name} ====\n{text}\n");
        print!("{text}");
        report += &text;
    }
    match std::fs::write("claudetracing_check.txt", &report) {
        Ok(()) => println!("Written to claudetracing_check.txt."),
        Err(e) => println!("claudetracing_check.txt could not be written: {e}"),
    }
    if std::env::var("LAB_API").is_err() {
        println!("Press Enter to close.");
        let _ = std::io::stdin().read_line(&mut String::new());
    }
    std::process::exit((works == 0) as i32);
}
