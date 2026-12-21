// DLSS Ray Reconstruction (NVIDIA NGX, Vulkan) as the denoiser for bounce light and reflections. RTX cards only; needs nvngx_dlssd.dll next to the add-on.
// It works on the light alone, at the size the game renders: the game's own picture keeps its detail and its jitter for DLSS, FSR, XeSS or TAA afterwards.
// The jitter isn't taken out but described as motion, so the result lies on the same pixels as the game's picture.
#pragma once
#include "nrd_run.hpp"
#include "nvsdk_ngx_vk.h"
#include "nvsdk_ngx_helpers_vk.h"
#include "nvsdk_ngx_helpers_dlssd_vk.h"
#pragma comment(lib, "third_party\\dlss\\lib\\nvsdk_ngx_s.lib")
#pragma comment(lib, "advapi32.lib")

enum { RR_COLOR, RR_DEPTH, RR_NORMAL, RR_ALBEDO, RR_SPEC, RR_MV, RR_REFL_MV, RR_OUT, RR_N };
static const VkFormat g_rr_fmt[RR_N] = { VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R32_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16_SFLOAT, VK_FORMAT_R16G16B16A16_SFLOAT };
static struct { bool asked, has, failed, fresh; NVSDK_NGX_Parameter *pa; NVSDK_NGX_Handle *h; uint32_t w, ht; gimg im[RR_N]; } rr;

