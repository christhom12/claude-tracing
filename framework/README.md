# Claude Tracing framework (work in progress)

A ReShade add-on in Rust for 64-bit games on **Direct3D 12 or Vulkan**. It takes over the design of the
[Far Cry 3 framework](../far-cry-3/) (Direct3D 11, C++): one core that knows no game, one settings table, and a small
profile per game. The first profile is **Red Dead Redemption 2**, in story mode.

**State (0.1):** built for Windows and tested with a stand-in for ReShade. **Not yet run in a game.** The path tracer
works offline and isn't connected to a game, so nothing changes the picture yet. The way there is in [PLAN.md](PLAN.md).

## What 0.1 does

| Part | What it does |
|---|---|
| Memory log | `claudetracing.log`: RAM, video memory, what moved into system RAM, and what the game makes when memory jumps. |
| Leak finder | Names whatever has grown for three minutes without ever going down, and tells the game's own memory apart from the rest (ReShade, its effects, the driver). |
| Frame capture (F2) | `claudetracing_frame_N.txt`: every pass of a frame, the scene's geometry in numbers, the camera, and candidates for the tonemap, volumetric and screen-space passes. |
| RenoDX | Noticed when loaded; HDR and tonemapping are left to it. Candidates are never judged by texture format, because RenoDX upgrades formats. |
| Settings | One table, saved in `ReShade.ini` under `[CLAUDETRACING]`. Options that do nothing yet are greyed out. |
| Path tracer | Offline: sun, lamps, bounce light, reflections and occlusion in one shader, from one ray to full path tracing by its settings. Four presets: Light, Balanced, High, Path tracing. |

## Try it in a game
Story mode only: add-ons can get an account banned online.

1. ReShade 6.8 or newer **with full add-on support**, set up for the game and the API it uses.
2. Put `claudetracing.addon64` next to the game's exe.
3. The window is "Claude Tracing" in ReShade's overlay. **F2** captures a frame.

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
| `src/budget.rs` | How much video memory the add-on may hold. Not in use yet. |
| `src/hardware.rs`, `src/denoiser.rs` | Which fast paths and denoisers a card can take. Not in use yet. |
| `src/shine.rs` | A table for the path tracer: how much a shiny surface gives back. |
| `src/reshade.rs`, `src/imgui.rs` | Bindings to ReShade's add-on API and its overlay. |
| `shaders/trace.wgsl` | The path tracer, one source for both APIs. |
| `lab/` | Runs the path tracer without a game, and checks it against answers known on paper. |
| `tests/host.rs` | Runs the whole add-on against a stand-in for ReShade. |

## Building
```
rustup target add x86_64-pc-windows-msvc
cargo build --release --target x86_64-pc-windows-msvc
```
Rename `target/x86_64-pc-windows-msvc/release/claude_tracing.dll` to `claudetracing.addon64`. From Linux, use the target
`x86_64-pc-windows-gnu` with MinGW-w64.

`cargo test` runs the add-on's tests anywhere. `cargo test --release -p lab` needs Vulkan with ray queries: a graphics
card, or Mesa's software driver on Linux. `cargo run --release -p lab -- out` makes a picture with each preset.

**Bindings.** ReShade hands out C++ objects, so `reshade.rs` calls them by their place in the virtual table. The places
come from ReShade's headers (`../far-cry-6/include/reshade`, API version 20) through clang's layout dump for the
Microsoft ABI (`-Xclang -fdump-vtable-layouts`, `-fdump-record-layouts`). Check them again when the API version changes.

Red Dead Redemption 2 is made by Rockstar Games. This framework is not affiliated with or endorsed by Rockstar, and
contains none of its code or files.
