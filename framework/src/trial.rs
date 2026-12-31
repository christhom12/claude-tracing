//! The safe test's order of work: the game alone, then one feature after the other, then the game alone again. Each is
//! measured for some seconds, and one that harms the game is ended early and the next one tried. Only numbers go in and
//! orders come out, so all of it is tested without a game.
use crate::memory::Usage;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Order {
    /// Nothing of ours runs.
    Alone,
    Run(usize),
    Done,
}

#[derive(Clone, Copy)]
pub struct Limits {
    /// Seconds to calm down after each change, and to measure.
    pub settle: f64,
    pub measure: f64,
    /// Ended when frames take this many times as long as the game alone, and are also longer than `slow_ms`.
    pub times: f32,
    pub slow_ms: f32,
    /// Ended when this much more has moved into system RAM.
    pub spill_mb: f64,
}
impl Limits {
    pub fn seconds(measure: f64) -> Self {
        Self { settle: (measure * 0.4).min(2.0), measure, times: 3.0, slow_ms: 34.0, spill_mb: 256.0 }
    }
}

#[derive(Default, Clone)]
struct Look {
    ms: Vec<f32>,
    vram: f64,
    shared: f64,
    stalls: u32,
    ended: Option<String>,
}
impl Look {
    fn sorted(&self) -> Vec<f32> {
        let mut v = self.ms.clone();
        v.sort_by(f32::total_cmp);
        v
    }
    fn median(&self) -> f32 {
        self.sorted().get(self.ms.len() / 2).copied().unwrap_or(0.0)
    }
    /// The average of the slowest hundredth: what is felt as stutter.
    fn slowest(&self) -> f32 {
        let v = self.sorted();
        let n = v.len().div_ceil(100);
        v[v.len() - n..].iter().sum::<f32>() / n.max(1) as f32
    }
}

pub struct Trial {
    names: Vec<String>,
    limits: Limits,
    /// 0: the game alone. Then the features, and the game alone once more.
    looks: Vec<Look>,
    began: f64,
    last: Option<f64>,
}
/// Longer than this isn't a slow frame, but loading, a minimised window or a hang.
const STALL_MS: f32 = 1000.0;

impl Trial {
    pub fn new(names: Vec<String>, limits: Limits) -> Self {
        Self { names, limits, looks: vec![Look::default()], began: 0.0, last: None }
    }
    fn order(&self) -> Order {
        match self.looks.len() - 1 {
            0 => Order::Alone,
            i if i <= self.names.len() => Order::Run(i - 1),
            i if i == self.names.len() + 1 => Order::Alone,
            _ => Order::Done,
        }
    }
    pub fn progress(&self) -> f32 {
        (self.looks.len() - 1) as f32 / (self.names.len() + 2) as f32
    }
    /// Once per frame, `t` in seconds. What to run in this frame.
    pub fn frame(&mut self, t: f64, u: &Usage) -> Order {
        if self.order() == Order::Done {
            return Order::Done;
        }
        let Some(last) = self.last.replace(t) else {
            self.began = t;
            return self.order();
        };
        let (running, first, l) = (matches!(self.order(), Order::Run(_)), self.looks[0].clone(), self.limits);
        let now = self.looks.last_mut().unwrap();
        let settled = t - self.began >= l.settle;
        if settled {
            let ms = ((t - last) * 1000.0) as f32;
            if ms > STALL_MS {
                now.stalls += 1;
            } else {
                now.ms.push(ms);
            }
            (now.vram, now.shared) = (now.vram.max(u.vram), now.shared.max(u.shared));
        }
        if running && settled {
            let recent = &now.ms[now.ms.len().saturating_sub(20)..];
            let mean = recent.iter().sum::<f32>() / recent.len().max(1) as f32;
            now.ended = if recent.len() == 20 && mean > l.slow_ms.max(first.median() * l.times) {
                Some(format!("too slow, {mean:.0} ms a frame"))
            } else if now.shared > first.shared + l.spill_mb {
                Some(format!("{:.0} MB moved into system RAM", now.shared - first.shared))
            } else if now.stalls >= 2 {
                Some("the game stood still twice".into())
            } else {
                None
            };
        }
        // A slow game still gives enough frames to say something, but not for ever.
        let enough = t - self.began >= l.settle + l.measure && (now.ms.len() >= 10 || t - self.began >= 4.0 * (l.settle + l.measure));
        if enough || now.ended.is_some() {
            self.looks.push(Look::default());
            self.began = t;
        }
        self.order()
    }

