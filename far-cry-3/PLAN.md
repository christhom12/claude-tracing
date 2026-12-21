# Claude Tracing for Far Cry 3: plan

Status 2026-12-21: the first add-on is built (framework 0.1 in `dx11\`, see "The framework" below), not yet
run in the game. Items marked **(check)** are still to see in the game; Phase 0 settles them.

Checked in the files on 2026-12-21: `farcry3_d3d11.exe`, `farcry3.exe` (DX9) and their engine DLLs are
**32-bit**, and the exe was **not large address aware** (2 GB, not 4). Audio is XAudio2.

**Large address aware flag set on 2026-12-21** (your go-ahead): one bit in `bin\farcry3_d3d11.exe`, backup
next to it as `farcry3_d3d11.exe.original`. The game now gets 4 GB. Ubisoft's signature on the exe no longer
matches (it can't, after any change); if the launcher refuses to start the game, copy the backup back. A
Steam "verify files" also restores the original. The add-on's log says at start whether the flag is on.

Same add-on family as Far Cry 6 and No Man's Sky: shown as "Claude Tracing", same option names, one
settings table saved in ReShade.ini with a reset button.

## What you asked for

| Feature | Where it lives |
|---|---|
| Fix visual bugs | Phase 2, plus fixes found along the way |
| Dunia VRAM and RAM leaks (map, menus, cutscenes) | Own section, from Phase 0 on |
| HDR with ACES tonemapping | Phase 1 (first visible result) |
| Upscaling (DLSS, FSR, TAA) | Phase 2 |
| PT shadows (PTS), PT AO (PTAO) | Phase 4 |
| PT reflections (PTR) | Phase 4 |
| PT GI: choice of ReSTIR GI or ReSTIR PT Enhanced | Phase 5 |
| Denoising (RELAX, REBLUR, Ray Reconstruction, FSR Ray Regeneration) | Phases 4–5 |
| Frame generation | Phase 6 |
| Enhanced textures and models | Phase 7 (FC Mod Installer for the archives) |
| DualSense: haptics, lightbar, adaptive triggers | Own module of the framework |
| Enhanced and transitional animations | Own section, after Phase 3 (needs the skinning capture) |
| Optimization for newer hardware | Own section, through every phase |
| Works in other DX11 games | The framework: game-agnostic core plus a profile per game |

## The three facts that shape everything

1. **32-bit game** (confirmed). FC3's exes (`farcry3.exe` for DX9, `farcry3_d3d11.exe` for DX11)
   are 32-bit. That means a 4 GB address space, and **DLSS, DLSS Ray Reconstruction, DLSS Frame
   Generation, Streamline and XeSS ship only as 64-bit DLLs**. They can't load into the game at all.
2. **DirectX 11, no ray tracing.** DX11 has no DXR, so we'd use the DX11 renderer and not DX9.
3. **No BVH of the game's own.** The FC6 add-on borrows FC6's BVH. FC3 builds none, so we build our own
   from the game's draw calls, as the NMS add-on does.

### So: a thin add-on in the game plus a 64-bit companion process

```
farcry3_d3d11.exe (32-bit)                 ClaudeTracingDX11.exe (64-bit, started by the add-on)
  ReShade + claudetracingdx11.addon32          D3D12 device on the same GPU (RTX 5080)
  - reads depth, G-buffer, HDR scene,         - builds BLAS/TLAS from the captured geometry
    camera, lights, draw-call geometry        - PTAO, PTS, PTR, PTGI, denoisers
  - copies them into shared textures/buffers  - DLSS SR / RR / FG, FSR 3/4, ACES HDR
  - puts the result back before the tonemap   - hands the lit image back through shared textures
            <-- shared NT handles + shared fences (same GPU, no copies over PCIe) -->
```

* This gets around all three problems at once: 64-bit DLSS and Streamline, D3D12 with DXR, and memory
  outside the game's 4 GB.
* Cost: one sync point per frame across the two processes. Shared fences on the same GPU should add well
  under a millisecond. Phase 1 measures it.
* Fallback if the companion process doesn't work out: everything in-process at 32-bit, with FSR (source
  available, builds for 32-bit), NRD (same), and a compute-shader BVH in place of DXR. That's slower and
  gets no DLSS.

## The framework: any DX11 game, FC3 first

Since FC3 has no ray tracing of its own and we build the BVH from scratch anyway, nothing in the core
needs to know the game. So it's split:

* **Core (game-agnostic), `dx11\`:** the in-game add-on, one source built for 32-bit (`.addon32`) and
  64-bit (`.addon64`) DX11 games, plus later the 64-bit companion process. It does geometry capture, the
  BVH, the traced effects, denoising, upscaling, frame generation, HDR/ACES, the memory log and fixes, and
  the DualSense module.
* **Profile per game, `dx11\src\profile.hpp`:** only what each game needs identified: its exe, the
  tonemap pass, G-buffer layout, camera constants, light list, known bugs and their fixes, and default
  settings. A game without a profile still gets the memory log, HDR output and frame capture; the
  capture is how a new profile gets filled in.
* Settings in ReShade.ini, section `[CLAUDETRACING_DX11]`. A found tonemap shader can be set there
  (`TonemapShader=<hex>`) without a new build.

### Built: 0.1 (2026-12-21), not yet run in the game

* `claudetracingdx11-0.1.addon32` and `.addon64`. The 32-bit one is copied into FC3's `bin` folder.
* **Memory log** (`claudetracingdx11.log`): RAM, address space, video memory, what is in system RAM,
  live textures/buffers/targets; a **burst** or **spill** lists everything the game made in that second.
  Depth buffers of a new size are logged (render size changes in cutscenes and menus).
* **HDR output**: HDR10 or scRGB swap chain (flip model), the game's SDR picture at paper white (203
  nits), sRGB or 2.2 curve. The game's copies into the back buffer are drawn instead (they would fail
  with the new format).
* **Frame capture** (F2, or the button): every run of draws with its targets, inputs and pixel shader;
  tonemap candidates marked. This finds the pass ACES replaces.
* **ACES** output transform (RRT + SSTS + Rec.2020, as the Academy's CTL), written and **tested on the
  GPU** (`dx11\tests\build_test.bat`): 18% grey at 15 nits, the peak reached but never passed, the GPU
  matching the CPU curve within 0.002%, PQ exact. Not in the game's picture until the tonemap pass is known.
* Needs: ReShade with add-on support installed for `farcry3_d3d11.exe` (DirectX 10/11). FC3 doesn't have
  it yet.

## Phase 0: recon (once the download is done)

* Check exe bitness, renderer, version, and whether ReShade 6.8's 32-bit add-on build loads in DX11 mode.
* Frame map like `docs/frame_map.md`: depth, G-buffer layout (FC3 should be deferred, **check**), the HDR
  scene buffer, the tonemap/post pass, shadow cascades, the SSAO pass, camera constants, the light list,
  water, sky, foliage (alpha-tested) and skinning (probably in the vertex shader, **check**).
* Write down the visual bugs you see in normal play. Your list beats mine (see Phase 2).
* Settle the FC3 save, config and launch-option paths so tests are repeatable.

## Phase 1: foundation, plus HDR with ACES

The first thing you see, and it proves the hooks work.

* Add-on skeleton (`claudetracingfc3.addon32`) and the 64-bit companion, shared resources, fences, a
  log, and an F2 capture like the NMS one.
* **HDR:** take the game's HDR scene buffer *before* its own tonemap and color grade, and replace the
  tonemap with **ACES** (RRT + an HDR output transform for your 1500-nit display; ACES 2.0 or 1.x, as an
  option).
  * Swapchain moved to HDR10 (PQ, 10-bit) or scRGB (FP16), as an option.
  * 8-bit buffers between the scene and the screen made 16-bit float so there's no banding (RenoDX-style
    format upgrades).
  * Settings: peak brightness (1500 default), paper white for the game, UI brightness of its own,
    exposure, saturation, and the game's color grade on, partly on, or off (FC3's yellow-green grade is
    strong).
* Comparison toggle: the game's own tonemap vs ACES.

## Phase 2: visual bugs, motion vectors, upscaling

* **Motion vectors:** FC3 has no per-pixel motion vectors usable by DLSS or FSR (**check**: its motion
  blur may only be camera-based). We make them from depth plus this frame's and last frame's camera, then
  add object motion from last frame's object transforms in the constant buffers (characters, vehicles,
  swaying plants). This is the core work of the phase. Upscalers and denoisers both need it.
* **Upscaling:** render at a lower internal resolution, then DLSS SR (companion process), FSR 3/4, or
  our own TAA. That also replaces FC3's MSAA/TXAA, which is the source of much of its shimmer.
* **Visual bugs to look for** (candidates, to confirm in your play; not yet seen):
  * shimmering foliage and thin wires (alpha test without good AA),
  * shadow cascade popping, flicker and low-resolution distant shadows (replaced by PTS later anyway),
  * SSAO/HBAO halos around characters (replaced by PTAO later),
  * LOD and grass pop-in near the camera (raise the distances where the game allows it),
  * bloom and sun shafts blowing out (handled with the HDR rework),
  * stutter, frame pacing and the frame cap,
  * FOV and ultrawide HUD at 5120x2160.
* Each bug is either fixed at its source (shader replaced or setting raised) or made moot by a later
  traced effect. Which one goes in the table in the README.

## Dunia engine leaks: VRAM and RAM in the map, menus and cutscenes

Treated as bugs of their own, from Phase 0 on, because a 32-bit game has very little room: a leak that
FC6 survives (64-bit, 16 GB) crashes FC3 at 4 GB.

**What FC6 taught us** (from the FC6 README, the same engine family):
* Menus, the phone camera and cutscenes change the render size (cutscenes rendered at 1.5x). The mod
  held its old and new textures at once and ran past the end of VRAM. Fixed in FC6 by freeing old sizes
  first when memory is nearly full, and handing back all of the mod's memory in menus with no 3D scene.
* Opening or closing a menu draws two full views per frame for 10–25 frames. Data from both got mixed.
* After a menu the game freed memory the mod was still using, and the game crashed. Anything older than a
  few frames is now treated as gone.

These are built into FC3 from day one, in both processes.

**What you've seen (2026-12-21):** in the Dunia games so far, opening the **map** or starting a
**cutscene** almost instantly pushed things out of VRAM into system RAM, and the Ubisoft Connect overlay
showed its warning. "Almost instantly" points to a burst rather than a slow leak: the game creates a
whole set of new targets at once (the map is its own 3D or 2D scene; cutscenes in FC6 render at 1.5x, so
2.25x the pixels) while the gameplay ones stay allocated. When that doesn't fit in VRAM, Windows moves
memory into shared system RAM, and everything that lands there gets slow.

What the plan does about it:
* **Find it first:** the log captures every texture created in the second after the map opens or a
  cutscene starts (size, format, count) and VRAM use before and after, plus how much was moved to
  shared memory (from DXGI's non-local budget). This shows whether it's the game, the mod, or both.
* **Cutscene size:** cap the cutscene render scale (1.0x, or what fits), as an option. With DLSS or FSR
  the cutscenes get their sharpness from the upscaler instead.
* **Map:** the gameplay G-buffer and our traced textures aren't needed while the map is up. Free ours
  at once (FC6 lesson), and keep the game's from being duplicated (pool, as above).
* **Headroom:** our textures follow the VRAM budget DXGI reports. When the game is about to grow, ours
  shrink or go first, so the game's own memory is never pushed out to RAM because of the mod.
* **The overlay itself** uses VRAM and draws on top of the game. Test once with the Ubisoft Connect
  overlay turned off, to see how much it adds.
* **Pass condition** for the leak route: no move to shared memory when opening the map or in
  cutscenes, at 5120x2160 on the 5080 with all effects on.

**Most likely the engine itself** (you saw it without mods). Dunia locks cutscenes to **30 fps**, so
Ubisoft probably spent that headroom on quality (supersampling, extra targets) and never tuned memory for
it, since 30 fps hid the cost. In FC3 (**check**): which cutscenes are real-time and which are
pre-rendered videos (videos can't be traced or unlocked), and whether the lock is still there.

**Cutscene frame rate**, as options:
1. **Leave the 30 fps lock, add frame generation (chosen 2026-12-21):** 30 becomes 60 (or more with
   multi-frame generation on the 5080). Safest, because the game's timing stays as it was. FG from 30 fps
   has more artifacts than from 60.
   * **Audio delay:** frame generation holds back one real frame to make the ones in between, so the
     picture runs about one frame plus pacing behind (at 30 fps: roughly 35-50 ms). Lip sync is off by
     that much. Fix: delay the game's sound by the same amount while FG runs in a cutscene. FC3 uses
     **XAudio2**, so the add-on hooks the mastering voice and adds a delay effect (an XAPO) there.
     The delay is measured from FG's own latency each frame, not guessed, and is faded in and out over a
     few hundred ms when a cutscene starts or ends so there is no click. Gameplay with FG gets the same
     option, off by default (there, lower lag matters more than lip sync).
2. **Remove the lock:** find the limiter (a frame-time value or a sleep in the cutscene state) and raise
   it. Only if animation, lip sync, audio and camera cuts stay in step above 30. Engines that lock
   cutscenes often play animation at a fixed 30 Hz, which looks like stutter when unlocked. Test before
   offering it.
3. Either way, cap the cutscene render scale so it doesn't spill (above). At a higher frame rate the
   1.5x supersampling is too expensive anyway; DLSS or FSR takes its place.

**Measuring the game's own leaks:**
* The log records RAM (the game's working set and address space used, out of 4 GB), VRAM (budget and
  use, from DXGI), and counts of live textures, buffers and views, each by size class, once a second.
* A repeatable test route: open and close the map 20 times, the menu 20 times, the skills and crafting
  screens, then one cutscene, then a fast travel. If a count rises on each repeat and doesn't come down,
  that's a leak, with the screen that causes it.
* The add-on tracks every resource the game creates and destroys, so the log can name what is leaking:
  for example, "map screen: 18 MB of 2048x2048 render targets per open, never freed".

**Fixes, depending on what leaks:**
* Render targets created again on each map or menu open (the most likely pattern): the add-on hands the
  game back the same target from a pool in place of a new one, so nothing piles up.
* Textures and buffers the game forgets to release: freed by the add-on once the game provably no longer
  uses them (not bound for several seconds and not reachable from its state). Only for the leaks we've
  named, never as a general sweep.
* Map and menu screens rendering the 3D world at full size behind them: drawn at lower size, or paused.
* Address-space fragmentation (32-bit): the Large Address Aware flag (see Newer hardware), and our big
  allocations kept in the companion process, not in the game.
* All our textures sized to the render size, rebuilt only once the new size has held for a few frames,
  and freed in menus (FC6 lesson).

**Test:** the leak route runs before every release, with ray tracing on and off. Pass: RAM and VRAM back
to within a few percent of where they started after the whole route.

## Phase 3: geometry capture and our own BVH

The groundwork for every traced effect. Mostly lessons carried over from NMS.

* Capture vertex and index buffers from draw calls, with world matrices from the constant buffers.
* Static world: cached BLAS per mesh, kept across frames, forgotten when the game drops the chunk.
* Terrain: its own BLAS per tile, plus a snap of the pixel onto the traced ground (the NMS black-ground
  fix).
* Foliage: alpha-tested hits (any-hit with the leaf texture, or opacity micromaps on the 5080).
* Characters, animals, vehicles: skinned in the vertex shader, so we capture the skinned positions
  (stream-out or a copy shader) and refit their BLAS each frame.
* Geometry rule from NMS: full detail for AO, reflections and shadows; lower detail for GI.
* Material per hit: albedo, normal, roughness and emissive, read from the game's textures for that mesh.

## Phase 4: PTAO, PTS, PTR

* **PTAO:** short rays from each pixel's place in the world, applied to the game's ambient light, not
  over the finished picture. Filtered in metres along surfaces, so there are no halos.
* **PTS:** sun shadows with a real soft penumbra (sun disc size), plus shadows from the local lights
  (lamps, fires, muzzle flash) when the light list is readable (**check** in Phase 0).
* **PTR:** traced reflections for water, wet surfaces, glass, metal and car paint, with rough
  reflections by roughness. Off-screen objects appear in them. Water in FC3 is large, so it gets its own
  setting.
* Denoisers: RELAX and REBLUR (NRD), our own, and DLSS Ray Reconstruction (companion process).

## Phase 5: PTGI

* A choice between **ReSTIR GI** (faster, one bounce plus a cache) and **ReSTIR PT Enhanced** (more
  bounces, path reuse, heavier), the same choice as in NMS.
* Light from the sun, sky, emissive surfaces and local lights. Fire and explosions count as lights.
* A radiance cache for far geometry and lower detail by distance.
* Denoised with the same choices as Phase 4. DLSS RR and FSR Ray Regeneration take the GI too.

## Phase 6: frame generation

* **DLSS Frame Generation** in the companion process. That needs the final picture, the motion
  vectors, the depth and the UI kept apart. Since FG has to present the extra frames, the companion would
  also take over presenting, the hardest part of the plan, so it comes after everything else works.
* **FSR 3 frame generation** as the second choice.
* Fallback that already works today: Lossless Scaling is installed on your Steam account. It works on
  the finished image only, so it's lower quality, but needs nothing from us.

## DualSense: haptics, lightbar, adaptive triggers

A module of the framework, game-agnostic like the rest; the per-game part is a table of events.

* **Connection:** USB and Bluetooth, through HID output reports. Steam Input may grab the controller
  first; Phase 0 checks how FC3 sees it.
* **Two routes, to choose after a test:**
  1. Drive it through **DSX**, which you have installed: less work, and its trigger presets are mature.
  2. Talk to the controller ourselves: no other program needed, and full control of the haptics.
* **Adaptive triggers:** per weapon (resistance and click point by weapon type, kick on each shot, a
  stuck feel when out of ammo), driving (throttle and brake), the bow draw.
* **Lightbar:** health (green to red), stealth or detected, the time of day or the area.
* **Haptics:** the DualSense's haptic motors play audio. Over USB they're two channels of the
  controller's own audio device, so the game's XAudio2 sound (low frequencies of gunfire, explosions,
  vehicles, footsteps) can be filtered and fed to them, or our own short clips per event. Bluetooth
  haptics need a different, less documented path (**check**).
* **Events:** from the game's own state. Where a value lives (health, ammo, weapon, vehicle) is found per
  game with the same kind of scan as the camera in FC6 and NMS, and goes into the profile. Gunfire can
  also come from the sound.
* Plain rumble from the game's XInput stays as a fallback.

## Enhanced and transitional animations

Added 2026-12-21. Two kinds of work: what the game's own animation data allows (through the Far Cry Mod
Installer, per game), and what the framework can do on the GPU for any game from the bone matrices it
already captures for ray tracing (Phase 3).

**Enhanced animations**
* **Animation rate and distance:** Dunia animates far characters and animals at a lower rate (or freezes
  them) to save the 2012 CPU. Raise those distances and rates in the game's data or memory values
  (**check** where they live), now that the 9800X3D has the headroom.
* **Smoothing above the animation rate:** where the game updates bones slower than the frame rate
  (far LODs, or at 30 Hz in cutscenes), blend each bone between its last two poses on the GPU, so
  movement is smooth at any frame rate. Generic: works from the captured bone matrices in any DX11 game.
* **Foot and hand placement (IK):** feet planted on slopes and steps instead of floating or sinking, hands
  on ledges and vehicle wheels. Uses our own BVH to find the ground, so it's game-agnostic, but it has to
  correct the bones before the game skins the mesh (**check** that the bone buffer can be changed in
  time, per game).
* **More motion data:** packages of extra or longer animations through the Far Cry Mod Installer, where
  the game's animation sets allow it (**check**).

**Transitional animations**
* The game cuts between some states with no blend: weapon switch, climbing, vehicle entry and exit,
  takedowns, ending a sprint, cutscene start and end, ragdoll start. Each one shows as a jump of the
  bones in one frame.
* **Find them:** the framework logs every frame where a character's bones jump further than they can
  move in one frame, with what was happening (the state, where the profile knows it). That gives the list
  for FC3, from your own play.
* **Fix them:**
  1. In the game's data, through the Mod Installer: longer blend times where its animation graph has a
     setting for them (the cleanest; **check** which transitions have one).
  2. On the GPU, for the rest: blend from the last pose before the jump to the new one over a short time
     (about 0.1 to 0.25 s, per transition type), an "inertial blend". Generic, so it works in other games.
     Limits: the blend can't add motion the game never had (a real vaulting animation), only smooth
     the cut.
* Cutscenes: transitions into and out of cutscenes get the same blend, and the camera cut stays hard
  (a blended camera cut looks wrong).

**Ties to the rest:** the ray-traced shadows, reflections and GI use the same corrected bones, so they
match what you see. Motion vectors for DLSS/FSR and frame generation come from the corrected bones too.

## Phase 7: enhanced textures and models

* **Textures:** each texture is recognised by a hash of its contents when the game loads it, and
  replaced by a file from a folder if one is there. Includes a dump mode to extract the originals. You
  (or a tool of your choice) make higher-resolution versions, and they load without touching the game's
  archives.
* Also: higher-quality filtering (anisotropic 16x) and normal map detail for traced lighting.
* **Models, and anything that lives in the game's archives:** through the **Far Cry Mod Installer**
  (your choice, 2026-12-21) in place of our own archive tools. It installs packaged mods into the Dunia
  archives and takes them out again, so the FC3 profile ships its model, texture and data fixes as one
  of its packages (**check** that it handles FC3's current Steam build).
  * Runtime replacement by hash stays only for what can't go through the installer. Fragile; only for a
    few key models (weapons, hands, main characters).
  * Cheaper option: more apparent detail from height maps (traced relief, as in NMS) without new meshes.
* RTX Remix doesn't fit: it needs DX8/DX9 fixed-function games, and FC3 uses shaders.

## Optimization for newer hardware

Runs through every phase, not one at the end. FC3 is from 2012: it was built for 4-core CPUs and
DX11-era cards, so most of its limits are on the CPU side, and the traced effects need the newest GPU
features to be affordable.

### GPU (RTX 5080 first, then other series)

* **Shader Execution Reordering** (RTX 40/50) for the GI and reflection rays, which scatter the most.
* **Opacity micromaps** (RTX 40/50) for foliage: FC3's jungle is mostly alpha-tested leaves, the largest
  ray cost. Already done in the NMS add-on.
* **Cluster BLAS / RTX Mega Geometry** (where the driver offers it) for fast builds of terrain and
  dense vegetation, and BLAS compaction for everything static.
* **Neural Radiance Cache** as an option for the GI bounce cache (RTX cards), with our own cache for
  AMD.
* Async compute: tracing overlaps the game's own raster work.
* All heavy work runs at the internal (pre-upscale) resolution, and GI at a lower rate by distance.
* **Profiles per series:** NVIDIA RTX 20 / 30 / 40 / 50, AMD RX 6000 / 7000 / 9000. Each picks the
  rays per pixel, bounce count, denoiser and upscaler. AMD gets FSR 4 on RX 9000, FSR 3 below.

### CPU and the game itself (9800X3D)

* **Large Address Aware:** check whether the exe already has the flag, so the 32-bit game can use 4 GB
  on 64-bit Windows and not 2 GB. Fewer out-of-memory crashes with HD textures.
* **Stutter:** measure frame times first (in the F2 capture), then go after the causes: shader
  compiling at first sight (pre-warm), texture streaming (larger budgets, now that 16 GB of VRAM is
  normal), and frame pacing (a steady limiter in place of FC3's uneven one).
* **Draw-call cost:** FC3's DX11 renderer submits from one main thread. Look at the game's
  multithreading options and the driver's threaded optimization. The heavy work of the add-on runs in
  the 64-bit companion, on cores the game doesn't use. The 9800X3D has a single CCD, so there's no core
  pinning to do.
* **Higher view distances:** with the CPU headroom, raise LOD, grass and shadow distances past what
  the game's menu allows (config or memory values; **check** which ones are reachable).
* **High refresh rate:** check for physics or animation tied to frame rate above 60 fps before
  promising high frame rates (**check**).

## Profiles and options

* The GPU profiles above, picked automatically on first start and changeable.
* Every effect has a switch, strength and reach, with the FC6 option names.

## Risks

| Risk | If it goes wrong |
|---|---|
| Companion process sync costs too much | Fall back to in-process 32-bit (FSR, NRD, compute BVH; no DLSS) |
| Motion vectors for animated objects wrong | Ghosting in DLSS/FSR and the denoisers; fall back to the game's AA for those pixels |
| Skinned geometry can't be captured | Characters traced as capsules for shadows and AO only |
| Presenting from the companion (for DLSS FG) fails | FSR FG or Lossless Scaling |
| 4 GB limit in the game | Most data lives in the companion; the add-on keeps only copies in flight |
| Anti-tamper or Ubisoft Connect launcher refuses ReShade | Check in Phase 0; FC3 has no anti-cheat for single player (**check**) |
