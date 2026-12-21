// Settings: one table drives ReShade.ini (section [CLAUDETRACING_NMS]), the window and the defaults.
// To add an option, add a variable and one line in g_options. Same form as the Far Cry 6 add-on.
#pragma once
#include <imgui.h>
#include <reshade.hpp>
#include <algorithm>
#include <atomic>
#include <string>

static const char *const CFG = "CLAUDETRACING_NMS";

struct cfg_t
{
	// automatic capture
	int auto_trace = 0, auto_scan = 0;
	float gameplay_seconds = 5, trace_delay = 20, scan_delay = 35;
	int gameplay_draws = 300;
	// frame trace
	int trace_frames = 2, warmup_frames = 2, every_draw = 1, inputs = 1, barriers = 1, copies = 0, max_draw_lines = 4000, min_texture = 64;
	// camera scan
	int scan_frames = 16, scan_storage = 0, scan_batch_mb = 32, scan_buffer_mb = 64, dump_windows = 8;
	float aspect = 0, aspect_tol = 0.02f;
	// cost (take effect at the next start)
	int draw_hooks = 1, descriptor_hooks = 1, readable_constants = 1, dump_shaders = 0;
	// ray tracing
	int enable_rt = 1, rt_test = 1;
	// scene
	int scene = 1, scene_alpha = 1, scene_skin = 1, scene_keep = 1, scene_probe = 1, scene_shadow = 1, scene_plants = 1, scene_tris = 400, scene_mb = 4096, scene_verify = 1;
	float terrain_snap = 1, terrain_snap_far = 0.01f, terrain_forget = 0.3f; int planets = 1, drop_stale = 1, plants_in_list = 1, omm = 1, omm_level = 4; float omm_ktris = 150;
	float keep_seconds = 300, hidden_seconds = 10, keep_distance = 20000, plant_range = 3000, lod_px = 1.5f, lod_reach = 0.02f, lod_ms = 2.5f, lod_max = 4; int lod_compact = 1;
	// occlusion and shadows
	int ao_mode = 1, ao_rays = 2, sun_on = 1, sun_rays = 1, blur_steps = 4, history = 32, debug_view = 0;
	float ao_radius = 4, ao_strength = 1, ao_power = 1.2f, ao_range = 5000, sun_angle = 0.27f, sun_range = 20000, sun_strength = 1, blur_plane = 1, blur_normal = 16, bias = 1;
	// lamps and light in the air
	int lamp_on = 1, lamp_rays = 1, vol_mode = 1, vol_steps = 4;
	float lamp_strength = 1, lamp_size = 0.08f, lamp_clear = 0.5f, lamp_carry = 15, lamp_carry_clear = 1.5f, vol_density = 0.002f, vol_range = 250, vol_aim = 0.4f, vol_strength = 1, vol_lamps = 1;
	// the game's fog, smoke and glowing effects
	int fog_steps = 4, glow_on = 1; float fog_shadow = 0.5f, fog_range = 2000, smoke_shadow = 0.8f, glow_strength = 1, glow_seconds = 2;
	// water and small relief
	int water_on = 1; float relief = 0.7f, relief_reach = 0.1f;
	// bounce light and reflections
	int denoiser = 1, gi_mode = 2, gi_near = 3, gi_maps = 1, gi_lamps = 1, refl_on = 1, gi_blur = 5;
	float gi_range = 300, refl_range = 5000, gi_strength = 1, gi_sky = 1, gi_cap = 20, gi_radius = 24, gi_clamp = 20, gi_cell = 0.25f, refl_rough = 0.6f, refl_tail = 0.85f, refl_strength = 1;
	// log
	float log_interval = 5;
	// keys (virtual key codes)
	int key_trace = 0x71, key_scan = 0x7A, key_fx = 0x76, key_view = 0x77;
};
static cfg_t cfg;
static const cfg_t cfg_default;