    /// What is known so far.
    pub fn report(&self) -> String {
        let first = &self.looks[0];
        let mut s = format!("{:<34} {:>9} {:>9} {:>9} {:>11} {:>11}  result\n", "", "ms/frame", "slowest%", "added ms", "added VRAM", "added spill");
        let last = self.names.len() + 1;
        for (i, l) in self.looks.iter().enumerate().take(last + 1) {
            if l.ms.is_empty() && l.ended.is_none() {
                continue; // not begun, or not yet measured
            }
            let name = if i == 0 { "the game alone" } else if i == last { "the game alone, afterwards" } else { &self.names[i - 1] };
            let result = l.ended.as_ref().map_or("ok".into(), |e| format!("ENDED: {e}"));
            let stalls = if l.stalls > 0 { format!(", stood still {} times", l.stalls) } else { String::new() };
            s += &format!("{name:<34} {:9.2} {:9.2} {:+9.2} {:+8.0} MB {:+8.0} MB  {result}{stalls}\n", l.median(), l.slowest(), l.median() - first.median(), l.vram - first.vram, l.shared - first.shared);
        }
        if let Some(l) = self.looks.get(last).filter(|_| self.order() == Order::Done) {
            let kept = l.vram + l.shared - first.vram - first.shared;
            s += &if kept > 256.0 { format!("{kept:.0} MB of video memory were not given back. The game may have loaded something, or it is a leak.\n") } else { "The video memory was given back.\n".into() };
        }
        s
    }
    pub fn all_ran(&self) -> bool {
        self.order() == Order::Done && self.looks.iter().all(|l| l.ended.is_none())
    }
}

#[cfg(test)]
mod tests {
    use super::*;

    /// A made-up game at 100 frames a second. `with` gives, per feature, the milliseconds a frame takes and the memory.
    fn play(names: &[&str], with: impl Fn(Order, u32) -> (f64, Usage)) -> (Trial, Vec<Order>) {
        let mut trial = Trial::new(names.iter().map(|n| n.to_string()).collect(), Limits::seconds(2.0));
        let (mut t, mut seen, mut n) = (100.0, vec![Order::Alone], 0);
        for _ in 0..100_000 {
            let now = *seen.last().unwrap();
            let (ms, u) = with(now, n);
            t += ms / 1000.0;
            n += 1;
            let o = trial.frame(t, &u);
            if o != now {
                n = 0;
                seen.push(o);
            }
            if o == Order::Done {
                break;
            }
        }
        (trial, seen)
    }
    const GAME: Usage = Usage { ram: 9000., vram: 9000., vram_budget: 15000., shared: 300. };

    #[test]
    fn each_feature_by_itself_with_its_cost() {
        let (t, seen) = play(&["a", "b"], |o, n| match o {
            Order::Run(0) => (12.0, Usage { vram: 9500., ..GAME }),
            Order::Run(_) => (if n % 40 == 0 { 40.0 } else { 15.0 }, GAME),
            _ => (10.0, GAME),
        });
        assert_eq!(seen, [Order::Alone, Order::Run(0), Order::Run(1), Order::Alone, Order::Done]);
        assert!(t.all_ran());
        let r = t.report();
        println!("{r}");
        let line = |name: &str| r.lines().find(|l| l.starts_with(name)).unwrap().split_whitespace().map(String::from).collect::<Vec<_>>();
        assert_eq!(line("a ")[1..7], ["12.00", "12.00", "+2.00", "+500", "MB", "+0"]);
        assert_eq!(line("b ")[1..4], ["15.00", "40.00", "+5.00"], "stutter shows although the median hides it");
        assert!(r.contains("was given back"));
    }
    #[test]
    fn what_harms_the_game_is_ended_and_the_rest_still_runs() {
        let (t, seen) = play(&["slow", "spills", "stands still", "fine"], |o, _| match o {
            Order::Run(0) => (90.0, GAME),
            Order::Run(1) => (12.0, Usage { shared: 900., ..GAME }),
            Order::Run(2) => (1500.0, GAME),
            _ => (10.0, GAME),
        });
        assert_eq!(seen.len(), 7);
        let r = t.report();
        println!("{r}");
        for part in ["ENDED: too slow, 90 ms", "ENDED: 600 MB moved", "ENDED: the game stood still"] {
            assert!(r.contains(part), "{part}");
        }
        assert!(!t.all_ran() && r.lines().any(|l| l.starts_with("fine") && l.contains("ok")));
    }
    #[test]
    fn a_slow_game_is_not_blamed_on_the_feature_and_kept_memory_is_said() {
        let (t, _) = play(&["a"], |o, _| (45.0, if o == Order::Alone { GAME } else { Usage { vram: 9400., ..GAME } }));
        assert!(t.all_ran(), "{}", t.report());
        let after = std::cell::Cell::new(false);
        let (t, _) = play(&["a"], |o, _| {
            after.set(after.get() || o != Order::Alone);
            (10.0, if after.get() { Usage { vram: 9900., ..GAME } } else { GAME })
        });
        assert!(t.report().contains("900 MB of video memory were not given back"));
    }
}
