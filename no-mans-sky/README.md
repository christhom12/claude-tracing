# Claude Tracing for No Man's Sky (0.8 alpha)

World-space path tracing for No Man's Sky, as a ReShade add-on (Vulkan). Traced: occlusion, shadows of the sun and
lamps, bounce light (GI), reflections, light in the air, shadows in fog and smoke, light from fire and other effects,
water reflections, and the depth of painted relief.

**Alpha:** early. Not every part has been seen working in the game yet; expect missing pieces.

## Install
1. ReShade 6.8 **with full add-on support**, set up for `No Man's Sky\Binaries\NMS.exe`, rendering API **Vulkan**.
2. Download `claudetracingnms0.8.addon64` from Releases and put it next to `NMS.exe`. For Ray Reconstruction (RTX
   cards) also put NVIDIA's `nvngx_dlssd.dll` (from the DLSS SDK) next to it.
3. In the game, **F7** turns the effects on and off; the settings are in the "Claude Tracing" window of ReShade's overlay.

If the game doesn't start: `EnableRayTracing=0` under `[CLAUDETRACING_NMS]` in `ReShade.ini`.

**Xbox / Game Pass version:** ReShade's Vulkan layer uses `C:\ProgramData\ReShade`, which needs admin rights. Put a
`ReShade.ini` in `Content\Binaries` that holds only `[INSTALL]` `BasePath=<a folder of yours>`, and put the add-on there.

## What comes from whom
| | |
|---|---|
| DLSS, FSR, XeSS, TAA, frame generation | The game's own, choose them in its menu. The traced light is put in before them, so they work on it. The add-on doesn't bring newer versions. |
| RELAX, REBLUR, our own denoiser | In the add-on, any card |
| DLSS Ray Reconstruction | In the add-on, RTX cards, as a denoiser at render resolution; the game's upscaler comes after it |
| FSR 4, FSR Ray Regeneration | **Not there**: AMD makes them for Direct3D 12, the game is Vulkan |
| Caustics | The game's own, in its sun pass. They lie under the traced sun shadows |
| Parallax of the textures | The game's own. The add-on adds occlusion and small sun shadows in the grooves |

## How it works
* **Scene** (`scene.hpp`): follows the game's draws, also those decided on the card (ground, plants, crowds), copies each mesh once and builds a hardware structure per mesh and one for the world every frame.
  Characters, creatures, ships, tools and the player are posed on the card. What goes out of view stays; the game's reflection probe and shadow map draws add what is behind the camera.
* **Detail by distance**: things too small to matter are left out, by their size in pixels, with a time budget. Occlusion, reflections and shadows use full detail, bounce light may use less.
* **Occlusion and sun** (`effects.hpp`): rays from each pixel's place in the world, written into the game's own lighting, not over the finished picture. Smoothing works in metres along surfaces, so there are no halos.
* **Lamps**: what the game's lamp pass added is multiplied by the part of the lamps that is in sight. One factor for all colours: where lamps of different colours overlap, a shadow takes away a bit of each.
* **Bounce light**: path traced, with ReSTIR GI or ReSTIR PT Enhanced. Light is remembered in the world, so it also comes from out of view, with any number of bounces.
* **Fog, smoke, effects**: the game's fog and smoke get shadows from rays. Fire, explosions and engines light what is around them and stay for a moment when they leave the view.
* **Water** (`water.hlsl`): one ray per pixel along the waves as drawn; what it meets takes the place of what the game mirrors there. Seen from above only; below the surface the game's own stays.
* **Relief** (`relief.hlsli`): the height of grooves from the normals in the picture, along three lines in the surface, measured in the world.
* **Flying and space**: the game moves its origin about every 2 km. The add-on finds that shift and moves everything it remembers along. A real jump (teleport, another system) clears it.
* **Weather**: when the sun changes suddenly, old light is dropped instead of fading out slowly.

## RenoDX and game mods
* Loads next to other add-ons. Tested with a RenoDX add-on for another game (Far Cry 6), in the test program; not with RenoDX for No Man's Sky.
* Nothing is recognized by texture format, because RenoDX upgrades formats. Shaders are known by the names in them, so game updates and other shader variants should do no harm.
* Game mods (`GAMEDATA\MODS`) are listed in the log and left alone. Meshes are read from what the game draws, so modded ones count too.

