//! Reads the interface back out of a shader like a game's: known inputs, known matrices, known textures.
use claude_tracing::shader_info::describe;
use lab::translate;

const LIKE_A_GAMES: &str = "
struct View { view_projection: mat4x4f, eye: vec4f, jitter: vec2f }
struct Thing { world: mat3x4f, color: vec4f }
@group(0) @binding(1) var<uniform> view: View;
@group(1) @binding(0) var<storage, read> things: array<Thing>;
@group(2) @binding(3) var albedo: texture_2d<f32>;
@group(2) @binding(4) var smooth_sampler: sampler;
@group(3) @binding(0) var fog: texture_storage_3d<rgba16float, write>;
struct Out { @builtin(position) pos: vec4f, @location(0) uv: vec2f }
@vertex fn vs(@location(0) pos: vec3f, @location(3) uv: vec2f, @builtin(instance_index) i: u32) -> Out {
    return Out(view.view_projection * vec4f(vec4f(pos, 1.0) * things[i].world, 1.0), uv);
}
@fragment fn ps(@location(0) uv: vec2f) -> @location(2) vec4f { return textureSample(albedo, smooth_sampler, uv) + view.eye; }
@compute @workgroup_size(1) fn cs() { textureStore(fog, vec3u(0), vec4f(0.0)); }
";

#[test]
fn finds_positions_matrices_and_textures() {
    let (spv, _) = translate(LIKE_A_GAMES);
    let text = describe(bytemuck::cast_slice(&spv));
    println!("{text}");
    for part in ["in 0: f32x3", "in 3: f32x2", "out 2: f32x4", "set 0 binding 1 constants", "+0 matrix 4 of f32x4", "+64 f32x4", "+80 f32x2", "set 1 binding 0 buffer", "every 64", "set 2 binding 3: texture 2D", "set 2 binding 4: sampler", "set 3 binding 0: writable 3D"] {
        assert!(text.lines().any(|l| l.contains(part)), "missing: {part}");
    }
}
