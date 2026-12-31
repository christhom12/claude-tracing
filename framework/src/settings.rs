//! One table drives `ReShade.ini` (section `[CLAUDETRACING]`), the window, the defaults and the presets.
//! To add an option: one line in `options!`. Same idea as the other Claude Tracing add-ons.
use std::sync::atomic::{AtomicU32, Ordering::Relaxed};

pub const SECTION: &str = "CLAUDETRACING";

#[derive(Clone, Copy, Debug, PartialEq)]
pub enum Kind {
    Check,
    Int,
    Float,
    List(&'static [&'static str]),
    /// F1 to F12, kept as a virtual key code.
    Key,
}

pub struct Opt {
    pub section: &'static str,
    pub key: &'static str,
    pub label: &'static str,
    pub kind: Kind,
    pub default: f32,
    pub lo: f32,
    pub hi: f32,
    pub fmt: &'static str,
    pub tip: &'static str,
    /// False: saved and tested offline, but nothing in the game uses it yet. Shown greyed out.
    pub live: bool,
}

macro_rules! options {
    ($($section:literal $live:literal { $($id:ident $kind:expr, $label:literal, $def:expr, $lo:expr, $hi:expr, $fmt:literal, $tip:literal;)* })*) => {
        #[derive(Clone, Copy, Debug, PartialEq, Eq)]
        #[repr(usize)]
        pub enum Id { $($($id,)*)* }
        pub static OPTIONS: &[Opt] = &[$($(Opt {
            section: $section, key: stringify!($id), label: $label, kind: $kind, default: $def as f32,
            lo: $lo as f32, hi: $hi as f32, fmt: $fmt, tip: $tip, live: $live,
        },)*)*];
    };
}
use Kind::*;

pub const SHOW: &[&str] = &["On", "Left half off", "Light only", "Agreement"];
pub const DENOISERS: &[&str] = &["Automatic", "RELAX", "REBLUR", "DLSS Ray Reconstruction", "FSR Ray Regeneration", "Off"];

