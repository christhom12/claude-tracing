//! Memory log: RAM, video memory, what moved into system RAM, and what the game makes and frees.
use crate::capture::describe;
use crate::reshade::{ResourceDesc, kind, usage};
use std::collections::HashMap;

const MB: f64 = 1048576.0;
pub const CLASSES: [&str; 3] = ["render targets", "textures", "buffers"];

fn class(d: &ResourceDesc) -> usize {
    match d.kind {
        kind::BUFFER => 2,
        _ if d.usage & (usage::RENDER_TARGET | usage::DEPTH_STENCIL) != 0 => 0,
        _ => 1,
    }
}

/// Bits per pixel; for block-compressed formats, the average.
fn bits(format: u32) -> u64 {
    match format {
        1..=4 => 128,
        5..=8 => 96,
        9..=22 => 64,
        48..=59 | 85 | 86 | 115 | 191 => 16,
        60..=65 | 73..=78 | 82..=84 | 94..=99 => 8,
        70..=72 | 79..=81 => 4,
        66 => 1,
        _ => 32,
    }
}

pub fn bytes(d: &ResourceDesc) -> u64 {
    if d.kind == kind::BUFFER {
        return d.buffer_size();
    }
    if d.kind == 0 || d.kind == kind::SURFACE {
        return 0;
    }
    let volume = d.kind == kind::TEXTURE_3D;
    let compressed = matches!(d.format, 70..=84 | 94..=99);
    let mip = |n: u32, l: u32| (n >> l).max(1) as u64;
    let edge = |n: u64| if compressed { n.div_ceil(4) * 4 } else { n };
    let one: u64 = (0..d.levels.max(1) as u32)
        .map(|l| edge(mip(d.width, l)) * edge(mip(d.height, l)) * if volume { mip(d.depth_or_layers as u32, l) } else { 1 } * bits(d.format) / 8)
        .sum();
    one * if volume { 1 } else { d.depth_or_layers.max(1) as u64 } * d.samples.max(1) as u64
}

#[derive(Clone, Copy, Debug, Default)]
pub struct Usage {
    pub ram: f64,
    pub vram: f64,
    pub vram_budget: f64,
    pub shared: f64,
}

const OUTSIDE: &str = "memory that isn't from the game (ReShade, its effects, the driver, other add-ons)";
fn group(d: &ResourceDesc) -> String {
    match d.kind {
        // By size to a power of two, or every buffer would be a group of its own.
        kind::BUFFER => format!("buffers up to {} KB", (bytes(d).max(1024).next_power_of_two()) / 1024),
        _ => format!("{} {}", CLASSES[class(d)], describe(d)),
    }
}

/// Finds what only ever grows. Loading an area grows too, but it levels off or is freed again; a leak goes on.
#[derive(Default)]
struct Leaks {
    last: f64,
    /// Per group: size at the last look, size when it began to grow, looks in a row that it grew, MB last reported.
    seen: HashMap<String, (f64, f64, u32, f64)>,
}
impl Leaks {
    const EVERY: f64 = 30.0;
    const LOOKS: u32 = 6;
    const LEAST: f64 = 64.0;

    fn sample<'a>(&mut self, t: f64, groups: impl Iterator<Item = (&'a str, f64)>) -> Vec<String> {
        if t - self.last < Self::EVERY {
            return vec![];
        }
        self.last = t;
        let mut out = vec![];
        for (name, now) in groups {
            let Some(s) = self.seen.get_mut(name) else {
                self.seen.insert(name.into(), (now, now, 0, 0.0));
                continue;
            };
            if now > s.0 {
                s.2 += 1;
            } else {
                (s.1, s.2, s.3) = (now, 0, 0.0);
            }
            s.0 = now;
            let grown = now - s.1;
            if s.2 >= Self::LOOKS && grown >= Self::LEAST && grown >= s.3 * 1.5 {
                s.3 = grown;
                out.push(format!("[leak?] {name}: up {grown:.0} MB in {:.0} minutes without ever going down, now {now:.0} MB.", s.2 as f64 * Self::EVERY / 60.0));
            }
        }
        out
    }
}

#[derive(Default)]
pub struct Tracker {
    pub live: [(u64, u64); 3],
    made: (u32, u64),
    freed: (u32, u64),
    recent: HashMap<String, (u32, u64)>,
    /// What is alive, by kind, size and format.
    groups: HashMap<String, (u64, u64)>,
    leaks: Leaks,
    last_shared: Option<f64>,
    last_line: f64,
}

pub struct Limits {
    pub interval: f64,
    pub burst_mb: f64,
    pub spill_mb: f64,
}