enum opt_kind { OPT_CHECK, OPT_INT, OPT_FLOAT, OPT_KEY, OPT_LIST };   // OPT_LIST: fmt holds the choices, split by |
struct option
{
	const char *section, *key, *label;
	opt_kind kind; void *value; const void *def;
	float lo, hi; const char *fmt; const char *tip; bool restart;
};
#define OPT(sec, key, label, kind, member, lo, hi, fmt, tip, restart) { sec, key, label, kind, &cfg.member, &cfg_default.member, lo, hi, fmt, tip, restart }
static const option g_options[] = {
	OPT("Ambient occlusion", "AoMode", "Method", OPT_LIST, ao_mode, 0, 2, "The game's GTAO|Path traced|Both, the darker one", "GTAO only knows what is on the screen: cheapest, but halos at edges and nothing from behind or outside the view. Path traced: real geometry, everywhere.", false),
	OPT("Ambient occlusion", "AoRays", "Rays per pixel", OPT_INT, ao_rays, 1, 16, "%d", "More = calmer and slower.", false),
	OPT("Ambient occlusion", "AoRadius", "Reach", OPT_FLOAT, ao_radius, 0.25f, 50, "%.2f m", "In metres in the world, the same at any distance. Fades to nothing at its end.", false),
	OPT("Ambient occlusion", "AoStrength", "Strength", OPT_FLOAT, ao_strength, 0, 1, "%.2f", nullptr, false),
	OPT("Ambient occlusion", "AoPower", "Contrast", OPT_FLOAT, ao_power, 0.5f, 4, "%.2f", nullptr, false),
	OPT("Ambient occlusion", "AoRange", "Fades out beyond", OPT_FLOAT, ao_range, 20, 50000, "%.0f m", "Distance from the camera. Saves rays where they can't be seen.", false),

	OPT("Sun shadows", "SunOn", "Path traced shadows", OPT_CHECK, sun_on, 0, 1, "", "Traced against the full-detail geometry. Added to the game's own shadows.", false),
	OPT("Sun shadows", "SunRays", "Rays per pixel", OPT_INT, sun_rays, 1, 8, "%d", nullptr, false),
	OPT("Sun shadows", "SunAngle", "Size of the sun", OPT_FLOAT, sun_angle, 0, 5, "%.2f degrees", "Half its width. Larger = softer with distance from what casts the shadow. The real sun: 0.27.", false),
	OPT("Sun shadows", "SunRange", "Longest shadow ray", OPT_FLOAT, sun_range, 50, 100000, "%.0f m", nullptr, false),
	OPT("Sun shadows", "SunStrength", "Strength", OPT_FLOAT, sun_strength, 0, 1, "%.2f", nullptr, false),

	OPT("Lamp shadows", "LampOn", "Path traced shadows", OPT_CHECK, lamp_on, 0, 1, "", "Every lamp of the game, the one you carry too. The game itself gives most of them no shadow.", false),
	OPT("Lamp shadows", "LampRays", "Rays per pixel", OPT_INT, lamp_rays, 1, 4, "%d", "Each picks a lamp by how much light it gives there.", false),
	OPT("Lamp shadows", "LampStrength", "Strength", OPT_FLOAT, lamp_strength, 0, 1, "%.2f", nullptr, false),
	OPT("Lamp shadows", "LampSize", "Size of the lamps", OPT_FLOAT, lamp_size, 0, 1, "%.2f m", "Larger = softer shadows.", false),
	OPT("Lamp shadows", "LampClear", "Ignore around a lamp", OPT_FLOAT, lamp_clear, 0, 3, "%.2f m", "So its own housing doesn't block it. Raise it if rooms get too dark.", false),

	OPT("Lamp shadows", "CarriedLampReach", "Lamps you carry or ride with", OPT_FLOAT, lamp_carry, 0, 50, "%.0f m", "Lamps this close to the camera are taken for your torch, multitool, suit, exocraft or ship lights: your own body does not block them.", false),
	OPT("Lamp shadows", "CarriedLampClear", "Ignore around those", OPT_FLOAT, lamp_carry_clear, 0, 5, "%.2f m", "Their housing, the hull or the helmet around them doesn't block them.", false),

	OPT("Light in the air", "AirMode", "Traced light in the air", OPT_LIST, vol_mode, 0, 3, "Off|Sun and lamps|Sun|Lamps", "Beams and glows with real shadows in them, on top of the game's own fog, which has none.", false),
	OPT("Light in the air", "AirDensity", "Haze", OPT_FLOAT, vol_density, 0, 0.05f, "%.4f per m", nullptr, false),
	OPT("Light in the air", "AirStrength", "Strength", OPT_FLOAT, vol_strength, 0, 5, "%.2f", nullptr, false),
	OPT("Light in the air", "AirLamps", "Share of the lamps", OPT_FLOAT, vol_lamps, 0, 5, "%.2f", nullptr, false),
	OPT("Light in the air", "AirAim", "Thrown forward", OPT_FLOAT, vol_aim, 0, 0.9f, "%.2f", "0 = the same from all sides. Higher = brighter when you look towards the light.", false),
	OPT("Light in the air", "AirRange", "Reach", OPT_FLOAT, vol_range, 20, 2000, "%.0f m", nullptr, false),
	OPT("Light in the air", "AirSteps", "Places per pixel", OPT_INT, vol_steps, 1, 8, "%d", "Along the line of sight, at half resolution. Two rays each.", false),

	OPT("Fog, smoke and effects", "FogShadow", "Shadows in the fog", OPT_FLOAT, fog_shadow, 0, 1, "%.2f", "The game's own fog is dimmed where the sun doesn't reach it: behind hills, under trees, in caves. 0 = off.", false),
	OPT("Fog, smoke and effects", "FogRange", "Reach", OPT_FLOAT, fog_range, 50, 20000, "%.0f m", "Fog farther away counts as lit.", false),
	OPT("Fog, smoke and effects", "FogSteps", "Rays per pixel", OPT_INT, fog_steps, 1, 8, "%d", "At half resolution.", false),
	OPT("Fog, smoke and effects", "SmokeShadow", "Shadows on smoke and dust", OPT_FLOAT, smoke_shadow, 0, 1, "%.2f", "Rays from where the smoke is in the world. Fire keeps its light. 0 = off.", false),
	OPT("Fog, smoke and effects", "GlowOn", "Effects give light", OPT_CHECK, glow_on, 0, 1, "", "Fire, explosions, beams, sparks and engines light what is around them, with shadows. Needs bounce light.", false),
	OPT("Fog, smoke and effects", "GlowStrength", "Strength", OPT_FLOAT, glow_strength, 0, 10, "%.2f", nullptr, false),
	OPT("Fog, smoke and effects", "GlowSeconds", "Keep shining out of view", OPT_FLOAT, glow_seconds, 0, 30, "%.1f s", "The game stops drawing effects that are out of view.", false),

	OPT("Bounce light", "GiMode", "Method", OPT_LIST, gi_mode, 0, 3, "The game's|Path traced|Path traced, ReSTIR GI|Path traced, ReSTIR PT Enhanced", "The first has the probe's light only. The second: one ray per pixel and the denoiser. ReSTIR GI: pixels share the light their rays found, much calmer. ReSTIR PT Enhanced: they share whole paths and check them again: most accurate, dearest.", false),
	OPT("Bounce light", "GiStrength", "Strength", OPT_FLOAT, gi_strength, 0, 4, "%.2f", "Of the light that comes back from surfaces.", false),
	OPT("Bounce light", "GiSky", "Sky held back", OPT_FLOAT, gi_sky, 0, 1, "%.2f", "How much of the game's own ambient light goes where a ray meets a surface instead of the sky. Lower = brighter rooms and caves.", false),
	OPT("Bounce light", "GiRange", "Reach", OPT_FLOAT, gi_range, 5, 5000, "%.0f m", "Beyond it the game's own surroundings count. Grows with distance, see \"Detail by distance\".", false),
	OPT("Bounce light", "GiMaps", "Full-detail texture maps on hits", OPT_CHECK, gi_maps, 0, 1, "", "What rays meet out of view takes its colour from the game's own maps. Off: grey.", false),
	OPT("Bounce light", "GiLamps", "Lamps on hits", OPT_CHECK, gi_lamps, 0, 1, "", "Lamps light what is out of view too.", false),
	OPT("Bounce light", "GiPartners", "Neighbours per pixel", OPT_INT, gi_near, 1, 5, "%d", "For ReSTIR. ReSTIR PT Enhanced uses three at most.", false),
	OPT("Bounce light", "GiRadius", "Neighbours within", OPT_FLOAT, gi_radius, 4, 64, "%.0f px", "ReSTIR GI only.", false),
	OPT("Bounce light", "GiMemory", "ReSTIR memory", OPT_FLOAT, gi_cap, 1, 60, "%.0f frames", "Longer = calmer, but it reacts to changes more slowly.", false),
	OPT("Bounce light", "GiCell", "Light store, finest cell", OPT_FLOAT, gi_cell, 0.05f, 2, "%.2f m", "Light is remembered in the world, so it also comes from what is out of view, with any number of bounces.", false),

	OPT("Reflections", "ReflOn", "Path traced reflections", OPT_CHECK, refl_on, 0, 1, "", "Replace the game's probe where a ray meets something.", false),
	OPT("Reflections", "ReflStrength", "Strength", OPT_FLOAT, refl_strength, 0, 2, "%.2f", nullptr, false),
	OPT("Reflections", "ReflRange", "Reach", OPT_FLOAT, refl_range, 20, 50000, "%.0f m", "Far mountains and ships show in mirrors. Beyond it: the game's own.", false),
	OPT("Reflections", "ReflRough", "Roughest surface", OPT_FLOAT, refl_rough, 0.05f, 1, "%.2f", "Rougher ones keep the game's. Higher = more rays.", false),
	OPT("Reflections", "ReflTail", "Spread", OPT_FLOAT, refl_tail, 0.1f, 1, "%.2f", "1 = the full width of the highlight, noisier.", false),
	OPT("Reflections", "ReflClamp", "Brightest spot", OPT_FLOAT, gi_clamp, 1, 200, "%.0f", "Lower = fewer fireflies.", false),

	OPT("Water and small relief", "WaterReflections", "Path traced reflections on water", OPT_CHECK, water_on, 0, 1, "", "Shores, ships, creatures and what is out of view show in the water, along its waves. Strength and reach are those of the reflections above.", false),
	OPT("Water and small relief", "Relief", "Depth of painted relief", OPT_FLOAT, relief, 0, 1, "%.2f", "Grooves, bricks and plates that parallax and normal maps only paint on: they darken in their depth and throw small shadows when the sun is low. 0 = off.", false),
	OPT("Water and small relief", "ReliefReach", "Reach", OPT_FLOAT, relief_reach, 0.02f, 0.5f, "%.2f m", "How wide the grooves may be.", false),

	OPT("Denoiser", "Denoiser", "For bounce light and reflections", OPT_LIST, denoiser, 0, 3, "Our own|NVIDIA RELAX|NVIDIA REBLUR|DLSS Ray Reconstruction", "The first three run on any card. Ray Reconstruction: RTX cards only, the sharpest, costs the most; needs nvngx_dlssd.dll next to the add-on. RELAX: sharpest together with ReSTIR. REBLUR: calmest. Our own: the simplest.", false),
	OPT("Denoiser", "GiBlur", "Smoothing steps, bounce light", OPT_INT, gi_blur, 0, 5, "%d", nullptr, false),
	OPT("Denoiser", "BlurSteps", "Smoothing steps", OPT_INT, blur_steps, 0, 5, "%d", "Each step reaches twice as far, along the surface in the world, never across an edge.", false),
	OPT("Denoiser", "History", "Frames gathered", OPT_INT, history, 1, 128, "%d", "Found again by place in the world. Lower = reacts faster, more noise.", false),
	OPT("Denoiser", "BlurPlane", "Surface tolerance", OPT_FLOAT, blur_plane, 0.1f, 10, "%.2f", "How far off the same flat surface a neighbour may lie.", false),
	OPT("Denoiser", "BlurNormal", "Angle sharpness", OPT_FLOAT, blur_normal, 1, 128, "%.0f", nullptr, false),

	OPT("Ray tracing scene", "Scene", "Build the world for rays", OPT_CHECK, scene, 0, 1, "", "Needed by everything above.", false),
	OPT("Ray tracing scene", "SceneAlpha", "Cut out leaves and grates", OPT_CHECK, scene_alpha, 0, 1, "", "Rays read the textures. Off: faster, leaves become solid cards.", false),
	OPT("Ray tracing scene", "SceneSkin", "Characters and creatures", OPT_CHECK, scene_skin, 0, 1, "", "Posed on the graphics card: near ones every frame, far ones every few.", false),
	OPT("Ray tracing scene", "SceneKeep", "Keep what is out of view", OPT_CHECK, scene_keep, 0, 1, "", "So things behind you still shade and reflect.", false),
	OPT("Ray tracing scene", "SceneProbe", "Use the game's reflection probe draws", OPT_CHECK, scene_probe, 0, 1, "", "The game draws its surroundings in all directions for its probe: objects behind the camera come from there.", false),
	OPT("Ray tracing scene", "SceneShadow", "Use the game's shadow draws", OPT_CHECK, scene_shadow, 0, 1, "", "Creatures, people and your own body cast shadows even when they are out of view.", false),
	OPT("Ray tracing scene", "ScenePlants", "Plants, rocks and other crowds", OPT_CHECK, scene_plants, 0, 1, "", "What the game picks and draws on the graphics card by itself. Also those out of view.", false),
	OPT("Ray tracing scene", "TerrainSnap", "Ground: snap to the traced form within", OPT_FLOAT, terrain_snap, 0, 10, "%.2f m", "The game raises and lowers the ground near you on the card; rays start on the form the scene has, so dips don't turn black. 0 = off.", false),
	OPT("Ray tracing scene", "TerrainSnapFar", "Ground: and this share of the distance", OPT_FLOAT, terrain_snap_far, 0, 0.1f, "%.3f", "Far ground is coarser.", false),
	OPT("Ray tracing scene", "TerrainForget", "Ground replaced after", OPT_FLOAT, terrain_forget, 0.05f, 5, "%.2f s", "Ground pieces in view but not drawn are another level of detail or were dug away.", false),
	OPT("Ray tracing scene", "Planets", "Planets seen from space", OPT_CHECK, planets, 0, 1, "", "Planets and moons are spheres for rays while you are above their air: they cast shadows and light, show in reflections.", false),
	OPT("Ray tracing scene", "PlantsInList", "Read crowds inside the game's frame", OPT_CHECK, plants_in_list, 0, 1, "", "The game picks plants and rocks on the card just before it draws them; they are read right then. Off: read before the frame, as in 0.6 (before the frame).", false),
	OPT("Ray tracing scene", "OpacityMicromaps", "Opacity micromaps for leaves", OPT_CHECK, omm, 0, 1, "", "RTX 40 and newer: the card's ray hardware learns, once per mesh, which bits of leaves and grates the texture cuts away, and asks the shader only about the edges. Faster rays through foliage.", false),
	OPT("Ray tracing scene", "MicromapDetail", "Micromap detail", OPT_INT, omm_level, 1, 6, "%d", "Each triangle is split into 4 to the power of this. Finer: fewer edges left to the shader, more memory (4 = 64 bytes a triangle).", false),
	OPT("Ray tracing scene", "MicromapBudget", "Micromap triangles per frame (thousands)", OPT_FLOAT, omm_ktris, 10, 1000, "%.0f", "How many triangles get micromaps each frame; also the largest mesh that gets one.", false),
	OPT("Ray tracing scene", "PlantRange", "Plants within", OPT_FLOAT, plant_range, 20, 20000, "%.0f m", nullptr, false),
	OPT("Ray tracing scene", "KeepSeconds", "Keep for", OPT_FLOAT, keep_seconds, 5, 1200, "%.0f s", nullptr, false),
	OPT("Ray tracing scene", "DropStale", "Take out what the picture contradicts", OPT_CHECK, drop_stale, 0, 1, "", "Rays from the eye look at the scene: what stands in front of something you can see isn't there any more, such as the ship's hull while you sit in it.", false),
	OPT("Ray tracing scene", "HiddenSeconds", "Keep in view but not drawn", OPT_FLOAT, hidden_seconds, 0.5f, 120, "%.1f s", "It may be hidden behind something, or gone.", false),
	OPT("Ray tracing scene", "KeepDistance", "Keep within", OPT_FLOAT, keep_distance, 50, 100000, "%.0f m", nullptr, false),
	OPT("Detail by distance", "LodSize", "Leave out what is smaller than", OPT_FLOAT, lod_px, 0, 20, "%.1f px", "As seen from the camera, at any distance: a pebble goes early, a mountain never. Far things use the coarser forms the game itself has for them. 0 = leave nothing out.", false),
	OPT("Detail by distance", "LodMost", "Never more than", OPT_FLOAT, lod_max, 1, 16, "%.0f times that", "How far the size above may rise by itself.", false),
	OPT("Detail by distance", "LodBudget", "Time for the scene", OPT_FLOAT, lod_ms, 0, 10, "%.1f ms", "Takes building the scene longer than this, the size above rises by itself until it fits, and falls again later. 0 = never.", false),
	OPT("Detail by distance", "LodReach", "Rays grow with distance", OPT_FLOAT, lod_reach, 0, 0.2f, "%.3f", "Occlusion and bounce rays reach at least this share of the distance: 0.02 = 20 m at 1 km, so far hills are shaded too.", false),
	OPT("Detail by distance", "LodCompact", "Pack the structures", OPT_CHECK, lod_compact, 0, 1, "", "About half the memory, so more of the world stays in the scene.", false),
	OPT("Ray tracing scene", "SceneTris", "New triangles per frame", OPT_INT, scene_tris, 20, 5000, "%d thousand", "Less = smoother while the world loads, the scene fills more slowly.", false),
	OPT("Ray tracing scene", "SceneMemory", "Memory for it", OPT_INT, scene_mb, 768, 12288, "%d MB", nullptr, false),
	OPT("Ray tracing scene", "RayBias", "Ray start offset", OPT_FLOAT, bias, 0.1f, 10, "%.2f", "Raise it if surfaces show dark specks.", false),
	OPT("Ray tracing scene", "DebugView", "Show", OPT_LIST, debug_view, 0, 10, "The game|Occlusion|Sun shadows|Objects as rays see them|Scene check (green = fits)|Lamp shadows|Light in the air|Bounce light|Reflections|Light store|Fog in the sun", nullptr, false),

	OPT("Automatic capture", "AutoTrace", "Trace a frame on its own", OPT_CHECK, auto_trace, 0, 1, "", "Once per session, after gameplay was recognized.", false),
	OPT("Automatic capture", "AutoScan", "Look for the camera on its own", OPT_CHECK, auto_scan, 0, 1, "", "Once per session, after the trace.", false),
	OPT("Automatic capture", "GameplayDraws", "Draws that count as gameplay", OPT_INT, gameplay_draws, 10, 5000, "%d", "Frames with fewer draws are taken for menus or loading screens.", false),
	OPT("Automatic capture", "GameplaySeconds", "Gameplay recognized after", OPT_FLOAT, gameplay_seconds, 1, 60, "%.0f s", "Such frames must last this long.", false),
	OPT("Automatic capture", "TraceDelay", "Then trace after", OPT_FLOAT, trace_delay, 0, 300, "%.0f s", nullptr, false),
	OPT("Automatic capture", "ScanDelay", "Then look for the camera after", OPT_FLOAT, scan_delay, 0, 300, "%.0f s", "Stand still with the mouse untouched then: only the jitter should change.", false),

	OPT("Frame trace", "TraceFrames", "Frames per trace", OPT_INT, trace_frames, 1, 8, "%d", "Two or more show which textures swap every frame (history buffers).", false),
	OPT("Frame trace", "WarmupFrames", "Warm-up frames", OPT_INT, warmup_frames, 1, 10, "%d", "Command lists may be recorded frames before they run. Raise this if the trace reports lists it has not seen.", false),
	OPT("Frame trace", "EveryDraw", "Write every draw", OPT_CHECK, every_draw, 0, 1, "", "Mesh buffers, shaders and per-draw data of each draw. Off: a summary per pass.", false),
	OPT("Frame trace", "MaxDrawLines", "Draw lines per command list", OPT_INT, max_draw_lines, 100, 20000, "%d", nullptr, false),
	OPT("Frame trace", "Inputs", "Write what each shader reads", OPT_CHECK, inputs, 0, 1, "", "Textures and buffers bound at a shader's first use in a pass. Needs \"Follow descriptor sets\".", false),
	OPT("Frame trace", "Barriers", "Write texture barriers", OPT_CHECK, barriers, 0, 1, "", nullptr, false),
	OPT("Frame trace", "Copies", "Write copies", OPT_CHECK, copies, 0, 1, "", "Uploads while the world streams in make this long.", false),
	OPT("Frame trace", "MinTexture", "Leave out textures below", OPT_INT, min_texture, 1, 1024, "%d px", "For barriers and copies.", false),

	OPT("Camera scan", "ScanFrames", "Frames to follow", OPT_INT, scan_frames, 4, 64, "%d", "Long jitter sequences need more frames.", false),
	OPT("Camera scan", "ScanStorage", "Look in storage buffers too", OPT_CHECK, scan_storage, 0, 1, "", "If nothing is found in the constant buffers. Takes longer. Buffers made before this was switched on can't be read: restart the game.", false),
	OPT("Camera scan", "ScanBatch", "Data per step", OPT_INT, scan_batch_mb, 4, 256, "%d MB", "Copied on the GPU and searched in one frame. Less = shorter hitches, longer search.", false),
	OPT("Camera scan", "ScanMaxBuffer", "Largest buffer", OPT_INT, scan_buffer_mb, 1, 256, "%d MB", "The front part of larger buffers is searched.", false),
	OPT("Camera scan", "DumpWindows", "Camera blocks to write out", OPT_INT, dump_windows, 0, 32, "%d", "4 KB around each projection matrix, with rotations and view-projections marked.", false),
	OPT("Camera scan", "Aspect", "Aspect ratio (0 = screen)", OPT_FLOAT, aspect, 0, 6, "%.3f", "Set it if the game renders with another shape than the window.", false),
	OPT("Camera scan", "AspectTolerance", "Aspect tolerance", OPT_FLOAT, aspect_tol, 0.001f, 0.2f, "%.3f", nullptr, false),

	OPT("Ray tracing", "EnableRayTracing", "Switch ray tracing on in the game's device", OPT_CHECK, enable_rt, 0, 1, "", "The game doesn't ask for it. Changes nothing in the picture by itself. Switch off if the game won't start.", true),
	OPT("Ray tracing", "RayTest", "Test it once per session", OPT_CHECK, rt_test, 0, 1, "", "Builds a tiny scene on the graphics card and checks 64 rays. The answer is under Status and in the log.", false),

	OPT("Cost", "DrawHooks", "Follow draws", OPT_CHECK, draw_hooks, 0, 1, "", "Needed for traces and for recognizing gameplay. Switch off to compare frame rates.", true),
	OPT("Cost", "DescriptorHooks", "Follow descriptor sets", OPT_CHECK, descriptor_hooks, 0, 1, "", "Needed for \"Write what each shader reads\". The dearest hook: switch it off if the game runs slowly.", true),
	OPT("Cost", "ReadableConstants", "Make constants readable", OPT_CHECK, readable_constants, 0, 1, "", "Adds copy rights to the game's constant buffers. Needed for the camera scan.", true),
	OPT("Cost", "DumpShaders", "Write all shaders to disk", OPT_CHECK, dump_shaders, 0, 1, "", "SPIR-V files in claudetracingnms_dump\\shaders, for tools\\spirv_names.py. Slower loading for that start.", true),

	OPT("Log and keys", "LogInterval", "Summary in the log every", OPT_FLOAT, log_interval, 1, 120, "%.0f s", nullptr, false),
	OPT("Log and keys", "KeyEffects", "Effects on and off", OPT_KEY, key_fx, 0x70, 0x7B, "", "To compare with the game's own picture.", false),
	OPT("Log and keys", "KeyView", "Next debug picture", OPT_KEY, key_view, 0x70, 0x7B, "", nullptr, false),
	OPT("Log and keys", "KeyTrace", "Trace a frame", OPT_KEY, key_trace, 0x70, 0x7B, "", nullptr, false),
	OPT("Log and keys", "KeyScan", "Look for the camera", OPT_KEY, key_scan, 0x70, 0x7B, "", nullptr, false),
};
#undef OPT

