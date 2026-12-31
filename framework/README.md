# Claude Tracing framework (work in progress)

A ReShade add-on in Rust for 64-bit games on **Direct3D 12 or Vulkan**. It takes over the design of the
[Far Cry 3 framework](../far-cry-3/) (Direct3D 11, C++): one core that knows no game, one settings table, and a small
profile per game. The first profile is **Red Dead Redemption 2**, in story mode.

**State (0.3):** built and tested on Windows and Linux with software graphics cards and a stand-in for ReShade. **Not yet
run in a real game, nor on a real card.** The path tracer is now connected to a game's own meshes, camera and depth; that
is tested with a small game made for it. It is a preview and off by default. The way on is in [PLAN.md](PLAN.md).

## What 0.3 does

| Part | What it does |
|---|---|
| Memory log | `claudetracing.log`: RAM, video memory, what moved into system RAM, and what the game makes when memory jumps. |
| Leak finder | Names whatever has grown for three minutes without ever going down, and tells the game's own memory apart from the rest (ReShade, its effects, the driver). |
| Graphics test | A button. The path tracer on the game's own device with a made-up scene: are its answers right, and how fast is each preset at this resolution? The picture isn't touched. |
| Whole safe test | A button, about a minute. The same, then each preset and water for some seconds beside the game: frame time, stutter, video memory, what spills into system RAM. What harms the game is ended at once. |
| Crash guard | If the game ends during one of these, the next start leaves ray tracing in the game's device off. |
| Frame capture (F2) | `claudetracing_frame_N.txt`: every pass of a frame, the scene's geometry in numbers, how vertices and constants are laid out, the camera, and candidates for the tonemap, volumetric and screen-space passes. |
| RenoDX | Noticed when loaded; HDR and tonemapping are left to it. Candidates are never judged by texture format, because RenoDX upgrades formats. |
| Settings | One table, saved in `ReShade.ini` under `[CLAUDETRACING]`. Options that do nothing yet are greyed out. |
| Traced light (preview) | Finds the game's camera and objects in one captured frame, copies its meshes into a world for rays, and changes the finished picture by the light that is blocked or comes back from things. Where that world isn't what the game shows, the picture is left alone. F8 compares. |
| Path tracer | Sun, lamps, bounce light, reflections and occlusion in one shader, from one ray to full path tracing by its settings. Four presets: Light, Balanced, High, Path tracing. Water with reflection, refraction and caustics, off by default. |
| Denoiser | One of its own, for any card. RELAX, REBLUR, Ray Reconstruction and Ray Regeneration come later. |

## Try it in a game
Story mode only: add-ons can get an account banned online.

1. ReShade 6.8 or newer **with full add-on support**, set up for the game and the API it uses.
2. Put `claudetracing.addon64` next to the game's exe.
3. The window is "Claude Tracing" in ReShade's overlay. **F2** captures a frame.
4. For the graphics test on Vulkan: tick "Ray tracing in the game's device" and start the game again. On Direct3D 12 put
   `dxcompiler.dll` (1.8 or newer, from Microsoft's DirectXShaderCompiler) next to the add-on instead.

For the **traced light**: tick "Get ready for it", start the game again, then tick "Traced light in the finished picture".
What it can't do yet:
- The sun's direction is read from the game's shadow camera (by hand if that isn't found), its brightness is set by hand.
  Lamps and reflections are not in it, and every surface counts as the same grey for bounce light.
- People and animals, instanced plants, and what the card decides to draw by itself are not in the world for rays. The
  window counts them. Leaves count as solid.
- It works on the finished picture, so anything the game has drawn over the scene, such as fog and the HUD, is changed too.

`claudetracing-check.exe` does the graphics test without any game, on both APIs. It is the first thing to run on a new PC.

## Source map

| File | What it is |
|---|---|
| `src/lib.rs` | The add-on: ReShade's events, the frame's order of work, the window. |
| `src/entry.rs` | Windows only: the DLL's entry, finding ReShade and RenoDX in the process. |
| `src/profile.rs` | The games: only what each needs identified. |
| `src/settings.rs` | The options, their defaults and the presets. |
| `src/capture.rs` | What each pass of a frame is, and the report. |
| `src/camera.rs` | Finds projection matrices in the game's buffers. |
| `src/memory.rs` | Memory log and leak finder. |
| `src/budget.rs` | How much video memory the add-on may hold. |
| `src/hardware.rs`, `src/denoiser.rs` | Which fast paths and denoisers a card can take. Not in use yet. |
| `src/render.rs`, `src/device.rs` | The renderer on a card, and where it gets its device from. |
| `src/vulkan.rs`, `src/hook.rs`, `src/d3d12.rs` | The renderer on the game's own device. Vulkan needs ray tracing asked for while the game makes it. |
| `src/card.rs`, `src/gputest.rs`, `src/trial.rs`, `src/guard.rs` | The graphics test, the safe test and the crash guard. |
| `src/shader_info.rs` | What a shader takes in and gives out, from the interface it declares. |
| `src/inputs.rs`, `src/recipe.rs` | What a draw reads, and from that where a game keeps its camera and its objects. |
| `src/gather.rs`, `src/import.rs` | The game's meshes and textures, taken over on the card. |
| `src/world.rs`, `src/live.rs` | The collected world for rays, with what is out of view; from a frame's draws to its light. |
| `src/compose.rs` | The light into the finished picture. |
| `src/moment.rs` | Play, a cut in a cutscene, or a flat screen such as the map. |
| `src/shine.rs` | A table for the path tracer: how much a shiny surface gives back. |
| `src/reshade.rs`, `src/imgui.rs` | Bindings to ReShade's add-on API and its overlay. |
| `shaders/trace.wgsl`, `shaders/denoise.wgsl` | The path tracer with water, and the denoiser; one source for both APIs. |
| `lab/` | Runs the renderer without a game, and checks it against answers known on paper. Also the check program. |
| `lab/tests/addon.rs` | Runs the whole add-on in a small game with a real graphics device. |
| `tests/host.rs` | Runs the whole add-on against a stand-in for ReShade. |

## Building
```
rustup target add x86_64-pc-windows-msvc
cargo build --release --target x86_64-pc-windows-msvc
```
Rename `target/x86_64-pc-windows-msvc/release/claude_tracing.dll` to `claudetracing.addon64`. From Linux, use the target
`x86_64-pc-windows-gnu` with MinGW-w64.

`cargo test` runs the add-on's tests anywhere. `cargo test --release -p lab` needs Vulkan with ray queries: a graphics
card, or Mesa's software driver on Linux. `cargo run --release -p lab -- out` makes a picture with each preset
(`out water`, `out denoiser`: those). On GitHub, `framework.yml` builds and tests all of it on Windows.

**Bindings.** ReShade hands out C++ objects, so `reshade.rs` calls them by their place in the virtual table. The places
come from ReShade's headers (`../far-cry-6/include/reshade`, API version 20) through clang's layout dump for the
Microsoft ABI (`-Xclang -fdump-vtable-layouts`, `-fdump-record-layouts`). Check them again when the API version changes.

Red Dead Redemption 2 is made by Rockstar Games. This framework is not affiliated with or endorsed by Rockstar, and
contains none of its code or files.
