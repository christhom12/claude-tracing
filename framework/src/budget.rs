//! How much video memory the add-on may use. The game comes first: what the add-on holds shrinks before Windows has
//! to move the game's textures into system RAM. All sizes in MB.

/// Kept free of everyone, for what the game loads next.
const RESERVE: f64 = 512.0;
/// Growing back needs this much more room than staying does, so it doesn't swing to and fro.
const REGROW: f64 = 256.0;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Action {
    Keep,
    Grow,
    /// Give up this many MB, distant geometry first, then the resolution of the traced light.
    Shrink(u32),
}

/// `used` is the whole process (the game, ReShade and the add-on) and `ours` the add-on's part of it.
/// `spilled`: how much system RAM use grew in the last second.
pub fn decide(used: f64, budget: f64, ours: f64, spilled: f64) -> Action {
    if budget <= 0.0 {
        return Action::Keep; // Windows didn't say
    }
    let over = (used + RESERVE - budget).max(if spilled > 32.0 { spilled } else { 0.0 });
    if over > 0.0 {
        return if ours > 0.0 { Action::Shrink(over.min(ours).ceil() as u32) } else { Action::Keep };
    }
    if budget - used > RESERVE + REGROW { Action::Grow } else { Action::Keep }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn the_game_comes_first() {
        assert_eq!(decide(9000., 15000., 1500., 0.), Action::Grow);
        assert_eq!(decide(14300., 15000., 1500., 0.), Action::Keep);
        assert_eq!(decide(14800., 15000., 1500., 0.), Action::Shrink(312));
        assert_eq!(decide(16500., 15000., 1500., 0.), Action::Shrink(1500)); // never more than it has
        assert_eq!(decide(12000., 15000., 1500., 200.), Action::Shrink(200)); // spilling although there seems to be room
        assert_eq!(decide(16500., 15000., 0., 0.), Action::Keep);
        assert_eq!(decide(1., 0., 5., 0.), Action::Keep);
    }
    #[test]
    fn shrinking_settles() {
        let (game, budget, mut ours) = (13500., 15000., 1800.);
        let mut last = Action::Grow;
        for _ in 0..20 {
            last = decide(game + ours, budget, ours, 0.);
            match last {
                Action::Shrink(n) => ours -= n as f64,
                Action::Grow => ours += 128.,
                Action::Keep => break,
            }
        }
        assert_eq!(last, Action::Keep);
        assert!(game + ours + RESERVE <= budget);
    }
}
