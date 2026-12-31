//! Per-game profiles: only what each game needs identified. The framework itself knows no game, and an unknown
//! one gets the generic profile, where the memory log and the frame capture still work.

pub struct Profile {
    /// Lower-case file name of the game.
    pub exe: &'static str,
    pub name: &'static str,
    pub notes: &'static str,
    /// CRC32 of shaders found with a frame capture. None: not found yet.
    pub tonemap: Option<u32>,
    pub volumetrics: Option<u32>,
}

pub static PROFILES: &[Profile] = &[Profile {
    exe: "rdr2.exe",
    name: "Red Dead Redemption 2",
    notes: "Story mode only: add-ons can get an account banned online. Direct3D 12 and Vulkan both work; pick the API in the game's graphics settings. \
            Not mapped yet: take a frame capture outdoors by day, one at night with lamps, and one in fog.",
    tonemap: None,
    volumetrics: None,
}];
pub static GENERIC: Profile = Profile {
    exe: "",
    name: "Any DX12 or Vulkan game",
    notes: "No profile for this game yet: the memory log and the frame capture work.",
    tonemap: None,
    volumetrics: None,
};

pub fn find(exe: &str) -> &'static Profile {
    PROFILES.iter().find(|p| p.exe.eq_ignore_ascii_case(exe)).unwrap_or(&GENERIC)
}

/// Is RenoDX loaded? Then HDR output and tonemapping are its job, and formats and shader names in a capture may be its own.
pub fn is_renodx(module_file: &str) -> bool {
    module_file.to_ascii_lowercase().contains("renodx")
}

#[cfg(test)]
mod tests {
    use super::*;
    #[test]
    fn games_and_mods_are_recognized() {
        assert_eq!(find("RDR2.exe").name, "Red Dead Redemption 2");
        assert_eq!(find("other.exe").exe, "");
        assert!(is_renodx("renodx-rdr2.addon64") && !is_renodx("dxgi.dll"));
    }
}
