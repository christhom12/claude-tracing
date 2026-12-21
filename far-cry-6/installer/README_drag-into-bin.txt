FC6 RTGI - ray-traced global illumination, DLSS and FSR for Far Cry 6
=====================================================================

Install (drag and drop)
  1. Open Far Cry 6's bin folder: the one with FarCry6.exe. For example
       Ubisoft Connect: C:\Program Files (x86)\Ubisoft\Ubisoft Game Launcher\games\Far Cry 6\bin
       Steam:           ...\steamapps\common\Far Cry 6\bin
  2. Drag everything in this zip into that folder (allow it to replace dxgi.dll if asked).
  3. Start the game. In its graphics settings, turn DXR reflections and DXR shadows ON (the mod traces
     the game's DXR scene).
  4. Press Home for the ReShade overlay: the "FC6 RTGI" window has all the settings.
  5. Everything is off at first. Not sure what to pick? Under "Quick setup" choose a preset (Fast, Balanced,
     Beautiful or Maximum) and press Use. Or switch on what you like and tweak it. ("Everything off" goes back.)
     If you had an earlier version, your saved settings stay as they were.

What's in the zip
  dxgi.dll                       ReShade 6.8.0 with full add-on support (the mod runs inside it)
  fc6_rtgi.addon64               the mod
  fc6_rtgi_ngx\nvngx_dlssd.dll   NVIDIA DLSS Ray Reconstruction
  fc6_rtgi_ngx\nvngx_dlss.dll    NVIDIA DLSS (Super Resolution)
  fc6_rtgi_ffx\                  AMD FSR 3 / 4 and Ray Regeneration
  fc6_rtgi_sl\                   NVIDIA DLSS Frame Generation (Streamline)
  fc6_rtgi_docs\                 this file, credits and the licences

Requirements
  * A graphics card with DirectX Raytracing. Ray Reconstruction and DLSS need a GeForce RTX card with driver 560
    or newer; other cards use FSR by themselves. Only tested on a GeForce RTX 5080.
  * Far Cry 6 on DirectX 12.

If you already use ReShade
  * As dxgi.dll: replacing it with this one is fine (ReShade.ini and your presets are kept).
  * Under another name (d3d12.dll, dxgi.dll from another mod...): remove that copy, two ReShades conflict.
  * It must be the "full add-on support" build; this one is.

What it does
  * Replaces Far Cry 6's TAA with an upscaler and a denoiser of your choice; switch them at any time under "Upscaler and
    denoiser". They also upscale when the game's Resolution Scale is below 100%.
      Upscaler   NVIDIA DLSS (GeForce RTX), AMD FSR 3 / 4 (any card)
      Frame generation   Off, AMD FSR (any card) or NVIDIA DLSS (RTX 40 and newer). Restart the game after choosing one; after that it
                 can be turned off and on at any time. DLSS needs Windows' hardware-accelerated GPU scheduling. Turn off Smooth Motion.
      Neural rendering (DLSS 5)   Off at first. GeForce RTX 50 only, and expensive: about 4 ms and 0.5 GB of video memory per pass at
                 1440p on an RTX 5080. It needs NVIDIA's nvngx_dlssnr.dll, which isn't in this zip: copy it from a game of yours that
                 has DLSS 5 (Portal with RTX, for example) into fc6_rtgi_ngx. Only NVIDIA's own signed file works.
      Denoiser   DLSS Ray Reconstruction (with DLSS), FSR Ray Regeneration (with FSR; Radeon RX 9000 and newer),
                 NRD RELAX or REBLUR (with either, any card), or none
    Where Ray Regeneration can't run, RELAX and REBLUR take over. It has not been tested on a Radeon RX 9000 yet.
  * Adapts to the card: Radeon cards before the RX 9000 and Intel cards trace with fewer light samples per pixel
    ("Light samples" under Global illumination changes that).
  * Reflection resolution: half, half of all pixels in turn, or full ("Reflection resolution").
  * Small cracks: darkens creases and gaps of a few centimetres that GI is too coarse for ("Small cracks").
    Found by short rays through the world, so it doesn't change with where you look.
  * Optional path-traced ambient occlusion in world space (off at first). Redundant when GI is at 100% resolution.
  * People, animals, vehicles, held items and moving props are in the ray tracing with their real shapes, on screen or
    not ("Characters and moving things"). If the game misbehaves, set MovingThings=0 under [FC6_RTGI] in ReShade.ini.
  * You cast a shadow: your body is in the ray tracing (sun shadow, bounce light), with the third-person models your co-op
    partners see, in the clothes you wear. The mod reads them from your own game files and never changes those. Head and
    hair are the default ones; headgear isn't shown. It is left out while you drive in third person. In cutscenes and menus it is left out by itself. Sun shadows need DXR shadows ON.
  * Lanterns, string lights and other lamps: you, people, vehicles and moving props block their light (the game only gives
    three lamps at a time a shadow), and they light their surroundings through ReSTIR. Highlights on shiny surfaces are not
    shadowed. String lights whose bulbs the game doesn't treat as lamps give light only while the bulbs are on screen.
    Settings: "Lamp shadows of you and moving things", "Lamp light in the GI".
  * Your flashlight's bounce light, and fire, explosions, sparks and muzzle flashes light the scene through ReSTIR, with
    shadows. Effects do so while they are on screen. Too bright? Lower "Fire and explosion light".
  * Bounce light, reflections and lamp light go through the game's own fog, haze and clouds ("Fog and clouds on the rays").
  * Feeds the game's raw ray-traced reflections to Ray Reconstruction.
  * Adds ReSTIR global illumination (ray-traced bounce light) and ray-traced reflections on the sea, lakes
    and rivers, with caustics in shallow water.
    Two methods ("Method" under Global illumination): ReSTIR GI (faster, the default) and ReSTIR PT Enhanced (less noise,
    truer shade in corners; about 2 ms more on an RTX 5080 at 1440p, up to 210 MB more graphics memory).
  * Keeps the game's tonemapping, exposure, colour grading, HDR and HUD.

Hotkeys: F3 upscaler on / off, F4 reflections, F10 GI, Shift+F10 ocean reflections.

Uninstall
  Delete fc6_rtgi.addon64, the fc6_rtgi_ngx, fc6_rtgi_ffx and fc6_rtgi_docs folders, and fc6_rtgi.log from the bin folder.
  Delete dxgi.dll too if you don't use ReShade for anything else.

Troubleshooting
  * No "FC6 RTGI" window: another ReShade is loaded, or an older one. Check bin\ReShade.log.
  * "Ray Reconstruction: unavailable" (or DLSS, FSR): update the NVIDIA driver; see bin\fc6_rtgi.log.
  * GI or ocean "not traced": turn DXR reflections on in the game.

This is an unofficial mod, not affiliated with Ubisoft, NVIDIA or AMD. Credits: CREDITS.txt.

Lower latency (optional)
------------------------
If you use no ReShade effects of your own, open ReShade.ini in the game's bin folder (ReShade creates it on
first start) and set, under [ADDON] and [GENERAL]:
    DisabledAddons=Generic Depth
    PerformanceMode=1
Generic Depth is ReShade's built-in depth-buffer finder for effects; it hooks every draw call. The mod
finds FC6's depth buffer itself and doesn't need it.
