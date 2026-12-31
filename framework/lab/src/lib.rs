//! Tests and pictures of the renderer (src/render.rs) without a game.
pub mod game;
pub use claude_tracing::render::*;
use claude_tracing::settings::{self, TraceSettings};

/// A preset by name, everything else at its default.
pub fn preset(name: &str) -> TraceSettings {
    let p = settings::PRESETS.iter().find(|p| p.name == name).expect("a preset");
    settings::trace_settings(|id| settings::preset_value(p, id))
}

pub struct Lab {
    renderer: Renderer,
    pub card: String,
}
impl std::ops::Deref for Lab {
    type Target = Renderer;
    fn deref(&self) -> &Renderer {
        &self.renderer
    }
}
impl Lab {
    /// LAB_API=dx12: Direct3D 12 on Microsoft's software card, with the shader compiler at LAB_DXC.
    pub fn new() -> Self {
        let dx12 = std::env::var("LAB_API").is_ok_and(|v| v == "dx12");
        let (renderer, card) = claude_tracing::device::own(dx12, dx12, std::env::var("LAB_DXC").ok()).expect("a card with ray queries, or a software one (mesa-vulkan-drivers on Linux)");
        assert_eq!(renderer.fault(), None);
        Self { renderer, card }
    }
}
impl Default for Lab {
    fn default() -> Self {
        Self::new()
    }
}

/// The shaders as each API gets them: SPIR-V for Vulkan, HLSL for Direct3D 12.
pub fn translate(code: &str) -> (Vec<u32>, String) {
    use naga::{back, valid};
    let module = naga::front::wgsl::Frontend::new_with_options(naga::front::wgsl::Options { capabilities: valid::Capabilities::all(), ..naga::front::wgsl::Options::new() })
        .parse(code).unwrap_or_else(|e| panic!("{}", e.emit_to_string(code)));
    let info = valid::Validator::new(valid::ValidationFlags::all(), valid::Capabilities::all()).validate(&module).expect("a valid shader");
    let spv = back::spv::write_vec(&module, &info, &back::spv::Options { lang_version: (1, 4), ..Default::default() }, None).expect("SPIR-V");
    let mut hlsl = String::new();
    let options = back::hlsl::Options { shader_model: back::hlsl::ShaderModel::V6_5, ..Default::default() };
    back::hlsl::Writer::new(&mut hlsl, &options, &Default::default()).write(&module, &info, None).expect("HLSL");
    (spv, hlsl)
}