options! {
    "Graphics test" true {
        RtDevice Check, "Ray tracing in the game's device (from the next start)", 0, 0, 1, "", "Only for Vulkan: asks for ray tracing while the game makes its device. If the driver refuses, the game gets exactly what it asked for. Direct3D 12 doesn't need this.";
        SafeSeconds Int, "Safe test: seconds per feature", 5, 1, 30, "%d s", "Longer gives steadier numbers. Stand still, away from people and animals.";
    }
    "Traced light (preview)" true {
        RayTracing Check, "Traced light in the finished picture", 0, 0, 1, "", "Sky light that is blocked and light that comes back from things, traced through the world. It changes the finished picture, so menus and maps are changed too: a preview until the right place inside the game's frame is known.";
        LiveReady Check, "Get ready for it (from the next start)", 0, 0, 1, "", "Follows what the game's draws read, and on Vulkan lets the game's meshes be copied. Needed for the traced light. On Vulkan also tick \"Ray tracing in the game's device\".";
        Show List(SHOW), "Show", 0, 0, 3, "", "Light only: grey is no change. Agreement: green where the world for rays is what the game shows, red where something is missing in it; there the picture is left alone.";
        Strength Float, "Strength", 1, 0, 1, "%.2f", "0: the game's own picture.";
        CompareKey Key, "Key: on and off", 0x77, 0x70, 0x7B, "", "To compare.";
        SunFound Check, "Sun where the game's shadows come from", 1, 0, 1, "", "Read from the camera that the game draws its sun and moon shadows with. If the window says it wasn't found, the two settings below are used.";
        SunHeight Float, "Sun: height", 45, 0, 90, "%.0f degrees", "By hand: as high as the game's sun.";
        SunAround Float, "Sun: direction", 0, 0, 360, "%.0f degrees", "Turn it until traced shadows in \"Light only\" fall as the game's do.";
        SunPart Float, "Sun compared with the sky", 3, 0, 20, "%.1f", "How many times brighter the sun lights the ground than the sky does. 0 when it is hidden.";
        Least Float, "A world has at least", 20, 0, 500, "%.0f thousand triangles", "With less it is a menu, a map or a book, and the picture stays as it is.";
        WorldDistance Float, "World up to", 500, 50, 5000, "%.0f m", "Things further away are not kept for rays. Less saves video memory.";
    }
    "Ray tracing" true {
        RaysPerPixel Int, "Rays per pixel", 1, 1, 16, "%d", "Paths started at each pixel. Cost rises in step with it.";
        Bounces Int, "Bounces", 1, 0, 16, "%d", "How often light is followed from surface to surface. 0: direct light only. Path tracing: 8 or more.";
        RayDistance Float, "Ray distance", 500, 10, 5000, "%.0f m", "How far a ray looks before it takes the sky.";
        RenderScale Float, "Resolution of the traced light", 0.5, 0.25, 1, "%.2f", "Of the game's render resolution.";
        Firefly Float, "Limit for bright dots", 10, 0, 100, "%.0f", "Bounce light brighter than this is held back. 0: no limit (exact, but noisy).";
    }
    "Sun" true {
        SunShadows Check, "Sun and moon shadows", 1, 0, 1, "", "One ray to a random point of the sun's disc: sharp where things touch, soft further away.";
        SunSize Float, "Size of the sun", 0.53, 0, 5, "%.2f degrees", "0.53 is the real one. Larger: softer shadows.";
    }
    "Lamps" false {
        LampShadows Check, "Lamp shadows", 1, 0, 1, "", "Lanterns, fires and windows.";
        LampCandidates Int, "Lamps looked at per ray", 8, 1, 32, "%d", "Of all lamps, fires and flashes this many are weighed, and a shadow ray goes to the one that matters most there. More: less noise in towns at night.";
    }
    "Bounce light" true {
        GiStrength Float, "Strength", 1, 0, 2, "%.2f", "1 is physically right. 0 keeps the game's own.";
        Ambient Check, "The game's ambient at the last bounce", 1, 0, 1, "", "Stands in for the bounces that aren't traced. Off for path tracing.";
        AoDistance Float, "Occlusion distance", 2, 0.1, 20, "%.1f m", "How far things darken that ambient light.";
    }
    "Reflections" false {
        ReflStrength Float, "Strength", 1, 0, 2, "%.2f", "";
        ReflRoughness Float, "Up to roughness", 0.4, 0, 1, "%.2f", "Rougher surfaces are treated as matt. Wet mud and water are about 0.05 to 0.3, dry ground 0.8 and more. 1: everything.";
    }
    "Water" false {
        Water Check, "Real reflection and refraction", 0, 0, 1, "", "Rays go through the game's own waves: the ground is seen through them, bent, and darker with depth. Off: the game's own water.";
        Caustics Check, "Caustics", 0, 0, 1, "", "The bright net of sunlight on the ground under water, from the waves that are really there.";
        CausticsRange Float, "Caustics up to", 20, 5, 100, "%.0f m", "Around the camera. Further makes them coarser.";
    }
    "Denoiser" false {
        Denoiser List(DENOISERS), "Denoiser", 0, 0, 5, "", "Ray Reconstruction needs an RTX card, Ray Regeneration a Radeon RX 9000 and Direct3D 12. RELAX and REBLUR work on any card.";
    }
    "Memory log" true {
        LogInterval Float, "Write a line every", 5, 1, 60, "%.0f s", "Memory, video memory, and what the game made and freed.";
        BurstMb Int, "Burst: the game makes more than", 256, 8, 4096, "%d MB in a second", "Then what it made in that second is listed.";
        SpillMb Int, "Spill: system RAM use grows by", 64, 8, 4096, "%d MB in a second", "Video memory moved into system RAM because the card is full.";
    }
    "Frame capture" true {
        CaptureCamera Check, "Look for the camera", 1, 0, 1, "", "Searches the game's upload buffers for projection matrices during a capture. The game stands still for a moment.";
        CaptureReads Check, "What draws read (from the next start)", 1, 0, 1, "", "Follows the game's descriptor tables, so that a capture can say which constants and textures each kind of draw uses, and where objects stand. Costs a little on the processor. Off once a game's profile is done.";
        CaptureKey Key, "Key", 0x71, 0x70, 0x7B, "", "Writes one frame's passes to claudetracing_frame_N.txt next to the add-on.";
    }
}