impl Tracker {
    pub fn made(&mut self, d: &ResourceDesc) {
        let (n, live) = (bytes(d), &mut self.live[class(d)]);
        (live.0, live.1) = (live.0 + 1, live.1 + n);
        self.made = (self.made.0 + 1, self.made.1 + n);
        let name = group(d);
        let g = self.groups.entry(name.clone()).or_default();
        (g.0, g.1) = (g.0 + 1, g.1 + n);
        let g = self.recent.entry(name).or_default();
        (g.0, g.1) = (g.0 + 1, g.1 + n);
    }
    pub fn freed(&mut self, d: &ResourceDesc) {
        let (n, live) = (bytes(d), &mut self.live[class(d)]);
        (live.0, live.1) = (live.0.saturating_sub(1), live.1.saturating_sub(n));
        self.freed = (self.freed.0 + 1, self.freed.1 + n);
        if let Some(g) = self.groups.get_mut(&group(d)) {
            (g.0, g.1) = (g.0.saturating_sub(1), g.1.saturating_sub(n));
        }
    }
    /// Video memory in use that no resource of the game's explains: ReShade with its effects, the driver, other
    /// add-ons, and memory the game reserved but hasn't filled. Games that place textures over each other make it look smaller.
    pub fn outside(&self, u: &Usage) -> f64 {
        (u.vram + u.shared - self.live.iter().map(|l| l.1 as f64).sum::<f64>() / MB).max(0.0)
    }
    pub fn live_text(&self) -> String {
        CLASSES.iter().zip(self.live).map(|(c, (n, b))| format!("{c} {n} ({:.0} MB)", b as f64 / MB)).collect::<Vec<_>>().join(", ")
    }
    /// Call once a second, `t` in seconds. Gives the lines to log.
    pub fn tick(&mut self, t: f64, frame: u64, u: &Usage, l: &Limits) -> Vec<String> {
        let mut out = self.leaks.sample(t, self.groups.iter().map(|(k, v)| (k.as_str(), v.1 as f64 / MB)).chain([(OUTSIDE, self.outside(u))]));
        let (made, freed) = (std::mem::take(&mut self.made), std::mem::take(&mut self.freed));
        let recent = std::mem::take(&mut self.recent);
        let grown = u.shared - self.last_shared.replace(u.shared).unwrap_or(u.shared);
        let burst = made.1 as f64 / MB >= l.burst_mb;
        let spill = grown >= l.spill_mb;
        if !burst && !spill && t - self.last_line < l.interval {
            return out;
        }
        self.last_line = t;
        out.push(format!(
            "[mem] frame {frame} | RAM {:.0} MB | video memory {:.0} of {:.0} MB | in system RAM {:.0} MB ({grown:+.0}) | the game made: {} | not from the game: {:.0} MB | last second: made {} ({:.0} MB), freed {} ({:.0} MB)",
            u.ram, u.vram, u.vram_budget, u.shared, self.live_text(), self.outside(u), made.0, made.1 as f64 / MB, freed.0, freed.1 as f64 / MB
        ));
        if burst || spill {
            let what = [(burst, "BURST"), (spill, "SPILL into system RAM")].iter().filter(|w| w.0).map(|w| w.1).collect::<Vec<_>>().join(" and ");
            out.push(format!("[mem] {what}. What the game made in that second, largest first:"));
            let mut groups: Vec<_> = recent.into_iter().collect();
            groups.sort_by(|a, b| b.1.1.cmp(&a.1.1).then(a.0.cmp(&b.0)));
            out.extend(groups.iter().take(24).map(|(name, (n, b))| format!("[mem]   {n:5} x {name:<48} {:8.1} MB", *b as f64 / MB)));
        }
        out
    }
}

/// Asks Windows. `gpu`: vendor and device number of the card the game uses.
#[cfg(windows)]
pub fn read(gpu: (u32, u32)) -> Usage {
    use windows::Win32::Graphics::Dxgi::*;
    use windows::Win32::System::{ProcessStatus::*, Threading::GetCurrentProcess};
    use windows::core::Interface;
    thread_local!(static ADAPTER: std::cell::OnceCell<Option<IDXGIAdapter3>> = const { std::cell::OnceCell::new() });
    let mut u = Usage::default();
    // SAFETY: plain queries into structures of the right size.
    unsafe {
        let mut p = PROCESS_MEMORY_COUNTERS { cb: size_of::<PROCESS_MEMORY_COUNTERS>() as u32, ..Default::default() };
        if GetProcessMemoryInfo(GetCurrentProcess(), &mut p, p.cb).is_ok() {
            u.ram = p.WorkingSetSize as f64 / MB;
        }
        ADAPTER.with(|a| {
            let found = a.get_or_init(|| {
                let factory: IDXGIFactory1 = CreateDXGIFactory1().ok()?;
                (0..).map_while(|i| factory.EnumAdapters1(i).ok()).find(|a| a.GetDesc1().is_ok_and(|d| (d.VendorId, d.DeviceId) == gpu))?.cast().ok()
            });
            let Some(a) = found else { return };
            let mut i = DXGI_QUERY_VIDEO_MEMORY_INFO::default();
            if a.QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_LOCAL, &mut i).is_ok() {
                (u.vram, u.vram_budget) = (i.CurrentUsage as f64 / MB, i.Budget as f64 / MB);
            }
            if a.QueryVideoMemoryInfo(0, DXGI_MEMORY_SEGMENT_GROUP_NON_LOCAL, &mut i).is_ok() {
                u.shared = i.CurrentUsage as f64 / MB;
            }
        });
    }
    u
}
#[cfg(not(windows))]
pub fn read(_gpu: (u32, u32)) -> Usage {
    Usage::default()
}

