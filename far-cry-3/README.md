# Claude Tracing for Far Cry 3 (work in progress)

Far Cry 3 is a 32-bit DirectX 11 game: no ray tracing in the API, no ray-tracing scene of its own, and 64-bit-only
DLSS and Streamline can't load into it. So this mod is a framework for any DirectX 11 game: a thin ReShade add-on in
the game (32-bit `.addon32` and 64-bit `.addon64` from one source), and later a 64-bit companion process that does
the ray tracing on Direct3D 12 and hands the picture back through shared textures on the same GPU. What each game
needs identified lives in a profile (`src/profile.hpp`); Far Cry 3 is the first. The full plan is in [PLAN.md](PLAN.md).

**State (0.1):** built, not yet run in the game. Nothing to download yet.

## What 0.1 does

| Part | What it does |
|---|---|
| Memory log | `claudetracingdx11.log`: RAM, address space and video memory, and what the game makes when memory jumps, to find the leaks in the map, menus and cutscenes. |
| HDR output | HDR10 (PQ) or scRGB swap chain, flip model; the game's SDR picture at paper white until its tonemap is replaced. |
| Frame capture | One line per run of draws (targets, inputs, pixel shader), with tonemap candidates marked, to map the game's frame. |
| ACES | ACES 1.x output transform for any HDR peak; tested, not yet in the picture. |

## Planned

| Feature | Phase |
|---|---|
| HDR with ACES tonemapping | 1 |
| Upscaling (DLSS, FSR), visual fixes | 2 |
| Path-traced shadows and occlusion, reflections | 4 |
| Bounce light: ReSTIR GI or ReSTIR PT Enhanced, with denoisers | 5 |
| Frame generation | 6 |
| Memory leak fixes, works in other DX11 games | throughout |

## Source map

| File | What it is |
|---|---|
| `src/main.cpp` | The in-game add-on: swap chain, memory log, frame capture, window. |
| `src/profile.hpp` | Per-game profiles: only what each game needs identified. |
| `src/settings.hpp` | One table for the settings: `ReShade.ini` (`[CLAUDETRACING_DX11]`), the window and the defaults. |
| `src/aces_params.hpp` | ACES tone scale points for a display's black and peak. |
| `shaders/present.hlsl` | Full-screen passes at the end of the frame (blit, SDR to HDR). |
| `shaders/aces.hlsli`, `shaders/common.hlsli` | ACES output transform; transfer functions and primaries. |
| `shaders/aces_test.hlsl` | Checks the ACES curve on the GPU. |

## Building
Visual Studio 2026 (MSVC, x86 and x64), the Windows SDK (`fxc.exe`), and ReShade's source in `../external/reshade`
(github.com/crosire/reshade). `build.bat` builds the shaders and both add-ons into `out/`.
