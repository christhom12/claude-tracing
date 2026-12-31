# Claude Tracing

Ray-traced lighting for games that never had it, or only had a little of it, as ReShade add-ons.
Each mod traces light in the game's world (not over the finished picture) and puts it into the game's own
lighting, so the game's tonemapping, HUD and effects stay as they are. Nothing in the games' files is changed.

| Mod | Game | API | State | Download |
|---|---|---|---|---|
| [far-cry-6](far-cry-6/) | Far Cry 6 | Direct3D 12 | **1.0 beta** | `ctfc61.0-beta.zip` under Releases |
| [no-mans-sky](no-mans-sky/) | No Man's Sky | Vulkan | **0.8 alpha**: early; not every part has been seen working in the game yet | `claudetracingnms0.8.addon64` under Releases |
| [far-cry-3](far-cry-3/) | Far Cry 3 | Direct3D 11 (32-bit) | **work in progress**: the framework is built, not yet run in the game | none yet |
| [framework](framework/) | Any DX12 or Vulkan game; first: Red Dead Redemption 2 | Direct3D 12, Vulkan | **work in progress**, in Rust: memory log and frame capture built, not yet run in a game; path tracer works offline | none yet |

They share one design and one settings layout: a "Claude Tracing" window in ReShade's overlay,
every effect off until you switch it on, one table of options saved in `ReShade.ini`, and a reset button.

## What the mods trace

| Effect | What it is |
|---|---|
| Bounce light (GI) | Light that reflects off surfaces onto others: a sunlit wall lights the ground beside it, a red car tints the road. ReSTIR GI or ReSTIR PT Enhanced. |
| Ambient occlusion | The soft darkening in corners, cracks and under things, traced in the world at full detail. |
| Shadows | Of the sun, the moon and lamps, also for things the game leaves out of its own shadows (characters, the player, props). |
| Reflections | Traced reflections on water, wet ground and shiny surfaces. |
| Light from effects | Fire, explosions, muzzle flashes and sparks light what is around them. |
| Light in the air | Fog, smoke and sunbeams with real shadows in them (No Man's Sky). |
| Upscaling and denoising | DLSS, DLSS Ray Reconstruction, FSR, FSR Ray Regeneration, NVIDIA's NRD (Far Cry 6). |
| Frame generation | DLSS or FSR frame generation (Far Cry 6). |

## Building

Each mod folder has a `build.bat` and a README that says what it needs. In short: Visual Studio 2026 (MSVC),
the Windows SDK (dxc / fxc), ReShade's add-on headers, and the SDKs listed in the mod's README. The NVIDIA and
AMD SDKs are **not** in this repository (their licences don't allow it); the READMEs say where to get them and
where they go.

## Licence

The mods' own code is under the GNU General Public License v3.0 (`LICENSE`), with an exception that lets it be
linked with NVIDIA's and AMD's SDKs (`LICENSE-EXCEPTION.md`). The SDKs, ReShade and Dear ImGui keep their own
licences; see each mod's `CREDITS` and `THIRD-PARTY` files.

Far Cry is made by Ubisoft, No Man's Sky by Hello Games. These mods are not affiliated with or endorsed by
Ubisoft, Hello Games, NVIDIA or AMD, and contain no game files.
