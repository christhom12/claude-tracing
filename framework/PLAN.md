# Plan: Red Dead Redemption 2

**The rule above all others: change nothing artistically.** Colours, exposure, tonemapping, time of day and weather stay
as they are. Traced light goes into the game's own lighting, not over the picture. Every effect starts off, has a
strength, and can be compared with the original at one press.

"Engine rewrite" here means new Rust code that takes over parts of the renderer from inside the add-on. The game's code
isn't copied or decompiled, and its simulation, scripts and streaming stay its own.

## The first evening at the PC
In this order; each step only makes sense when the one before went well. Story mode, and a copy of the saves first.
1. `claudetracing-check.exe`, without the game. Sends back `claudetracing_check.txt`.
2. RDR2 on Vulkan with the add-on and no ReShade effect. Does it start, does the window open? `claudetracing.log`.
3. Captures with F2: outdoors by day, a town at night, fog, water, mud, indoors, a cutscene, the map, the journal.
4. The memory comparison of section 1.
5. Tick "Ray tracing in the game's device", start the game again. If that crashes, the next start switches it off itself.
6. "Test the graphics card", then, standing still, "Whole safe test". `claudetracing_safetest.txt`.
7. The traced light: tick "Get ready for it", start again, stand in the open by day, tick "Traced light in the finished
   picture". Send `claudetracing.log` and what the window says, whether it works or not. Then "Show: Agreement": green is
   what the add-on understood of the scene. Then "Light only", and F8 to compare.
8. The same with Direct3D 12, and with RenoDX.

## 1. See the frame (needs the game)
- [ ] Load 0.3 in RDR2, on Vulkan and on Direct3D 12, with and without RenoDX.
- [ ] Linux: the same Windows add-on with ReShade through Proton (the game has no Linux version of its own). What
      Proton supports of Ray Reconstruction and frame generation is still to be found out.
- [ ] Singularity OS (a Bazzite fork, so Linux) on the test PC: through Proton. Its system files are read-only, so ReShade
      and the add-on go in the game's folder and its Proton prefix. First check: does ReShade's overlay open?
- [ ] Captures: outdoors by day; at night with lamps; in fog; at water; in mud and in snow; indoors.
- [ ] Captures of the other screens: a cutscene (one near a cut), the map, the journal, the satchel, the weapon wheel, the
      pause menu, a shop's catalogue, photo mode, a loading screen, the view through a scope.
- [ ] **The memory problem** (16 GB full with one debanding effect): the same ride of ten minutes, (a) with no ReShade
      effect, (b) with debanding alone. Compare the `[mem]` and `[leak?]` lines. If "not from the game" grows only in
      (b), it is ReShade's side; if one kind of the game's own textures grows, it is the game's reaction to it.
- [ ] Fill in the profile: tonemap, volumetric and screen-space passes, camera.

## 2. The world for rays
- [ ] **Everything** counts: ground, buildings, plants, people, horses and other animals, the player, props, wagons,
      water, and what is behind the camera or out of view.
- [x] Follow the game's draws and find its camera and objects by itself; what can't be placed is reported, not silently
      left out. Tested with a small game of our own, on Vulkan. Whether RDR2 keeps its things in a way this finds is open.
- [ ] Draws decided on the card, instanced plants, leaves with holes, meshes that change inside a buffer that stays.
- [ ] Posed characters taken from the game's own vertex work.
- [x] Vulkan: ray tracing switched on while the game makes its device (`hook.rs`, `vulkan.rs`). Tested with software cards.

## 3. Traced light, through the game's own passes
Where the game already has a pass for an effect, its inputs are used again and its output is replaced. That keeps the
look, and saves the memory a second set of buffers would take.
- [x] Occlusion, bounce light and sun shadows into the finished picture: the preview, tested with the small game.
- [ ] The same inside the frame, before fog, HUD and tonemap, in place of the screen-space ones.
- [x] The sun's or moon's direction from the game's shadow camera. Works if RDR2 keeps that camera where it keeps the player's.
- [ ] Colours and roughness from the game's surfaces, the sun's brightness from its constants.
- [ ] Sun, moon and lamp shadows.
- [ ] **Lamps**: lanterns, street lamps, lit windows and head lamps of trains, from the game's own list of lights, each with
      its colour, reach and shadows. One or a few are picked per ray, by how much they matter there.
- [ ] **Light from effects**: campfires, torches, muzzle flashes, explosions, sparks and lightning light what is around
      them. Taken from the game's particles as drawn, held in check when many are close together, and gone as soon as they
      are: a flash must not linger in the denoiser.
- [ ] Reflections by the game's own roughness and normals: mud, puddles, snow, metal.
- [ ] Water: the game's waves as drawn; traced reflections, refraction and caustics (all three work offline). First find out whether the game
      draws caustics of its own, so they aren't there twice.
- [ ] Volumetrics: the game's own ray march, density and colour, with traced shadows and bounce light in it.

- [x] **Cutscenes, menus, map, journal** (`moment.rs`): tracing pauses when there is no world in the picture and comes back
      by itself with the world it kept; what the denoiser remembers is dropped at each cut of the camera.
- [ ] The HUD is never touched: needs the right place inside the frame. From the captures: which signs tell RDR2's screens apart. A paused world behind a menu keeps its light.

## 4. Picture
- [ ] Denoisers: RELAX, REBLUR (NRD, any card), DLSS Ray Reconstruction (RTX), FSR Ray Regeneration (RX 9000, Direct3D 12).
- [ ] Upscalers: DLSS, FSR, XeSS. Frame generation: each maker's own, where its API allows it.
- [ ] The SDKs aren't in this repository; their licences don't allow it.

## 5. Speed and memory
- [x] A memory budget (`budget.rs`): the world for rays shrinks before the game's textures are pushed into system RAM.
- [ ] Fast paths by what the card reports (`hardware.rs`): reordering, opacity micromaps, RTX Mega Geometry for detail
      levels that change often, plain ray queries for all others.

## 6. The final test
The "Whole safe test" button already does this for the presets on a made-up scene (`trial.rs`). When the rest is done,
each effect becomes a part of it. RTX 5080, Ryzen 7 9800X3D, Vulkan, 5120x2160, Ray
Reconstruction at 50 % (2560x1080 inside), story mode.
- It starts with every effect off, and measures that first.
- Effects are switched on one at a time. For each: frame times (average and the slowest 1 %), video memory, what moved
  into system RAM, errors from the API.
- An effect is switched off again, and the run goes on, when the frame time triples, memory spills, or the API reports
  an error. A lost device ends the run, and the next start has every effect off.
- It ends with one report file.