static std::atomic<bool> g_needs_restart{ false };

static void option_save(const option &o)
{
	if (o.kind == OPT_FLOAT) reshade::set_config_value(nullptr, CFG, o.key, *static_cast<float *>(o.value));
	else reshade::set_config_value(nullptr, CFG, o.key, *static_cast<int *>(o.value));
	if (o.restart) g_needs_restart = true;
}
static void settings_load()
{
	for (const option &o : g_options)
	{
		if (o.kind == OPT_FLOAT)
		{
			float v;
			if (reshade::get_config_value(nullptr, CFG, o.key, v) && v == v) *static_cast<float *>(o.value) = std::clamp(v, o.lo, o.hi);
		}
		else
		{
			int v;
			if (reshade::get_config_value(nullptr, CFG, o.key, v)) *static_cast<int *>(o.value) = std::clamp(v, static_cast<int>(o.lo), static_cast<int>(o.hi));
		}
	}
}
static void settings_reset()
{
	for (const option &o : g_options)
	{
		if (memcmp(o.value, o.def, 4) == 0) continue;
		memcpy(o.value, o.def, 4);
		option_save(o);
	}
}
// The sections of the table, in order.
static void settings_draw()
{
	const char *section = nullptr;
	bool open = false;
	for (const option &o : g_options)
	{
		if (section == nullptr || strcmp(section, o.section) != 0)
		{
			section = o.section;
			open = ImGui::CollapsingHeader(section);
		}
		if (!open) continue;
		bool changed = false;
		switch (o.kind)
		{
		case OPT_CHECK: { bool b = *static_cast<int *>(o.value) != 0; changed = ImGui::Checkbox(o.label, &b); if (changed) *static_cast<int *>(o.value) = b; break; }
		case OPT_LIST: { std::string items = o.fmt; for (char &c : items) if (c == '|') c = 0; items += '\0'; changed = ImGui::Combo(o.label, static_cast<int *>(o.value), items.c_str()); break; }
		case OPT_INT: changed = ImGui::SliderInt(o.label, static_cast<int *>(o.value), static_cast<int>(o.lo), static_cast<int>(o.hi), o.fmt, ImGuiSliderFlags_AlwaysClamp); break;
		case OPT_FLOAT: changed = ImGui::SliderFloat(o.label, static_cast<float *>(o.value), o.lo, o.hi, o.fmt, ImGuiSliderFlags_AlwaysClamp); break;
		case OPT_KEY:
		{
			static const char *const keys[] = { "F1", "F2", "F3", "F4", "F5", "F6", "F7", "F8", "F9", "F10", "F11", "F12" };
			int k = *static_cast<int *>(o.value) - 0x70;
			changed = ImGui::Combo(o.label, &k, keys, 12);
			if (changed) *static_cast<int *>(o.value) = k + 0x70;
			break;
		}
		}
		if (o.tip != nullptr || o.restart) ImGui::SetItemTooltip("%s%s", o.tip ? o.tip : "", o.restart ? "\nTakes effect at the next start of the game." : "");
		if (changed) option_save(o);
	}
}
