//! A note on disk while something risky runs. If the game ends before the note is taken away, the next start finds it,
//! and leaves that feature off. So a crash can happen once, not at every start.
use std::path::{Path, PathBuf};

/// For the tests in the window, and for the start with ray tracing in the game's device. Apart, as both can be under way.
pub const TEST: &str = "claudetracing_running.txt";
pub const START: &str = "claudetracing_starting.txt";

pub struct Guard(PathBuf);
impl Guard {
    pub fn new(dir: &Path, note: &str) -> Self {
        Self(dir.join(note))
    }
    /// What was running when the game last ended without finishing it. Asking takes the note away.
    pub fn left_over(&self) -> Option<String> {
        let what = std::fs::read_to_string(&self.0).ok()?;
        let _ = std::fs::remove_file(&self.0);
        Some(what)
    }
    /// False when the note can't be written: then the risky thing must not run.
    pub fn begin(&self, what: &str) -> bool {
        use std::io::Write;
        std::fs::File::create(&self.0).and_then(|mut f| f.write_all(what.as_bytes()).and_then(|()| f.sync_all())).is_ok()
    }
    pub fn end(&self) {
        let _ = std::fs::remove_file(&self.0);
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn only_a_crash_leaves_a_note() {
        let dir = std::env::temp_dir().join(format!("claudetracing_guard_{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let g = Guard::new(&dir, TEST);
        assert_eq!(g.left_over(), None);
        assert!(g.begin("the graphics test"));
        g.end();
        assert_eq!(g.left_over(), None);
        assert!(g.begin("the graphics test")); // and the game crashes
        assert_eq!(Guard::new(&dir, TEST).left_over().as_deref(), Some("the graphics test"));
        assert_eq!(g.left_over(), None, "said once");
        assert!(Guard::new(&dir, START).begin("the start"));
        g.end();
        assert!(Guard::new(&dir, START).left_over().is_some(), "one note leaves the other alone");
        assert!(!Guard::new(&dir.join("missing"), TEST).begin("x"));
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
