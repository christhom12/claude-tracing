# Claude Tracing for Far Cry 6 (1.0 beta)

A ReShade add-on that traces bounce light, occlusion, shadows and reflections on the ray-tracing scene Far Cry 6
already builds for its own DXR reflections and shadows, replaces the game's TAA with DLSS / Ray Reconstruction or
FSR, and adds frame generation. The game's tonemapping, HDR and HUD are kept. Nothing in the game's files is changed.

## Install

Download `ctfc61.0-beta.zip` from Releases and drag everything in it into Far Cry 6's `bin` folder (the one with
`FarCry6.exe`). In the game turn on **DXR reflections** and **DXR shadows**, press **Home** for the overlay, and in
**Quick setup** pick a preset (Fast, Balanced, Beautiful, Maximum) and press **Use**. Full instructions:
[installer/README_drag-into-bin.txt](installer/README_drag-into-bin.txt). There is also an installer
(`installer/Install.bat`).

Needs a DirectX Raytracing card. DLSS and Ray Reconstruction need a GeForce RTX; other cards use FSR. Tested on an
RTX 5080.

## What it does

| Feature | What it does |
|---|---|
| Bounce light (GI) | ReSTIR GI, or ReSTIR PT Enhanced (path tracing). Light remembered in the world, so it also comes from out of view, with any number of bounces. Sky light from the sun and moon only. |
| Ambient occlusion and small cracks | Traced in the world against a full-detail map of what the game draws, not on the screen. |
| Shadows | The sun's and lamps' shadows for what the game leaves out of its own ray-traced scene: the player (with weapons, tools and outfit), people, animals, vehicles. |
| Reflections | FC6's own ray-traced reflections, cleaned up and given full detail; optional high-detail mode. |
| Ocean | Traced water reflections, waves, murk under water and caustics; the sea level is found by itself. |
| Light from effects | Fire, explosions, muzzle flashes and sparks light their surroundings, held in check when many are close together. |
| Fog and clouds | Every traced ray goes through the game's own fog, haze and clouds. |
| Upscaler and denoiser | Replaces FC6's TAA: DLSS Ray Reconstruction (RTX), DLSS, or FSR 3 / 4 with NVIDIA's NRD or FSR Ray Regeneration. Upscales when the game's Resolution Scale is below 100 %. |
| Frame generation | DLSS (RTX 40 and newer, up to 6x on RTX 50) or FSR. Can be limited to cutscenes (FC6 holds them at 30 fps, this makes 60); the sound is then delayed as much as the picture. |
| Neural rendering | NVIDIA DLSS 5 through the driver's own path, RTX 50, off by default. |
| Presets | Fast, Balanced, Beautiful, Maximum, for anyone who doesn't want to set each effect. |

All effects start off; the settings are saved in `ReShade.ini` under `[FC6_RTGI]`.

## Source map