const COUNT: usize = OPTIONS.len();
/// Values as the bits of an f32. Starts empty; `load` fills it.
static VALUES: [AtomicU32; COUNT] = [const { AtomicU32::new(0) }; COUNT];

/// A value brought into what its option allows. None for things that aren't numbers.
pub fn clean(o: &Opt, v: f32) -> Option<f32> {
    let v = v.is_finite().then(|| v.clamp(o.lo, o.hi))?;
    Some(if o.kind == Float { v } else { v.round() })
}
pub fn get(id: Id) -> f32 {
    f32::from_bits(VALUES[id as usize].load(Relaxed))
}
pub fn value(i: usize) -> f32 {
    f32::from_bits(VALUES[i].load(Relaxed))
}
pub fn on(id: Id) -> bool {
    get(id) != 0.0
}
fn put(i: usize, v: f32) {
    VALUES[i].store(v.to_bits(), Relaxed)
}
/// Sets and saves.
pub fn set(i: usize, v: f32) {
    let Some(v) = clean(&OPTIONS[i], v) else { return };
    put(i, v);
    if let Some(api) = crate::reshade::api() {
        api.set_config(SECTION, OPTIONS[i].key, &v.to_string());
    }
}
pub fn load(read: impl Fn(&str) -> Option<String>) {
    for (i, o) in OPTIONS.iter().enumerate() {
        let saved = read(o.key).and_then(|s| s.trim().parse().ok()).and_then(|v| clean(o, v));
        put(i, saved.unwrap_or(o.default));
    }
}
pub fn reset() {
    for (i, o) in OPTIONS.iter().enumerate() {
        set(i, o.default);
    }
}

pub struct Preset {
    pub name: &'static str,
    pub values: &'static [(Id, f32)],
}
/// From a light touch to full path tracing. Strengths stay the player's own.
pub static PRESETS: &[Preset] = &[
    Preset { name: "Light", values: &[
        (Id::RaysPerPixel, 1.), (Id::Bounces, 0.), (Id::RayDistance, 200.), (Id::RenderScale, 0.5), (Id::Firefly, 5.),
        (Id::SunShadows, 1.), (Id::LampShadows, 0.), (Id::Ambient, 1.), (Id::ReflRoughness, 0.),
    ] },
    Preset { name: "Balanced", values: &[
        (Id::RaysPerPixel, 1.), (Id::Bounces, 1.), (Id::RayDistance, 500.), (Id::RenderScale, 0.5), (Id::Firefly, 10.),
        (Id::SunShadows, 1.), (Id::LampShadows, 1.), (Id::Ambient, 1.), (Id::ReflRoughness, 0.4),
    ] },
    Preset { name: "High", values: &[
        (Id::RaysPerPixel, 2.), (Id::Bounces, 3.), (Id::RayDistance, 1500.), (Id::RenderScale, 1.), (Id::Firefly, 20.),
        (Id::SunShadows, 1.), (Id::LampShadows, 1.), (Id::Ambient, 1.), (Id::ReflRoughness, 0.7),
    ] },
    Preset { name: "Path tracing", values: &[
        (Id::RaysPerPixel, 2.), (Id::Bounces, 8.), (Id::RayDistance, 5000.), (Id::RenderScale, 1.), (Id::Firefly, 0.),
        (Id::SunShadows, 1.), (Id::LampShadows, 1.), (Id::Ambient, 0.), (Id::ReflRoughness, 1.),
    ] },
];

