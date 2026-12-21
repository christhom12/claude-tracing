FC6 RTGI - ray-traced global illumination and DLSS Ray Reconstruction for Far Cry 6
==================================================================================

What it does
  * Replaces Far Cry 6's TAA with NVIDIA DLSS Ray Reconstruction (AI denoiser + anti-aliasing, native res).
  * Feeds the game's raw ray-traced reflections to Ray Reconstruction instead of the game's own denoiser.
  * Adds ReSTIR global illumination (ray-traced bounce light), traced against the game's own DXR scene.
  * Keeps the game's tonemapping, exposure, colour grading, HDR and HUD.

Requirements
  * NVIDIA GeForce RTX graphics card (20 series or newer; 40/50 series recommended for GI).
  * A recent NVIDIA driver (560 or newer).
  * Far Cry 6 (Ubisoft Connect, Steam or Epic), DirectX 12.
  * ReShade 6.x "with full add-on support" (https://reshade.me) installed for bin\FarCry6.exe.
    The normal ReShade download won't load this mod: get the "with full add-on support" one.

Install
  1. Install ReShade with full add-on support for Far Cry 6 (pick bin\FarCry6.exe, DirectX 10/11/12).
  2. Run FC6_RTGI_Setup.exe, or unpack the zip and double-click Install.bat.
     The installer checks your GPU, driver, game and ReShade, then copies the mod into the game's bin folder.
  3. In the game's graphics settings, turn DXR reflections ON (the mod uses the game's ray tracing scene).

In the game
  * Press Home to open the ReShade overlay. The "FC6 RTGI" window has every setting:
    anti-aliasing mode, reflection source, GI on/off, GI strength, ray length, smoothing and history.
    Hover a setting for what it does. Changes are saved automatically in ReShade.ini.
  * Hotkeys: F3 anti-aliasing (FC6 TAA / Ray Reconstruction / test modes), F4 reflections, F10 GI.
  * GI needs Ray Reconstruction on.

Uninstall
  Run fc6_rtgi_uninstall.bat in the game's bin folder, or Uninstall.bat from this package.
  ReShade itself is left installed.

Troubleshooting
  * No "FC6 RTGI" window: ReShade without full add-on support, or ReShade older than 6.8.
  * "Ray Reconstruction: unavailable": update the NVIDIA driver; see bin\fc6_rtgi.log.
  * GI "not traced recently": turn DXR reflections on in the game's settings.
  * Log file: bin\fc6_rtgi.log.

This is an unofficial mod, not affiliated with Ubisoft or NVIDIA.