#[cfg(test)]
mod tests {
    use super::*;
    const L: Limits = Limits { interval: 5.0, burst_mb: 64.0, spill_mb: 32.0 };

    #[test]
    fn sizes() {
        let tex = |k, w, h, d, f, levels| {
            let mut t = ResourceDesc::texture(k, w, h, d, f, 0);
            t.levels = levels;
            t
        };
        assert_eq!(bytes(&tex(3, 5120, 2160, 1, 10, 1)), 5120 * 2160 * 8);
        assert_eq!(bytes(&tex(3, 256, 256, 6, 98, 1)), 256 * 256 * 6);
        assert_eq!(bytes(&tex(3, 4, 4, 1, 71, 3)), 8 * 3); // blocks don't get smaller than 4x4
        assert_eq!(bytes(&tex(4, 160, 68, 128, 10, 1)), 160 * 68 * 128 * 8);
        assert_eq!(bytes(&ResourceDesc::buffer(5 << 32, 2, 0)), 5 << 32);
    }
    #[test]
    fn bursts_and_spills_are_listed_and_quiet_seconds_are_not() {
        let mut t = Tracker::default();
        assert_eq!(t.tick(10.0, 1, &Usage::default(), &L).len(), 1);
        assert!(t.tick(11.0, 2, &Usage::default(), &L).is_empty());
        let d = ResourceDesc::texture(3, 4096, 4096, 1, 28, 0);
        for _ in 0..3 {
            t.made(&d);
        }
        let lines = t.tick(12.0, 3, &Usage::default(), &L);
        assert!(lines[1].contains("BURST") && lines[2].contains("3 x textures 4096x4096 rgba8") && lines[2].contains("192.0 MB"), "{lines:?}");
        t.freed(&d);
        assert_eq!(t.live[1], (2, 2 * 4096 * 4096 * 4));
        assert!(t.tick(13.0, 4, &Usage { shared: 100.0, ..Default::default() }, &L)[1].contains("SPILL"));
    }
    /// One made-up play session of ten minutes: what is reported as a leak?
    fn session(mut each_30s: impl FnMut(u32, &mut Tracker) -> f64) -> Vec<String> {
        let mut t = Tracker::default();
        let quiet = Limits { interval: 1e9, burst_mb: 1e9, spill_mb: 1e9 };
        t.last_line = 1e9;
        (1..=20).flat_map(|i| {
            let vram = each_30s(i, &mut t);
            t.tick(i as f64 * 30.0, 0, &Usage { vram, ..Default::default() }, &quiet)
        }).collect()
    }
    #[test]
    fn a_leak_of_the_games_is_found() {
        let d = ResourceDesc::texture(3, 5120, 2160, 1, 10, usage::RENDER_TARGET);
        let found = session(|i, t| {
            t.made(&d);
            i as f64 * bytes(&d) as f64 / MB
        });
        assert!(!found.is_empty() && found.len() < 6 && found.iter().all(|l| l.contains("render targets 5120x2160 rgba16f")), "{found:?}");
    }
    #[test]
    fn a_leak_outside_the_game_is_told_apart() {
        let found = session(|i, _| 1000.0 + i as f64 * 100.0);
        assert!(!found.is_empty() && found.iter().all(|l| l.contains("isn't from the game")), "{found:?}");
    }
    #[test]
    fn streaming_and_a_steady_effect_are_not_leaks() {
        let d = ResourceDesc::texture(3, 4096, 4096, 1, 98, 0);
        let found = session(|i, t| {
            if i % 5 != 0 { t.made(&d) } else { (0..4).for_each(|_| t.freed(&d)) }
            3000.0
        });
        assert!(found.is_empty(), "{found:?}");
    }
}