/// What the shader needs, as `Settings` in shaders/trace.wgsl.
#[repr(C)]
#[derive(Clone, Copy, Debug, PartialEq)]
pub struct TraceSettings {
    pub rays: u32,
    pub bounces: u32,
    pub flags: u32,
    pub ray_distance: f32,
    pub ao_distance: f32,
    pub gi_strength: f32,
    pub refl_strength: f32,
    pub refl_roughness: f32,
    pub firefly: f32,
    /// Cosine of the sun's angular radius.
    pub sun_cos: f32,
    pub lamp_candidates: u32,
    pub caustics_range: f32,
}
pub const FLAG_SUN_SHADOWS: u32 = 1;
pub const FLAG_LAMP_SHADOWS: u32 = 2;
pub const FLAG_AMBIENT: u32 = 4;
pub const FLAG_WATER: u32 = 8;
pub const FLAG_CAUSTICS: u32 = 16;
pub const FLAG_ADDED: u32 = 32;

/// The shader's settings from any source of values: the live ones, or defaults with a preset on top.
pub fn trace_settings(v: impl Fn(Id) -> f32) -> TraceSettings {
    let flag = |id, bit| if v(id) != 0.0 { bit } else { 0 };
    TraceSettings {
        rays: v(Id::RaysPerPixel) as u32,
        bounces: v(Id::Bounces) as u32,
        flags: flag(Id::SunShadows, FLAG_SUN_SHADOWS) | flag(Id::LampShadows, FLAG_LAMP_SHADOWS) | flag(Id::Ambient, FLAG_AMBIENT) | flag(Id::Water, FLAG_WATER) | flag(Id::Caustics, FLAG_CAUSTICS),
        ray_distance: v(Id::RayDistance),
        ao_distance: v(Id::AoDistance),
        gi_strength: v(Id::GiStrength),
        refl_strength: v(Id::ReflStrength),
        refl_roughness: v(Id::ReflRoughness),
        firefly: v(Id::Firefly),
        sun_cos: (v(Id::SunSize) * 0.5).to_radians().cos(),
        lamp_candidates: v(Id::LampCandidates) as u32,
        caustics_range: v(Id::CausticsRange),
    }
}
pub fn preset_value(p: &Preset, id: Id) -> f32 {
    p.values.iter().find(|x| x.0 == id).map_or(OPTIONS[id as usize].default, |x| x.1)
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn defaults_and_presets_are_within_limits() {
        for o in OPTIONS {
            assert_eq!(clean(o, o.default), Some(o.default), "{}", o.key);
        }
        for p in PRESETS {
            for &(id, v) in p.values {
                assert_eq!(clean(&OPTIONS[id as usize], v), Some(v), "{} {:?}", p.name, id);
            }
        }
    }
    #[test]
    fn nothing_changes_the_picture_until_switched_on() {
        assert_eq!(OPTIONS[Id::RtDevice as usize].default, 0.0);
        assert_eq!(OPTIONS[Id::Water as usize].default + OPTIONS[Id::Caustics as usize].default, 0.0);
        assert_eq!(OPTIONS[Id::RayTracing as usize].default, 0.0);
    }
    #[test]
    fn broken_ini_values_are_harmless() {
        let ini = |k: &str| match k {
            "Bounces" => Some("9999".into()),
            "RaysPerPixel" => Some("NaN".into()),
            "GiStrength" => Some("abc".into()),
            "RayDistance" => Some(" 750 ".into()),
            _ => None,
        };
        load(ini);
        assert_eq!((get(Id::Bounces), get(Id::RaysPerPixel), get(Id::GiStrength), get(Id::RayDistance)), (16., 1., 1., 750.));
    }
}