## Graphics cards
Decided by what the card reports; names only separate generations that report the same. `src/rt_device.hpp`.

| Card | Rays | Leaves | Upscaler | Denoiser |
|---|---|---|---|---|
| RTX 40, 50 | ray pipelines with execution reordering | opacity micromaps | DLSS | Ray Reconstruction |
| RTX 20, 30 | ray queries | any-hit | DLSS | Ray Reconstruction |
| RX 9000 | ray queries | any-hit | FSR | RELAX |
| RX 6000, 7000, Arc | ray queries, 2 light candidates instead of 4 | any-hit | FSR | RELAX |

These are planned start values, not measured ones; pipelines with reordering and opacity micromaps are not built yet, all cards use ray queries now. Tested: RTX 5080 and a built-in Radeon.

## Options
One table, saved in ReShade.ini, with a reset button, in the same form as the Far Cry 6 add-on. Every effect has its own switch, strength and reach.

## Source map

| File | What it is |
|---|---|
| `src/probe.cpp` | The add-on: ReShade events, the frame's order of work, the window. Includes everything below. |
| `src/settings.hpp` | One table for the settings: `ReShade.ini`, the window and the defaults. |
| `src/rt_device.hpp` | Switches hardware ray tracing on in the game's Vulkan device; what the card can do. |
| `src/rt_build.hpp`, `src/gpu.hpp` | Builds acceleration structures and runs the add-on's own Vulkan work. |
| `src/omm_vk.hpp` | Opacity micromaps (leaves and grates on RTX 40 and newer). |
| `src/scene.hpp` | The world for rays: collects the game's draws, copies each mesh once, builds the scene every frame. |
| `src/effects.hpp` | Puts the traced effects into the game's own lighting. |
| `src/spirv_scan.hpp` | Recognizes the game's shaders by the names left in them. |
| `src/camera_dump.hpp`, `src/matrix_scan.hpp` | Reading the camera and its jitter. |
| `src/rr.hpp`, `src/nrd_run.hpp` | DLSS Ray Reconstruction and NVIDIA's RELAX / REBLUR as denoisers. |
| `src/rt_selftest.hpp` | Checks ray tracing on the game's device once at start (64 rays). |
| `shaders/trace.hlsl` | Occlusion and sun shadows. |
| `shaders/gi.hlsl`, `shaders/gi.hlsli` | Bounce light and reflections: ReSTIR GI or ReSTIR PT Enhanced. |
| `shaders/lamps.hlsl`, `shaders/lights.hlsli` | Shadows of the game's lamps. |
| `shaders/vol.hlsl`, `shaders/fog.hlsl` | Light in the air; the game's fog, clouds and smoke. |
| `shaders/glow.hlsli` | Glowing effects as lights. |
| `shaders/water.hlsl` | What the water mirrors. |
| `shaders/relief.hlsli` | Depth of grooves and bricks that are only painted on. |
| `shaders/skin.hlsl`, `shaders/inst.hlsl`, `shaders/plants.hlsl`, `shaders/measure.hlsl`, `shaders/omm.hlsl` | Building the scene: posed characters, instances, plant crowds, mesh sizes, micromaps. |
| `shaders/origin.hlsl` | Follows the game's world origin, which moves every 2 km or so. |
| `shaders/temporal.hlsl`, `shaders/blur.hlsl`, `shaders/nrd.hlsl` | Adding up over time and smoothing along surfaces. |
| `shaders/apply.hlsl` | Puts the results into the game's lighting. |
| `shaders/rt_test.hlsl` | The start-up ray test. |

## Building
1. Visual Studio 2026 with C++ (MSVC).
2. Not in this repository: ReShade's source in `../external/reshade` (github.com/crosire/reshade, for its headers and
   Dear ImGui), DXC 1.10 in `third_party/dxc` (github.com/microsoft/DirectXShaderCompiler), the DLSS SDK in
   `third_party/dlss`, and NRD in `third_party/nrd` (`build_nrd.bat`).
3. `build_shaders.bat`, then `build.bat`: makes `out/` with the add-on.

Credits: ReShade (crosire), NVIDIA DLSS and NRD, Microsoft DXC, Dear ImGui (Omar Cornut); ReSTIR GI (Ouyang et al.
2021), ReSTIR PT Enhanced (Lin, Kettunen, Wyman 2026). No Man's Sky is made by Hello Games.
