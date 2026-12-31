//! Which denoiser a card, an API and the files next to the add-on allow. The denoisers themselves come with their SDKs.
use crate::reshade::GraphicsApi;

#[derive(Clone, Copy, Debug, PartialEq, Eq)]
pub enum Denoiser {
    Relax,
    Reblur,
    RayReconstruction,
    RayRegeneration,
    Off,
}
use Denoiser::*;

#[derive(Clone, Copy, Debug)]
pub struct System {
    pub api: GraphicsApi,
    /// NVIDIA with ray-tracing cores (GeForce RTX).
    pub rtx: bool,
    /// Radeon RX 9000 or newer.
    pub rx9000: bool,
    /// `nvngx_dlssd.dll` is next to the add-on.
    pub dlssd_file: bool,
    /// AMD's denoiser library is next to the add-on.
    pub ray_regen_file: bool,
}

/// None when it can run, else why not.
pub fn obstacle(d: Denoiser, s: &System) -> Option<&'static str> {
    match d {
        RayReconstruction if !s.rtx => Some("needs a GeForce RTX card"),
        RayReconstruction if !s.dlssd_file => Some("needs NVIDIA's nvngx_dlssd.dll next to the add-on"),
        RayRegeneration if s.api != GraphicsApi::D3d12 => Some("AMD makes it for Direct3D 12 only"),
        RayRegeneration if !s.rx9000 => Some("needs a Radeon RX 9000 or newer"),
        RayRegeneration if !s.ray_regen_file => Some("needs AMD's Ray Regeneration library next to the add-on"),
        _ => None,
    }
}

/// `choice` is the setting's position in `settings::DENOISERS`. Gives what will run, and why if it isn't what was asked for.
pub fn choose(choice: u32, s: &System) -> (Denoiser, Option<&'static str>) {
    let asked = match choice {
        1 => Relax,
        2 => Reblur,
        3 => RayReconstruction,
        4 => RayRegeneration,
        5 => Off,
        _ => return ([RayReconstruction, RayRegeneration].into_iter().find(|&d| obstacle(d, s).is_none()).unwrap_or(Relax), None),
    };
    match obstacle(asked, s) {
        None => (asked, None),
        why => (Relax, why),
    }
}

#[cfg(test)]
mod tests {
    use super::*;
    const RTX: System = System { api: GraphicsApi::Vulkan, rtx: true, rx9000: false, dlssd_file: true, ray_regen_file: false };
    const RADEON: System = System { api: GraphicsApi::D3d12, rtx: false, rx9000: true, dlssd_file: false, ray_regen_file: true };

    #[test]
    fn automatic_takes_the_best_that_runs() {
        assert_eq!(choose(0, &RTX).0, RayReconstruction);
        assert_eq!(choose(0, &System { dlssd_file: false, ..RTX }).0, Relax);
        assert_eq!(choose(0, &RADEON).0, RayRegeneration);
        assert_eq!(choose(0, &System { api: GraphicsApi::Vulkan, ..RADEON }).0, Relax);
    }
    #[test]
    fn an_impossible_choice_falls_back_with_a_reason() {
        assert_eq!(choose(4, &RTX), (Relax, Some("AMD makes it for Direct3D 12 only")));
        assert_eq!(choose(3, &RADEON), (Relax, Some("needs a GeForce RTX card")));
        assert_eq!(choose(2, &RTX), (Reblur, None));
    }
}