| File | What it is |
|---|---|
| `src/rtgi_p1.cpp` | The add-on: ReShade events, finding FC6's depth, G-buffer, camera and ray-tracing scene, the frame's order of work. Includes everything below. |
| `src/settings_ui.hpp` | The window in ReShade's overlay, presets, and saving the settings. |
| `src/rr.hpp` | The upscaler in place of FC6's TAA (DLSS Ray Reconstruction, DLSS, FSR), its textures and guide buffers, and the GI passes. |
| `src/fsr.hpp`, `src/rreg.hpp` | AMD FSR upscaling and FSR Ray Regeneration (FidelityFX API). |
| `src/nrd_run.hpp` | NVIDIA's RELAX / REBLUR denoisers. |
| `src/nr.hpp` | NVIDIA neural rendering (DLSS 5). |
| `src/framegen.hpp`, `src/framegen_dlss.hpp` | Frame generation: FSR and DLSS (Streamline), fed with the add-on's depth and motion. |
| `src/audio_delay.hpp` | Holds Windows' audio back while generated frames hold the picture back (cutscenes). |
| `src/entities.hpp`, `src/avatar.hpp`, `src/outfits.h`, `src/entity_vs.h` | A ray-tracing scene of what FC6 leaves out of its own: people, animals, vehicles, the player and what they carry. The two `.h` tables identify the game's shaders and outfit meshes by hash. |
| `src/effects.hpp` | Where fire, explosions and flashes are, as light sources. |
| `src/post_taa.hpp` | Finding FC6's TAA pass and switching it off. |
| `src/camera_ring.hpp`, `src/camera_dump.hpp`, `src/matrix_scan.hpp` | Reading FC6's camera and its jitter. |
| `src/gbuffer_decode.hpp` | Reading FC6's G-buffer (normals, albedo, roughness). |
| `src/reuse.hpp` | Textures that ReSTIR PT Enhanced reuses between pixels and frames. |
| `src/watch.hpp`, `src/research.hpp` | Measurements written to the log (only in builds without `FC6_RELEASE`). |
| `src/imgui_shim.hpp` | The few Dear ImGui declarations used to draw in ReShade's overlay. |
| `shaders/p1_gi.hlsl` | ReSTIR GI, reflections and the light cache. |
| `shaders/p1_pt.hlsl` | ReSTIR PT Enhanced. |
| `shaders/p1_rr.hlsl` | Guide buffers for the upscaler (albedo, normals, motion, history resets). |
| `shaders/p1_light.hlsl` | Puts the traced light into the upscaler's colour input. |
| `shaders/p1_sun.hlsl`, `shaders/p1_lamps.hlsl` | Sun and lamp shadows for what FC6's own scene leaves out. |
| `shaders/p1_skin.hlsl` | Poses characters and animals for the rays, the way the game drew them this frame. |
| `shaders/p1_detail.hlsli` | The full-detail map of the surfaces the game draws (occlusion, cracks, reflections). |
| `shaders/p1_fx.hlsl` | Glowing effects as light sources. |
| `shaders/p1_fog.hlsl`, `shaders/p1_fogview.hlsli` | The game's fog, haze and clouds for every ray. |
| `shaders/p1_refl.hlsl` | Cleaning up FC6's raw ray-traced reflections. |
| `shaders/p1_nrd.hlsl`, `shaders/p1_rreg.hlsl`, `shaders/p1_nr.hlsl` | The passes around NRD, FSR Ray Regeneration and neural rendering. |
| `shaders/p1_down.hlsl`, `shaders/p1_resize.hlsl`, `shaders/p1_guard.hlsl` | Resizing the upscaler's output, and catching the rare overbright dot it makes. |
| `shaders/p1_trace.hlsl`, `shaders/p1_copy_depth.hlsl`, `shaders/p1_watch.hlsl` | Depth, motion vectors and measurements. |
| `installer/` | The installer, the drag-into-bin packaging script, credits and licences. |
| `include/reshade/` | ReShade's add-on API headers (BSD-3-Clause). |

## Building

1. Visual Studio 2026 with C++ (MSVC) and the Windows SDK 10.0.26100 (for `dxc.exe`).
2. Put the SDKs in `third_party/` (not in this repository):
   * `third_party/dlss/` NVIDIA DLSS SDK (include, lib, bin) from github.com/NVIDIA/DLSS
   * `third_party/streamline/` NVIDIA Streamline 2.x from github.com/NVIDIA-RTX/Streamline
   * `third_party/nrd_src/` NRD 4.18, MathLib and ShaderMake sources from github.com/NVIDIA-RTX; `build_nrd.bat` builds `third_party/nrd/`
   * `third_party/ffx/` AMD FidelityFX SDK 2.x from gpuopen.com
   * `third_party/reshade/dxgi.dll` ReShade 6.8+ with full add-on support (only for packaging)
3. `build.bat` makes `out/release_fc6_rtgi.addon64`; `installer/package_bin.ps1` makes the drag-into-bin zip.

See [installer/CREDITS.txt](installer/CREDITS.txt) and [installer/THIRD-PARTY.txt](installer/THIRD-PARTY.txt) for
everyone whose work this builds on.