// NGX wants the instance, which nobody hands us: the loader keeps it in its own record of the card. Read only if both of its marks are there.
static VkInstance instance_of(VkPhysicalDevice pd)
{
	struct tramp { void *disp, *instance; uint64_t magic; void *pd; } c{}; struct { void *disp; uint64_t magic; } i{}; SIZE_T n = 0; const HANDLE me = GetCurrentProcess();
	if (!ReadProcessMemory(me, pd, &c, sizeof(c), &n) || n != sizeof(c) || c.magic != 0x10ADED020210ADEDull) return nullptr;
	if (!ReadProcessMemory(me, c.instance, &i, sizeof(i), &n) || n != sizeof(i) || i.magic != 0x10ADED010110ADEDull || i.disp != c.disp) return nullptr;
	return static_cast<VkInstance>(c.instance);
}
static void rr_drop(bool alive)
{
	if (alive) { if (rr.h) NVSDK_NGX_VULKAN_ReleaseFeature(rr.h); for (gimg &g : rr.im) img_free(g); const bool a = rr.asked, h = rr.has; NVSDK_NGX_Parameter *const p = rr.pa; rr = {}; rr.asked = a; rr.has = h; rr.pa = p; }
	else rr = {};
}
static bool rr_start()
{
	if (rr.asked) return rr.has;
	rr.asked = true;
	if (g_rt.vendor != 0x10DE) { logf("[denoiser] Ray Reconstruction needs an NVIDIA RTX card: RELAX takes its place."); return false; }
	const VkInstance inst = instance_of(gpu.pd); if (!inst) { logf("[denoiser] Ray Reconstruction: the Vulkan instance was not found. RELAX takes its place."); return false; }
	static std::wstring dir; dir = g_dir; static const wchar_t *path[1]; path[0] = dir.c_str(); NVSDK_NGX_FeatureCommonInfo info = {}; info.PathListInfo.Path = path; info.PathListInfo.Length = 1;
	NVSDK_NGX_Result r = NVSDK_NGX_VULKAN_Init_with_ProjectID("5d0b5d8e-2f5c-4f7e-9a41-6e6d73707431", NVSDK_NGX_ENGINE_TYPE_CUSTOM, "1.0", dir.c_str(), inst, gpu.pd, gpu.dev,
		reinterpret_cast<PFN_vkGetInstanceProcAddr>(GetProcAddress(g_vk_lib, "vkGetInstanceProcAddr")), reinterpret_cast<PFN_vkGetDeviceProcAddr>(GetProcAddress(g_vk_lib, "vkGetDeviceProcAddr")), &info);
	if (NVSDK_NGX_FAILED(r)) { logf("[denoiser] Ray Reconstruction: NGX did not start (0x%08x). RELAX takes its place.", static_cast<unsigned>(r)); return false; }
	r = NVSDK_NGX_VULKAN_GetCapabilityParameters(&rr.pa); int ok = 0, old = 0, why = 0;
	if (NVSDK_NGX_SUCCEED(r) && rr.pa) { rr.pa->Get(NVSDK_NGX_Parameter_SuperSamplingDenoising_Available, &ok); rr.pa->Get(NVSDK_NGX_Parameter_SuperSamplingDenoising_NeedsUpdatedDriver, &old); rr.pa->Get(NVSDK_NGX_Parameter_SuperSamplingDenoising_FeatureInitResult, &why); }
	if (!ok) logf("[denoiser] Ray Reconstruction isn't available (newer driver needed: %d, 0x%08x). Is nvngx_dlssd.dll next to the add-on? RELAX takes its place.", old, static_cast<unsigned>(why));
	return rr.has = ok != 0;
}
static bool rr_make(VkCommandBuffer cb, uint32_t w, uint32_t h)
{
	if (!rr_start()) return false;
	if (rr.w == w && rr.ht == h) return !rr.failed;
	if (rr.h || rr.im[0].i) vkDeviceWaitIdle(gpu.dev);
	rr_drop(true); rr.w = w; rr.ht = h; rr.failed = true;
	for (int i = 0; i < RR_N; ++i) if (!img_make(rr.im[i], w, h, g_rr_fmt[i])) { logf("[denoiser] Ray Reconstruction: no memory."); return false; }
	const VkClearColorValue zero{}; const VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
	for (const gimg &g : rr.im) { img_barrier(cb, g.i, VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_GENERAL); vkCmdClearColorImage(cb, g.i, VK_IMAGE_LAYOUT_GENERAL, &zero, 1, &all); }
	full_barrier(cb);
	NVSDK_NGX_DLSSD_Create_Params cp = {}; cp.InDenoiseMode = NVSDK_NGX_DLSS_Denoise_Mode_DLUnified; cp.InRoughnessMode = NVSDK_NGX_DLSS_Roughness_Mode_Packed; cp.InUseHWDepth = NVSDK_NGX_DLSS_Depth_Type_Linear;
	cp.InWidth = cp.InTargetWidth = w; cp.InHeight = cp.InTargetHeight = h; cp.InPerfQualityValue = NVSDK_NGX_PerfQuality_Value_DLAA; cp.InFeatureCreateFlags = NVSDK_NGX_DLSS_Feature_Flags_IsHDR | NVSDK_NGX_DLSS_Feature_Flags_MVLowRes | NVSDK_NGX_DLSS_Feature_Flags_AutoExposure;
	NVSDK_NGX_Result r = NVSDK_NGX_Result_Fail;
	for (const auto p : { NVSDK_NGX_RayReconstruction_Hint_Render_Preset_F, NVSDK_NGX_RayReconstruction_Hint_Render_Preset_E })      // F: the model of DLSS 4.5
	{
		rr.pa->Set(NVSDK_NGX_Parameter_RayReconstruction_Hint_Render_Preset_DLAA, static_cast<unsigned>(p)); rr.h = nullptr; r = NGX_VULKAN_CREATE_DLSSD_EXT1(gpu.dev, cb, 1, 1, &rr.h, rr.pa, &cp);
		if (NVSDK_NGX_SUCCEED(r) && rr.h) { logf("[denoiser] Ray Reconstruction, %ux%u, preset %c.", w, h, p == NVSDK_NGX_RayReconstruction_Hint_Render_Preset_F ? 'F' : 'E'); rr.fresh = true; rr.failed = false; full_barrier(cb); return true; }
	}
	logf("[denoiser] Ray Reconstruction could not be made (0x%08x). RELAX takes its place.", static_cast<unsigned>(r)); rr.h = nullptr; return false;
}
static bool rr_run(VkCommandBuffer cb, float ms, bool reset)
{
	NVSDK_NGX_Resource_VK v[RR_N]; const VkImageSubresourceRange all{ VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
	for (int i = 0; i < RR_N; ++i) v[i] = NVSDK_NGX_Create_ImageView_Resource_VK(rr.im[i].v, rr.im[i].i, all, g_rr_fmt[i], rr.w, rr.ht, i == RR_OUT);
	NVSDK_NGX_VK_DLSSD_Eval_Params e = {}; e.pInColor = &v[RR_COLOR]; e.pInOutput = &v[RR_OUT]; e.pInDepth = &v[RR_DEPTH]; e.pInMotionVectors = &v[RR_MV]; e.pInDiffuseAlbedo = &v[RR_ALBEDO]; e.pInSpecularAlbedo = &v[RR_SPEC];
	e.pInNormals = e.pInRoughness = &v[RR_NORMAL]; e.pInMotionVectorsReflections = &v[RR_REFL_MV]; e.InRenderSubrectDimensions = { rr.w, rr.ht }; e.InReset = reset || rr.fresh; e.InMVScaleX = e.InMVScaleY = 1; e.InFrameTimeDeltaInMsec = ms; rr.fresh = false;
	full_barrier(cb); const NVSDK_NGX_Result r = NGX_VULKAN_EVALUATE_DLSSD_EXT(cb, rr.h, rr.pa, &e); full_barrier(cb);
	if (NVSDK_NGX_SUCCEED(r)) return true;
	rr.failed = true; logf("[denoiser] Ray Reconstruction failed (0x%08x). RELAX takes its place.", static_cast<unsigned>(r)); return false;
}
