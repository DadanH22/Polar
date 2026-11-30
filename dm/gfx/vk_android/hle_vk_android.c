// Direct-Vulkan games on Android (Super Mario Galaxy / Hagi, 010099C022B96000).
// The NVN replay (the rest of dm/gfx/vk_android) answers NVN commands; a game that imports vk* directly needs
// somebody to answer those imports. On Apple that is dm/gfx/vk/hle_vk.m (Vulkan → Metal); this file is its Android
// counterpart: it registers the vk* names the game imports into the host's swhle table and forwards the calls to the
// phone's own Vulkan driver through the device and PFN table of the NVN replay (vka_dev.c). Both front ends share one
// VkDevice / VkQueue, one ANativeWindow, and the same target ABI for the game's own code (guest pointers are host pointers).
//
// Bring-up switches (env.txt, DM_GAME=<id>):
//   DM_VK_DIRECT=1        answer vk* imports here instead of returning "not implemented" (off by default while it is partial)
//   DM_VK_CAPTURE=<dir>   write every SPIR-V module the game hands to vkCreateShaderModule as <sha256[:16]>.spv
//   DM_VK_LOG=1           log object creation
// This file is built on Android only: android/host/CMakeLists.txt globs dm/gfx/vk_android/*.c, not the Apple .m files.
#include "../../host/hle.h"
#include "../../host/plat/plat.h"
#include "vka.h"
#include "vk_android.h"
#include <vulkan/vulkan_vi.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#define DVLOG(...) do { static _Atomic int once_; if (getenv("DM_VK_LOG") && !atomic_exchange(&once_, 1)) VLOG(__VA_ARGS__); } while (0)
#define DVLOG_SOME(N, ...) do { static unsigned n_; unsigned k = ++n_; if (getenv("DM_VK_LOG") && k <= (N)) VLOG(__VA_ARGS__); } while (0)
#define DVRED(...) VRED_ONCE(__VA_ARGS__)

// A hook is off until DM_VK_DIRECT is set: the same binary builds for the NVN games, which must not see half a Vulkan driver.
static int dv_on(void) { static int on = -1; if (on < 0) on = getenv("DM_VK_DIRECT") && strcmp(getenv("DM_VK_DIRECT"), "0"); return on; }
static void dv_close_rp(VkCommandBuffer cb);
static void dv_resume_rp(VkCommandBuffer cb);
static int dv_is_swap_image(VkImage img);
static int dv_is_swap_view(VkImageView v);
static int dv_is_swap_fb(VkFramebuffer f);
static int dv_is_efb_fb(VkFramebuffer f);
static VkImageView dv_swap_view[256]; static int dv_nview;
static VkImageView dv_view_img[512]; static VkImage dv_view_image[512]; static VkFormat dv_view_fmt[512]; static int dv_nviewall;
static VkImage dv_efb_img; static uint32_t dv_efb_w, dv_efb_h; static VkFormat dv_efb_fmt;
static VkFramebuffer dv_efb_fb[16]; static int dv_nefb;
static VkFramebuffer dv_swap_fb[64]; static int dv_nfb;
void dm_vi_layer_crop(int c[4]);   // hle_vi.c: Apple passes this crop to mtl_present_ext (dm/gfx/vk/hle_vk.m:31,1523)

// Virtual swapchain images: the guest sees images made at *its* extent/format, as in hle_vk.m:1469-1480. The
// replay's real phone swapchain (g_img/g_swap below) stays with the host present thread.
#define VMAX 8
static VkImage g_vimg[VMAX]; static VkDeviceMemory g_vmem[VMAX]; static int g_nvimg;
static uint32_t g_vw, g_vh; static VkFormat g_vfmt;
static _Atomic int g_vpresent = -1;   // virtual image index the guest handed to vkQueuePresentKHR, or -1
static VkImageLayout g_vlayout[VMAX]; // final layout the guest left each virtual image in
static VkImageLayout g_efb_layout = VK_IMAGE_LAYOUT_UNDEFINED; // final layout of the EFB colour attachment, updated by its render pass; UNDEFINED until then
static VkImageLayout dv_rp_final[128]; // attachment 0's finalLayout of a render pass, for the virtual-image blit
static int dv_fb_vidx[64];            // virtual image index of a swap framebuffer's colour attachment

static int dv_is_swap_view(VkImageView v) { for (int i = 0; i < dv_nview; i++) if (dv_swap_view[i] == v) return 1; return 0; }
static int dv_is_swap_fb(VkFramebuffer f) { for (int i = 0; i < dv_nfb; i++) if (dv_swap_fb[i] == f) return 1; return 0; }
static VkImage dv_img_of_view(VkImageView v) { for (int i = 0; i < dv_nviewall; i++) if (dv_view_img[i] == v) return dv_view_image[i]; return VK_NULL_HANDLE; }
static VkFormat dv_fmt_of_view(VkImageView v) { for (int i = 0; i < dv_nviewall; i++) if (dv_view_img[i] == v) return dv_view_fmt[i]; return VK_FORMAT_UNDEFINED; }
static int dv_is_efb_fb(VkFramebuffer f) { for (int i = 0; i < dv_nefb; i++) if (dv_efb_fb[i] == f) return 1; return 0; }

#define VK(name, ret, ...) HLE(#name, ret, hk_##name, __VA_ARGS__)
#define STUB(name, ret, ...) VK(name, ret, __VA_ARGS__) { (void)dv_on(); DVRED("direct vk: %s not implemented", #name); return (ret)0; }

// One of the phone driver's functions, resolved once. The replay's vk table has 166 PFNs but not every name Hagi imports.
#define NEED_R(f) \
    static PFN_##f p_##f; \
    if (!p_##f && V.dev) p_##f = (PFN_##f)vk.vkGetDeviceProcAddr(V.dev, #f); \
    if (!p_##f) { DVRED("direct vk: the driver has no %s", #f); return VK_ERROR_FEATURE_NOT_PRESENT; }
#define NEED_V(f) \
    static PFN_##f p_##f; \
    if (!p_##f && V.dev) p_##f = (PFN_##f)vk.vkGetDeviceProcAddr(V.dev, #f); \
    if (!p_##f) { DVRED("direct vk: the driver has no %s", #f); return; }
#define NEED_I(f) \
    static PFN_##f p_##f; \
    if (!p_##f && V.inst) p_##f = (PFN_##f)vk.vkGetInstanceProcAddr(V.inst, #f); \
    if (!p_##f) { DVRED("direct vk: the driver has no %s", #f); return VK_ERROR_FEATURE_NOT_PRESENT; }

// ---------- Proc addresses ----------
static void *dv_lookup(const char *name) {
    if (!name || strncmp(name, "vk", 2)) return NULL;
    unsigned long sz = 0;
    const hle_ent *e = plat_table("swhle", &sz);
    for (int pass = 0; pass < 2; pass++) {
        for (unsigned long i = 0; i + sizeof *e <= sz; i++)   // i is an element index; sizeof *e is only the bound's byte step
            if (!strcmp(e[i].name, name)) {
                if (getenv("DM_VK_LOG")) VLOG("lookup %s -> %p", name, e[i].fn);
                return e[i].fn;
            }
        size_t n = strlen(name);   // core promotions: Hagi and its SDK ask for KHR names of functions now in core
        if (n < 3 || strcmp(name + n - 3, "KHR")) break;
        char core[128]; if (n >= sizeof core) break;
        memcpy(core, name, n - 3); core[n - 3] = 0; name = core;
    }
    if (getenv("DM_VK_LOG")) VLOG("lookup %s -> none", name);
    return NULL;
}

VK(vkGetInstanceProcAddr, PFN_vkVoidFunction, VkInstance instance, const char *name) {
    (void)instance; return (PFN_vkVoidFunction)dv_lookup(name);
}
VK(vkGetDeviceProcAddr, PFN_vkVoidFunction, VkDevice device, const char *name) {
    (void)device; return (PFN_vkVoidFunction)dv_lookup(name);
}

// ---------- Instance and physical device ----------
VK(vkEnumerateInstanceVersion, VkResult, uint32_t *v) { *v = VK_API_VERSION_1_1; return VK_SUCCESS; }
VK(vkEnumerateInstanceLayerProperties, VkResult, uint32_t *n, VkLayerProperties *p) { (void)p; *n = 0; return VK_SUCCESS; }
VK(vkEnumerateInstanceExtensionProperties, VkResult, const char *layer, uint32_t *n, VkExtensionProperties *p) {
    static const char *names[] = {VK_KHR_SURFACE_EXTENSION_NAME, "VK_NN_vi_surface", VK_KHR_GET_PHYSICAL_DEVICE_PROPERTIES_2_EXTENSION_NAME};
    if (layer) { *n = 0; return VK_ERROR_LAYER_NOT_PRESENT; }
    if (!p) { *n = sizeof names / sizeof *names; return VK_SUCCESS; }
    uint32_t k = 0, want = *n;
    for (uint32_t i = 0; i < sizeof names / sizeof *names && k < want; i++) {
        snprintf(p[k].extensionName, sizeof p[k].extensionName, "%s", names[i]); p[k].specVersion = 1; k++;
    }
    *n = k; return k < sizeof names / sizeof *names ? VK_INCOMPLETE : VK_SUCCESS;
}
VK(vkCreateInstance, VkResult, const VkInstanceCreateInfo *ci, const VkAllocationCallbacks *a, VkInstance *out) {
    (void)ci; (void)a;
    if (!dv_on() || !vka_init()) { DVRED("direct vk: no Vulkan device (DM_VK_DIRECT=1)"); return VK_ERROR_INITIALIZATION_FAILED; }
    *out = V.inst; return VK_SUCCESS;
}
VK(vkDestroyInstance, void, VkInstance i, const VkAllocationCallbacks *a) { (void)i; (void)a; }
VK(vkEnumeratePhysicalDevices, VkResult, VkInstance i, uint32_t *n, VkPhysicalDevice *p) {
    (void)i; if (!p) { *n = 1; return VK_SUCCESS; }
    if (!*n) return VK_INCOMPLETE;
    *n = 1; p[0] = V.pd; return VK_SUCCESS;
}

// Tegra X1 limits as the Switch driver reports them. The phone has more of most things; telling the game the smaller
// numbers keeps its own allocator and layout decisions the same as on the console. Where the phone has less, the
// driver's own create calls will say so rather than the game choosing an impossible layout up front.
static void dv_props(VkPhysicalDeviceProperties *p) {
    memset(p, 0, sizeof *p);
    p->apiVersion = VK_API_VERSION_1_1; p->driverVersion = VK_MAKE_API_VERSION(0, 1, 0, 0); p->vendorID = 0x10de; p->deviceID = 0x92ba;
    p->deviceType = VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU; snprintf(p->deviceName, sizeof p->deviceName, "NVIDIA Tegra X1 (nvgpu)");
    VkPhysicalDeviceLimits *l = &p->limits;
    l->maxImageDimension1D = l->maxImageDimension2D = l->maxImageDimensionCube = 16384; l->maxImageDimension3D = 2048; l->maxImageArrayLayers = 2048;
    l->maxTexelBufferElements = 1u << 27; l->maxUniformBufferRange = 65536; l->maxStorageBufferRange = 1u << 30; l->maxPushConstantsSize = 256;
    l->maxMemoryAllocationCount = 4096; l->maxSamplerAllocationCount = 4000; l->bufferImageGranularity = 1024; l->maxBoundDescriptorSets = 8;
    l->maxPerStageDescriptorSamplers = 16; l->maxPerStageDescriptorUniformBuffers = 15; l->maxPerStageDescriptorStorageBuffers = 16;
    l->maxPerStageDescriptorSampledImages = 31; l->maxPerStageDescriptorStorageImages = 8; l->maxPerStageDescriptorInputAttachments = 8; l->maxPerStageResources = 128;
    l->maxDescriptorSetSamplers = 4000; l->maxDescriptorSetUniformBuffers = 90; l->maxDescriptorSetUniformBuffersDynamic = 15;
    l->maxDescriptorSetStorageBuffers = 96; l->maxDescriptorSetStorageBuffersDynamic = 16; l->maxDescriptorSetSampledImages = 4096;
    l->maxDescriptorSetStorageImages = 4096; l->maxDescriptorSetInputAttachments = 8;
    l->maxVertexInputAttributes = 31; l->maxVertexInputBindings = 14; l->maxVertexInputAttributeOffset = 2047; l->maxVertexInputBindingStride = 2048; l->maxVertexOutputComponents = 128;
    l->maxFragmentInputComponents = 128; l->maxFragmentOutputAttachments = 8; l->maxFragmentDualSrcAttachments = 1; l->maxFragmentCombinedOutputResources = 16;
    l->maxComputeSharedMemorySize = 32768; l->maxComputeWorkGroupCount[0] = l->maxComputeWorkGroupCount[1] = l->maxComputeWorkGroupCount[2] = 65535;
    l->maxComputeWorkGroupInvocations = 1024; l->maxComputeWorkGroupSize[0] = l->maxComputeWorkGroupSize[1] = 1024; l->maxComputeWorkGroupSize[2] = 64;
    l->subPixelPrecisionBits = l->subTexelPrecisionBits = l->mipmapPrecisionBits = 8;
    l->maxDrawIndexedIndexValue = l->maxDrawIndirectCount = 0xffffffffu; l->maxSamplerLodBias = 15; l->maxSamplerAnisotropy = 16; l->maxViewports = 1;
    l->maxViewportDimensions[0] = l->maxViewportDimensions[1] = 16384; l->viewportBoundsRange[0] = -32768; l->viewportBoundsRange[1] = 32767; l->viewportSubPixelBits = 8;
    l->minMemoryMapAlignment = 64; l->minTexelBufferOffsetAlignment = l->minUniformBufferOffsetAlignment = l->minStorageBufferOffsetAlignment = 256;
    l->minTexelOffset = -8; l->maxTexelOffset = 7; l->minTexelGatherOffset = -32; l->maxTexelGatherOffset = 31;
    l->minInterpolationOffset = -0.5f; l->maxInterpolationOffset = 0.4375f; l->subPixelInterpolationOffsetBits = 4;
    l->maxFramebufferWidth = l->maxFramebufferHeight = 16384; l->maxFramebufferLayers = 2048;
    l->framebufferColorSampleCounts = l->framebufferDepthSampleCounts = l->framebufferStencilSampleCounts = l->framebufferNoAttachmentsSampleCounts = 0x7;
    l->maxColorAttachments = 8; l->sampledImageColorSampleCounts = l->sampledImageIntegerSampleCounts = l->sampledImageDepthSampleCounts = l->sampledImageStencilSampleCounts = 0x7;
    l->storageImageSampleCounts = 1; l->maxSampleMaskWords = 1; l->timestampComputeAndGraphics = 1; l->timestampPeriod = 1;
    l->maxClipDistances = 8; l->maxCombinedClipAndCullDistances = 8; l->discreteQueuePriorities = 2;
    l->pointSizeRange[0] = 1; l->pointSizeRange[1] = 511; l->lineWidthRange[0] = l->lineWidthRange[1] = 1;
    l->pointSizeGranularity = 0.0625f; l->strictLines = 1; l->standardSampleLocations = 1;
    l->optimalBufferCopyOffsetAlignment = l->optimalBufferCopyRowPitchAlignment = 256; l->nonCoherentAtomSize = 64;
}
static void dv_feats(VkPhysicalDeviceFeatures *f) {
    memset(f, 0, sizeof *f);
    f->robustBufferAccess = f->fullDrawIndexUint32 = f->imageCubeArray = f->independentBlend = f->sampleRateShading = f->dualSrcBlend = 1;
    f->drawIndirectFirstInstance = f->depthClamp = f->depthBiasClamp = f->fillModeNonSolid = f->largePoints = f->samplerAnisotropy = 1;
    f->textureCompressionBC = f->textureCompressionASTC_LDR = f->occlusionQueryPrecise = f->fragmentStoresAndAtomics = 1;
    f->shaderImageGatherExtended = f->shaderClipDistance = f->shaderResourceMinLod = 1;
}
static void dv_mem(VkPhysicalDeviceMemoryProperties *m) {
    memset(m, 0, sizeof *m);
    const VkMemoryPropertyFlags dl = VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, hv = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
    m->memoryTypeCount = 3;
    m->memoryTypes[0] = (VkMemoryType){dl, 0}; m->memoryTypes[1] = (VkMemoryType){dl | hv, 0};
    m->memoryTypes[2] = (VkMemoryType){dl | hv | VK_MEMORY_PROPERTY_HOST_CACHED_BIT, 0};
    m->memoryHeapCount = 1; m->memoryHeaps[0] = (VkMemoryHeap){3ull << 30, VK_MEMORY_HEAP_DEVICE_LOCAL_BIT};
}
VK(vkGetPhysicalDeviceProperties, void, VkPhysicalDevice pd, VkPhysicalDeviceProperties *p) { (void)pd; dv_props(p); }
VK(vkGetPhysicalDeviceProperties2, void, VkPhysicalDevice pd, VkPhysicalDeviceProperties2 *p) { (void)pd; dv_props(&p->properties); }
VK(vkGetPhysicalDeviceFeatures, void, VkPhysicalDevice pd, VkPhysicalDeviceFeatures *f) { (void)pd; dv_feats(f); }
VK(vkGetPhysicalDeviceFeatures2, void, VkPhysicalDevice pd, VkPhysicalDeviceFeatures2 *f) { (void)pd; dv_feats(&f->features); }
VK(vkGetPhysicalDeviceMemoryProperties, void, VkPhysicalDevice pd, VkPhysicalDeviceMemoryProperties *m) { (void)pd; dv_mem(m); }
VK(vkGetPhysicalDeviceMemoryProperties2, void, VkPhysicalDevice pd, VkPhysicalDeviceMemoryProperties2 *m) { (void)pd; dv_mem(&m->memoryProperties); }
VK(vkGetPhysicalDeviceQueueFamilyProperties, void, VkPhysicalDevice pd, uint32_t *n, VkQueueFamilyProperties *p) {
    (void)pd; if (!p) { *n = 1; return; } if (!*n) return;
    *n = 1; p[0] = (VkQueueFamilyProperties){VK_QUEUE_GRAPHICS_BIT | VK_QUEUE_COMPUTE_BIT | VK_QUEUE_TRANSFER_BIT, 16, 64, {1, 1, 1}};
}
VK(vkGetPhysicalDeviceFormatProperties, void, VkPhysicalDevice pd, VkFormat format, VkFormatProperties *p) {
    VkFormatProperties r = {0};
    if (vk.vkGetPhysicalDeviceFormatProperties) vk.vkGetPhysicalDeviceFormatProperties(V.pd, format, &r);
    *p = r;   // the phone's real format support; the game's fmt table comes from the same Vulkan headers
}
VK(vkGetPhysicalDeviceImageFormatProperties, VkResult, VkPhysicalDevice pd, VkFormat format, VkImageType type, VkImageTiling tiling, VkImageUsageFlags usage,
   VkImageCreateFlags flags, VkImageFormatProperties *p) {
    (void)pd; NEED_I(vkGetPhysicalDeviceImageFormatProperties);
    return p_vkGetPhysicalDeviceImageFormatProperties(V.pd, format, type, tiling, usage, flags, p);
}
VK(vkEnumerateDeviceLayerProperties, VkResult, VkPhysicalDevice pd, uint32_t *n, VkLayerProperties *p) { (void)pd; (void)p; *n = 0; return VK_SUCCESS; }
VK(vkEnumerateDeviceExtensionProperties, VkResult, VkPhysicalDevice pd, const char *layer, uint32_t *n, VkExtensionProperties *p) {
    (void)pd; if (layer) { *n = 0; return VK_ERROR_LAYER_NOT_PRESENT; }
    if (vk.vkEnumerateDeviceExtensionProperties) return vk.vkEnumerateDeviceExtensionProperties(V.pd, layer, n, p);
    *n = 0; return VK_SUCCESS;
}

// ---------- Surface and swapchain ----------
// The Switch surface (vkCreateViSurfaceNN) is a handle we own; the swapchain below is made over the launcher's ANativeWindow.
#define VI_SURFACE ((VkSurfaceKHR)(uintptr_t)0x564b5346)
// The console's surface extent, from the same helper hle_vk.m uses (dm/gfx/vk/hle_vk.m:357,366).
static VkExtent2D dv_surf_ext(void) { return dm_opmode() ? (VkExtent2D){1920, 1080} : (VkExtent2D){1280, 720}; }
VK(vkCreateViSurfaceNN, VkResult, VkInstance i, const VkViSurfaceCreateInfoNN *ci, const VkAllocationCallbacks *a, VkSurfaceKHR *out) {
    (void)i; (void)ci; (void)a; *out = VI_SURFACE; DVLOG("CreateViSurfaceNN"); return VK_SUCCESS;
}
VK(vkDestroySurfaceKHR, void, VkInstance i, VkSurfaceKHR s, const VkAllocationCallbacks *a) { (void)i; (void)s; (void)a; }
VK(vkGetPhysicalDeviceSurfaceSupportKHR, VkResult, VkPhysicalDevice pd, uint32_t fam, VkSurfaceKHR s, VkBool32 *ok) {
    (void)pd; (void)s; *ok = fam == V.qf; return VK_SUCCESS;
}
VK(vkGetPhysicalDeviceSurfaceCapabilitiesKHR, VkResult, VkPhysicalDevice pd, VkSurfaceKHR s, VkSurfaceCapabilitiesKHR *c) {
    (void)pd; (void)s;
    DVLOG("GetSurfaceCapabilities -> %ux%u, currentTransform IDENTITY, INHERIT supported", dv_surf_ext().width, dv_surf_ext().height);
    VkSurfaceCapabilitiesKHR real = {0};
    if (V.has_android_surface && vk.vkGetPhysicalDeviceSurfaceCapabilitiesKHR) {
        // No Android window surface here yet (the game's surface is the VI one); report the handheld frame size the
        // game lays out for, and INHERIT as on the console (Galaxy asserts when the surface does not list it).
    }
    memset(c, 0, sizeof *c);
    c->minImageCount = 2; c->maxImageCount = 4;
    // Report the console's surface, as hle_vk.m does: 1280x720 handheld / 1920x1080 docked, IDENTITY as the current
    // transform (INHERIT stays supported for the game that asks for it). The guest now draws into its own virtual
    // images at this extent, so the phone's portrait swapchain never reaches it.
    c->currentExtent = dv_surf_ext(); c->minImageExtent = (VkExtent2D){1, 1}; c->maxImageExtent = (VkExtent2D){1920, 1080};
    c->maxImageArrayLayers = 1; c->currentTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    c->supportedTransforms = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR | VK_SURFACE_TRANSFORM_INHERIT_BIT_KHR;
    c->supportedCompositeAlpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
    c->supportedUsageFlags = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
    (void)real; return VK_SUCCESS;
}
VK(vkGetPhysicalDeviceSurfaceFormatsKHR, VkResult, VkPhysicalDevice pd, VkSurfaceKHR s, uint32_t *n, VkSurfaceFormatKHR *f) {
    (void)pd; (void)s;
    // The replay's swapchain is R8G8B8A8_UNORM: report that first so the game asks for the same format as the images
    // it will actually draw into (its own assert checks this, main+0x4d26e0).
    static const VkSurfaceFormatKHR fs[] = {{VK_FORMAT_R8G8B8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, {VK_FORMAT_B8G8R8A8_UNORM, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR},
                                            {VK_FORMAT_R8G8B8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}, {VK_FORMAT_B8G8R8A8_SRGB, VK_COLOR_SPACE_SRGB_NONLINEAR_KHR}};
    const uint32_t k = sizeof fs / sizeof *fs;
    if (!f) { *n = k; return VK_SUCCESS; }
    uint32_t m = *n < k ? *n : k; memcpy(f, fs, m * sizeof *fs); *n = m; return m < k ? VK_INCOMPLETE : VK_SUCCESS;
}
VK(vkGetPhysicalDeviceSurfacePresentModesKHR, VkResult, VkPhysicalDevice pd, VkSurfaceKHR s, uint32_t *n, VkPresentModeKHR *m) {
    (void)pd; (void)s; if (!m) { *n = 1; return VK_SUCCESS; } if (!*n) return VK_INCOMPLETE;
    *n = 1; m[0] = VK_PRESENT_MODE_FIFO_KHR; return VK_SUCCESS;
}

// ---------- Device and queue ----------
VK(vkCreateDevice, VkResult, VkPhysicalDevice pd, const VkDeviceCreateInfo *ci, const VkAllocationCallbacks *a, VkDevice *out) {
    (void)pd; (void)ci; (void)a; *out = V.dev; DVLOG("CreateDevice"); return VK_SUCCESS;
}
VK(vkDestroyDevice, void, VkDevice d, const VkAllocationCallbacks *a) { (void)d; (void)a; }
VK(vkGetDeviceQueue, void, VkDevice d, uint32_t fam, uint32_t idx, VkQueue *q) { (void)d; (void)fam; (void)idx; *q = V.q; }

// ---------- Memory ----------
// The game allocates with indices 0/1/2 into the three fake memory types above. Map them onto types the phone
// actually has; the bits we report in requirements stay 7 so the game keeps using those three indices.
static uint32_t dv_mem_map[3] = {UINT32_MAX, UINT32_MAX, UINT32_MAX};
static uint32_t dv_real_type(uint32_t fake) {
    if (fake >= 3) return fake;
    uint32_t r = dv_mem_map[fake];
    if (r == UINT32_MAX) {
        static const VkMemoryPropertyFlags want[3] = {VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
            VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT | VK_MEMORY_PROPERTY_HOST_CACHED_BIT};
        r = vka_mem_type(0xffffffff, want[fake], 0);
        if (r == UINT32_MAX) r = vka_mem_type(0xffffffff, 0, 0);
        dv_mem_map[fake] = r;
    }
    return r;
}
VK(vkAllocateMemory, VkResult, VkDevice d, const VkMemoryAllocateInfo *ai, const VkAllocationCallbacks *a, VkDeviceMemory *out) {
    (void)d; (void)a;
    VkMemoryAllocateInfo c = *ai; c.pNext = NULL;   // the game's dedicated-allocation chains describe its NVIDIA driver
    c.memoryTypeIndex = dv_real_type(ai->memoryTypeIndex);
    return vk.vkAllocateMemory(V.dev, &c, NULL, out);
}
VK(vkFreeMemory, void, VkDevice d, VkDeviceMemory m, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkFreeMemory(V.dev, m, NULL); }
VK(vkMapMemory, VkResult, VkDevice d, VkDeviceMemory m, VkDeviceSize off, VkDeviceSize size, VkMemoryMapFlags f, void **out) {
    (void)d; return vk.vkMapMemory(V.dev, m, off, size, f, out);
}
VK(vkUnmapMemory, void, VkDevice d, VkDeviceMemory m) { (void)d; vk.vkUnmapMemory(V.dev, m); }
VK(vkFlushMappedMemoryRanges, VkResult, VkDevice d, uint32_t n, const VkMappedMemoryRange *r) {
    (void)d; NEED_R(vkFlushMappedMemoryRanges); return p_vkFlushMappedMemoryRanges(V.dev, n, r);
}
VK(vkInvalidateMappedMemoryRanges, VkResult, VkDevice d, uint32_t n, const VkMappedMemoryRange *r) {
    (void)d; NEED_R(vkInvalidateMappedMemoryRanges); return p_vkInvalidateMappedMemoryRanges(V.dev, n, r);
}
VK(vkGetBufferMemoryRequirements, void, VkDevice d, VkBuffer b, VkMemoryRequirements *r) {
    (void)d; vk.vkGetBufferMemoryRequirements(V.dev, b, r); r->memoryTypeBits = 7;
}
VK(vkGetImageMemoryRequirements, void, VkDevice d, VkImage i, VkMemoryRequirements *r) {
    (void)d; vk.vkGetImageMemoryRequirements(V.dev, i, r); r->memoryTypeBits = 7;
}
VK(vkGetImageMemoryRequirements2, void, VkDevice d, const VkImageMemoryRequirementsInfo2 *i, VkMemoryRequirements2 *r) {
    (void)d; NEED_V(vkGetImageMemoryRequirements2); p_vkGetImageMemoryRequirements2(V.dev, i, r); r->memoryRequirements.memoryTypeBits = 7;
}
VK(vkGetImageSubresourceLayout, void, VkDevice d, VkImage i, const VkImageSubresource *s, VkSubresourceLayout *l) {
    (void)d; NEED_V(vkGetImageSubresourceLayout); p_vkGetImageSubresourceLayout(V.dev, i, s, l);
}

// ---------- Buffers, images, views, samplers ----------
VK(vkCreateBuffer, VkResult, VkDevice d, const VkBufferCreateInfo *ci, const VkAllocationCallbacks *a, VkBuffer *out) {
    (void)d; (void)a; VkBufferCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreateBuffer(V.dev, &c, NULL, out);
}
VK(vkDestroyBuffer, void, VkDevice d, VkBuffer b, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyBuffer(V.dev, b, NULL); }
VK(vkBindBufferMemory, VkResult, VkDevice d, VkBuffer b, VkDeviceMemory m, VkDeviceSize off) { (void)d; return vk.vkBindBufferMemory(V.dev, b, m, off); }
VK(vkCreateImage, VkResult, VkDevice d, const VkImageCreateInfo *ci, const VkAllocationCallbacks *a, VkImage *out) {
    (void)d; (void)a; VkImageCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreateImage(V.dev, &c, NULL, out);
}
VK(vkDestroyImage, void, VkDevice d, VkImage i, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyImage(V.dev, i, NULL); }
VK(vkBindImageMemory, VkResult, VkDevice d, VkImage i, VkDeviceMemory m, VkDeviceSize off) { (void)d; return vk.vkBindImageMemory(V.dev, i, m, off); }
VK(vkCreateImageView, VkResult, VkDevice d, const VkImageViewCreateInfo *ci, const VkAllocationCallbacks *a, VkImageView *out) {
    (void)d; (void)a;
    int sw = dv_is_swap_image(ci->image);
    if (getenv("DM_VK_LOG")) VLOG("ImageView of %p swap=%d format=%d", (void *)(uintptr_t)ci->image, sw, ci->format);
    VkImageViewCreateInfo c = *ci; c.pNext = NULL;
    VkResult r = vk.vkCreateImageView(V.dev, &c, NULL, out);
    if (r == VK_SUCCESS) {
        if (sw && dv_nview < 256) dv_swap_view[dv_nview++] = *out;
        if (dv_nviewall < 512) { dv_view_img[dv_nviewall] = *out; dv_view_image[dv_nviewall] = ci->image; dv_view_fmt[dv_nviewall] = ci->format; dv_nviewall++; }
    }
    return r;
}
VK(vkDestroyImageView, void, VkDevice d, VkImageView v, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyImageView(V.dev, v, NULL); }
VK(vkCreateSampler, VkResult, VkDevice d, const VkSamplerCreateInfo *ci, const VkAllocationCallbacks *a, VkSampler *out) {
    (void)d; (void)a; VkSamplerCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreateSampler(V.dev, &c, NULL, out);
}
VK(vkDestroySampler, void, VkDevice d, VkSampler s, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroySampler(V.dev, s, NULL); }

// ---------- Descriptors, shaders, pipelines, render passes ----------
VK(vkCreateDescriptorSetLayout, VkResult, VkDevice d, const VkDescriptorSetLayoutCreateInfo *ci, const VkAllocationCallbacks *a, VkDescriptorSetLayout *out) {
    (void)d; (void)a; VkDescriptorSetLayoutCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreateDescriptorSetLayout(V.dev, &c, NULL, out);
}
VK(vkDestroyDescriptorSetLayout, void, VkDevice d, VkDescriptorSetLayout l, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyDescriptorSetLayout(V.dev, l, NULL); }
VK(vkCreateDescriptorPool, VkResult, VkDevice d, const VkDescriptorPoolCreateInfo *ci, const VkAllocationCallbacks *a, VkDescriptorPool *out) {
    (void)d; (void)a; VkDescriptorPoolCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreateDescriptorPool(V.dev, &c, NULL, out);
}
VK(vkDestroyDescriptorPool, void, VkDevice d, VkDescriptorPool p, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyDescriptorPool(V.dev, p, NULL); }
VK(vkAllocateDescriptorSets, VkResult, VkDevice d, const VkDescriptorSetAllocateInfo *ai, VkDescriptorSet *out) { (void)d; return vk.vkAllocateDescriptorSets(V.dev, ai, out); }
VK(vkFreeDescriptorSets, VkResult, VkDevice d, VkDescriptorPool p, uint32_t n, const VkDescriptorSet *s) {
    (void)d; NEED_R(vkFreeDescriptorSets); return p_vkFreeDescriptorSets(V.dev, p, n, s);
}
VK(vkUpdateDescriptorSets, void, VkDevice d, uint32_t nw, const VkWriteDescriptorSet *w, uint32_t nc, const VkCopyDescriptorSet *c) {
    (void)d; DVLOG("UpdateDescriptorSets %u writes %u copies", nw, nc); vk.vkUpdateDescriptorSets(V.dev, nw, w, nc, c);
}
VK(vkCreatePipelineLayout, VkResult, VkDevice d, const VkPipelineLayoutCreateInfo *ci, const VkAllocationCallbacks *a, VkPipelineLayout *out) {
    (void)d; (void)a; VkPipelineLayoutCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreatePipelineLayout(V.dev, &c, NULL, out);
}
VK(vkDestroyPipelineLayout, void, VkDevice d, VkPipelineLayout l, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyPipelineLayout(V.dev, l, NULL); }

// SPIR-V is generated by the game itself; write it out when asked so bring-up on a phone needs no Mac capture.
static void dv_capture(const void *code, size_t n) {
    const char *dir = getenv("DM_VK_CAPTURE");
    if (!dir) return;
    unsigned char digest[32];
    plat_sha256(code, n, digest);
    char key[33];
    for (int i = 0; i < 16; i++) snprintf(key + i * 2, 3, "%02x", digest[i]);
    char path[512]; snprintf(path, sizeof path, "%s/%s.spv", dir, key);
    char tmp[552]; snprintf(tmp, sizeof tmp, "%s.tmp", path);
    FILE *f = fopen(tmp, "wb"); if (!f) return;
    fwrite(code, 1, n, f); fclose(f); rename(tmp, path);
}
VK(vkCreateShaderModule, VkResult, VkDevice d, const VkShaderModuleCreateInfo *ci, const VkAllocationCallbacks *a, VkShaderModule *out) {
    (void)d; (void)a; dv_capture(ci->pCode, ci->codeSize);
    VkShaderModuleCreateInfo c = *ci; c.pNext = NULL;
    return vk.vkCreateShaderModule(V.dev, &c, NULL, out);
}
VK(vkDestroyShaderModule, void, VkDevice d, VkShaderModule m, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyShaderModule(V.dev, m, NULL); }
// The game's pipeline caches contain NVIDIA binary blobs; a phone driver cannot consume them. Give it an empty cache.
VkPipelineCache g_empty_cache;
VK(vkCreatePipelineCache, VkResult, VkDevice d, const VkPipelineCacheCreateInfo *ci, const VkAllocationCallbacks *a, VkPipelineCache *out) {
    (void)d; (void)ci; (void)a;
    if (!g_empty_cache) {
        VkPipelineCacheCreateInfo c = {VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO};
        vk.vkCreatePipelineCache(V.dev, &c, NULL, &g_empty_cache);
    }
    *out = g_empty_cache; return VK_SUCCESS;
}
VK(vkDestroyPipelineCache, void, VkDevice d, VkPipelineCache c, const VkAllocationCallbacks *a) { (void)d; (void)c; (void)a; }
VK(vkGetPipelineCacheData, VkResult, VkDevice d, VkPipelineCache c, size_t *n, void *data) {
    (void)d; (void)c; if (!data) { *n = 0; return VK_SUCCESS; } *n = 0; return VK_INCOMPLETE;
}
VK(vkMergePipelineCaches, VkResult, VkDevice d, VkPipelineCache dst, uint32_t n, const VkPipelineCache *src) {
    (void)d; (void)dst; (void)n; (void)src; return VK_SUCCESS;
}
VK(vkCreateGraphicsPipelines, VkResult, VkDevice d, VkPipelineCache cache, uint32_t n, const VkGraphicsPipelineCreateInfo *ci,
   const VkAllocationCallbacks *a, VkPipeline *out) {
    (void)d; (void)cache; (void)a; DVLOG("CreateGraphicsPipelines %u", n);
    for (uint32_t i = 0; i < n; i++) {
        VkGraphicsPipelineCreateInfo c = ci[i]; c.pNext = NULL;
        VkResult r = vk.vkCreateGraphicsPipelines(V.dev, VK_NULL_HANDLE, 1, &c, NULL, &out[i]);
        if (r != VK_SUCCESS && getenv("DM_VK_LOG")) VLOG("CreateGraphicsPipelines %u -> %d", i, r);
        if (r != VK_SUCCESS) return r;
    }
    return VK_SUCCESS;
}
VK(vkCreateComputePipelines, VkResult, VkDevice d, VkPipelineCache cache, uint32_t n, const VkComputePipelineCreateInfo *ci,
   const VkAllocationCallbacks *a, VkPipeline *out) {
    (void)d; (void)cache; (void)a;
    for (uint32_t i = 0; i < n; i++) {
        VkComputePipelineCreateInfo c = ci[i]; c.pNext = NULL;
        VkResult r = vk.vkCreateComputePipelines(V.dev, VK_NULL_HANDLE, 1, &c, NULL, &out[i]);
        if (r != VK_SUCCESS) return r;
    }
    return VK_SUCCESS;
}
VK(vkDestroyPipeline, void, VkDevice d, VkPipeline p, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyPipeline(V.dev, p, NULL); }
// A render pass with LOAD instead of CLEAR, to resume a pass after a copy the game issued in the middle of it.
static VkRenderPass dv_rp_orig[128], dv_rp_twin[128]; static int dv_nrp;
static VkRenderPass dv_twin(VkRenderPass rp) {
    for (int i = 0; i < dv_nrp; i++) if (dv_rp_orig[i] == rp) return dv_rp_twin[i];
    return VK_NULL_HANDLE;
}
VK(vkCreateRenderPass, VkResult, VkDevice d, const VkRenderPassCreateInfo *ci, const VkAllocationCallbacks *a, VkRenderPass *out) {
    (void)d; (void)a;
    VkRenderPassCreateInfo c = *ci; c.pNext = NULL;
    VkResult r = vk.vkCreateRenderPass(V.dev, &c, NULL, out);
    if (r == VK_SUCCESS && ci->attachmentCount) {
        DVLOG_SOME(8, "RenderPass %u attachments", ci->attachmentCount);
        for (uint32_t i = 0; i < ci->attachmentCount; i++)
            DVLOG_SOME(8, "  attachment %u format=%d storeOp=%d stencilStoreOp=%d finalLayout=%d", i, ci->pAttachments[i].format,
                       ci->pAttachments[i].storeOp, ci->pAttachments[i].stencilStoreOp, ci->pAttachments[i].finalLayout);
    }
    if (r == VK_SUCCESS && dv_nrp < 128 && ci->attachmentCount) {
        dv_rp_final[dv_nrp] = ci->pAttachments[0].finalLayout;
        uint32_t n = ci->attachmentCount;
        VkAttachmentDescription *ad = calloc(n, sizeof *ad);
        if (ad) {
            for (uint32_t i = 0; i < n; i++) {
                ad[i] = ci->pAttachments[i];
                ad[i].loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                ad[i].stencilLoadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
                // The game copies out of an attachment while its pass is open. Apple encodes that copy inside the pass;
                // on a tile-based driver the pass must be ended around it, so the tile has to be stored to memory first.
                ad[i].storeOp = VK_ATTACHMENT_STORE_OP_STORE;
                ad[i].initialLayout = ad[i].finalLayout;
            }
            VkRenderPassCreateInfo lc = c; lc.pAttachments = ad;
            VkRenderPass twin = VK_NULL_HANDLE;
            if (vk.vkCreateRenderPass(V.dev, &lc, NULL, &twin) == VK_SUCCESS) {
                dv_rp_orig[dv_nrp] = *out; dv_rp_twin[dv_nrp] = twin; dv_nrp++;
            }
            free(ad);
        }
    }
    return r;
}
VK(vkDestroyRenderPass, void, VkDevice d, VkRenderPass p, const VkAllocationCallbacks *a) { (void)d; (void)a; NEED_V(vkDestroyRenderPass); p_vkDestroyRenderPass(V.dev, p, NULL); }
VK(vkCreateFramebuffer, VkResult, VkDevice d, const VkFramebufferCreateInfo *ci, const VkAllocationCallbacks *a, VkFramebuffer *out) {
    (void)d; (void)a;
    int sw = ci->attachmentCount && ci->pAttachments && dv_is_swap_view(ci->pAttachments[0]);
    if (ci->attachmentCount >= 2 && ci->pAttachments) {   // the game's colour+depth EFB: the picture is in attachment 0
        VkImage im = dv_img_of_view(ci->pAttachments[0]);
        if (im && !dv_is_swap_image(im)) {
            dv_efb_img = im; dv_efb_w = ci->width; dv_efb_h = ci->height; dv_efb_fmt = dv_fmt_of_view(ci->pAttachments[0]);
            if (getenv("DM_VK_LOG")) VLOG("EFB candidate image %p %ux%u format %d", (void *)(uintptr_t)im, dv_efb_w, dv_efb_h, dv_efb_fmt);
        }
    }
    if (getenv("DM_VK_LOG")) VLOG("Framebuffer %u attachments %ux%u swap=%d", ci->attachmentCount, ci->width, ci->height, sw);
    VkFramebufferCreateInfo c = *ci; c.pNext = NULL;
    VkResult r = vk.vkCreateFramebuffer(V.dev, &c, NULL, out);
    if (r == VK_SUCCESS && sw && dv_nfb < 64) {
        int vi = -1;
        VkImage im = ci->pAttachments ? dv_img_of_view(ci->pAttachments[0]) : VK_NULL_HANDLE;
        for (int j = 0; j < g_nvimg; j++) if (g_vimg[j] == im) { vi = j; break; }
        dv_swap_fb[dv_nfb] = *out; dv_fb_vidx[dv_nfb] = vi; dv_nfb++;
    }
    if (r == VK_SUCCESS && ci->attachmentCount >= 2 && dv_nefb < 16) dv_efb_fb[dv_nefb++] = *out;
    return r;
}
VK(vkDestroyFramebuffer, void, VkDevice d, VkFramebuffer f, const VkAllocationCallbacks *a) { (void)d; (void)a; NEED_V(vkDestroyFramebuffer); p_vkDestroyFramebuffer(V.dev, f, NULL); }

// ---------- Command buffers ----------
VK(vkCreateCommandPool, VkResult, VkDevice d, const VkCommandPoolCreateInfo *ci, const VkAllocationCallbacks *a, VkCommandPool *out) {
    (void)d; (void)a; VkCommandPoolCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreateCommandPool(V.dev, &c, NULL, out);
}
VK(vkDestroyCommandPool, void, VkDevice d, VkCommandPool p, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyCommandPool(V.dev, p, NULL); }
VK(vkAllocateCommandBuffers, VkResult, VkDevice d, const VkCommandBufferAllocateInfo *ai, VkCommandBuffer *out) { (void)d; return vk.vkAllocateCommandBuffers(V.dev, ai, out); }
VK(vkFreeCommandBuffers, void, VkDevice d, VkCommandPool p, uint32_t n, const VkCommandBuffer *cb) {
    (void)d; NEED_V(vkFreeCommandBuffers); p_vkFreeCommandBuffers(V.dev, p, n, cb);
}
VK(vkBeginCommandBuffer, VkResult, VkCommandBuffer cb, const VkCommandBufferBeginInfo *bi) {
    VkCommandBufferBeginInfo c = *bi; c.pNext = NULL; return vk.vkBeginCommandBuffer(cb, &c);
}
VK(vkEndCommandBuffer, VkResult, VkCommandBuffer cb) { dv_close_rp(cb); return vk.vkEndCommandBuffer(cb); }
VK(vkResetCommandBuffer, VkResult, VkCommandBuffer cb, VkCommandBufferResetFlags f) { return vk.vkResetCommandBuffer(cb, f); }

// Hagi ends its render pass and then issues more draws (the Mac layer resumes the pass around in-pass copies). A real
// Vulkan driver needs those draws inside a pass, so keep the pass open and only close it when the game ends or reopens
// the command buffer. The game's own vkCmdEndRenderPass is recorded as a request, not executed immediately.
static PFN_vkCmdEndRenderPass dv_end_rp;
static VkCommandBuffer dv_rp_cb[128];
static int dv_rp_on[128];
static VkRenderPassBeginInfo dv_saved[128];
static VkClearValue dv_clear[128][8];
static void dv_close_rp(VkCommandBuffer cb) {
    for (int i = 0; i < 128; i++) if (dv_rp_on[i] && dv_rp_cb[i] == cb) {
        dv_rp_on[i] = 0;
        if (!dv_end_rp && V.dev) dv_end_rp = (PFN_vkCmdEndRenderPass)vk.vkGetDeviceProcAddr(V.dev, "vkCmdEndRenderPass");
        if (dv_end_rp) dv_end_rp(cb);
        return;
    }
}
static int dv_rp_active(VkCommandBuffer cb) {
    for (int i = 0; i < 128; i++) if (dv_rp_on[i] && dv_rp_cb[i] == cb) return 1;
    return 0;
}
static void dv_open_rp(VkCommandBuffer cb, const VkRenderPassBeginInfo *bi) {
    int free_ = -1;
    for (int i = 0; i < 128; i++) if (dv_rp_cb[i] == cb && dv_rp_on[i]) { dv_close_rp(cb); break; }
    for (int i = 0; i < 128; i++) if (!dv_rp_on[i] && free_ < 0) free_ = i;
    if (free_ >= 0) {
        dv_rp_cb[free_] = cb; dv_rp_on[free_] = 1;
        dv_saved[free_] = *bi; dv_saved[free_].pNext = NULL;
        uint32_t nc = bi->clearValueCount < 8 ? bi->clearValueCount : 8;
        if (nc && bi->pClearValues) memcpy(dv_clear[free_], bi->pClearValues, nc * sizeof *dv_clear[free_]);
        dv_saved[free_].clearValueCount = nc; dv_saved[free_].pClearValues = dv_clear[free_];
    }
}
static void dv_resume_rp(VkCommandBuffer cb) {
    for (int i = 0; i < 128; i++) if (dv_rp_on[i] && dv_rp_cb[i] == cb) {
        VkRenderPass twin = dv_twin(dv_saved[i].renderPass);
        if (!twin) return;
        static PFN_vkCmdBeginRenderPass begin;
        if (!begin && V.dev) begin = (PFN_vkCmdBeginRenderPass)vk.vkGetDeviceProcAddr(V.dev, "vkCmdBeginRenderPass");
        if (!begin) return;
        VkRenderPassBeginInfo bi = dv_saved[i];
        bi.renderPass = twin; bi.clearValueCount = 0; bi.pClearValues = NULL;
        begin(cb, &bi, VK_SUBPASS_CONTENTS_INLINE);
        return;
    }
}
VK(vkCmdBeginRenderPass, void, VkCommandBuffer cb, const VkRenderPassBeginInfo *bi, VkSubpassContents contents) {
    if (getenv("DM_VK_LOG")) VLOG("CmdBeginRenderPass fb=%p swapfb=%d efbfb=%d", (void *)(uintptr_t)bi->framebuffer, dv_is_swap_fb(bi->framebuffer), dv_is_efb_fb(bi->framebuffer));
    if (dv_is_swap_fb(bi->framebuffer)) {   // remember the layout the guest will leave this virtual image in, for the host blit
        for (int i = 0; i < dv_nfb; i++) if (dv_swap_fb[i] == bi->framebuffer && dv_fb_vidx[i] >= 0) {
            for (int j = 0; j < dv_nrp; j++) if (dv_rp_orig[j] == bi->renderPass) {
                if (dv_rp_final[j]) g_vlayout[dv_fb_vidx[i]] = dv_rp_final[j];
                break;
            }
            break;
        }
    }
    if (dv_is_efb_fb(bi->framebuffer)) {   // the layout the EFB is really left in, instead of the hardcoded GENERAL in the blit
        for (int j = 0; j < dv_nrp; j++) if (dv_rp_orig[j] == bi->renderPass) { if (dv_rp_final[j]) g_efb_layout = dv_rp_final[j]; break; }
        static int told; if (!told++) VLOG("EFB pass finalLayout=%d", (int)g_efb_layout);
    }
    dv_open_rp(cb, bi);
    VkRenderPassBeginInfo c = *bi; c.pNext = NULL; NEED_V(vkCmdBeginRenderPass); p_vkCmdBeginRenderPass(cb, &c, contents);
}
VK(vkCmdEndRenderPass, void, VkCommandBuffer cb) { DVLOG("CmdEndRenderPass (deferred)"); (void)cb; }
VK(vkCmdBindPipeline, void, VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipeline p) { DVLOG("CmdBindPipeline %d %p", bp, (void *)(uintptr_t)p); NEED_V(vkCmdBindPipeline); p_vkCmdBindPipeline(cb, bp, p); }
VK(vkCmdBindDescriptorSets, void, VkCommandBuffer cb, VkPipelineBindPoint bp, VkPipelineLayout l, uint32_t first, uint32_t n,
   const VkDescriptorSet *sets, uint32_t nd, const uint32_t *dyn) {
    DVLOG("CmdBindDescriptorSets first=%u n=%u dyn=%u", first, n, nd);
    NEED_V(vkCmdBindDescriptorSets); p_vkCmdBindDescriptorSets(cb, bp, l, first, n, sets, nd, dyn);
}
VK(vkCmdBindVertexBuffers, void, VkCommandBuffer cb, uint32_t first, uint32_t n, const VkBuffer *b, const VkDeviceSize *off) {
    NEED_V(vkCmdBindVertexBuffers); p_vkCmdBindVertexBuffers(cb, first, n, b, off);
}
VK(vkCmdBindIndexBuffer, void, VkCommandBuffer cb, VkBuffer b, VkDeviceSize off, VkIndexType t) {
    NEED_V(vkCmdBindIndexBuffer); p_vkCmdBindIndexBuffer(cb, b, off, t);
}
VK(vkCmdSetViewport, void, VkCommandBuffer cb, uint32_t first, uint32_t n, const VkViewport *v) { NEED_V(vkCmdSetViewport); p_vkCmdSetViewport(cb, first, n, v); }
VK(vkCmdSetScissor, void, VkCommandBuffer cb, uint32_t first, uint32_t n, const VkRect2D *r) { NEED_V(vkCmdSetScissor); p_vkCmdSetScissor(cb, first, n, r); }
VK(vkCmdDraw, void, VkCommandBuffer cb, uint32_t v, uint32_t i, uint32_t fv, uint32_t fi) {
    DVLOG("CmdDraw %u/%u", v, i); if (!dv_rp_active(cb)) { DVRED("direct vk: draw outside a render pass skipped"); return; }
    NEED_V(vkCmdDraw); p_vkCmdDraw(cb, v, i, fv, fi);
}
VK(vkCmdDrawIndexed, void, VkCommandBuffer cb, uint32_t i, uint32_t n, uint32_t fi, int32_t vo, uint32_t fv) {
    DVLOG("CmdDrawIndexed %u/%u", i, n); if (!dv_rp_active(cb)) { DVRED("direct vk: indexed draw outside a render pass skipped"); return; }
    NEED_V(vkCmdDrawIndexed); p_vkCmdDrawIndexed(cb, i, n, fi, vo, fv);
}
VK(vkCmdPushConstants, void, VkCommandBuffer cb, VkPipelineLayout l, VkShaderStageFlags s, uint32_t off, uint32_t n, const void *d) {
    NEED_V(vkCmdPushConstants); p_vkCmdPushConstants(cb, l, s, off, n, d);
}
VK(vkCmdPipelineBarrier, void, VkCommandBuffer cb, VkPipelineStageFlags src, VkPipelineStageFlags dst, VkDependencyFlags dep,
   uint32_t nm, const VkMemoryBarrier *mb, uint32_t nb, const VkBufferMemoryBarrier *bb, uint32_t ni, const VkImageMemoryBarrier *ib) {
    NEED_V(vkCmdPipelineBarrier); p_vkCmdPipelineBarrier(cb, src, dst, dep, nm, mb, nb, bb, ni, ib);
}
VK(vkCmdCopyImage, void, VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkImage d, VkImageLayout dl, uint32_t n, const VkImageCopy *r) {
    if (getenv("DM_VK_LOG")) VLOG("CmdCopyImage %u regions src=%p dst=%p oldLayout=%d newLayout=%d swap=%d", n, (void *)(uintptr_t)s, (void *)(uintptr_t)d, sl, dl, dv_is_swap_image(d));
    if (dv_rp_active(cb)) { dv_close_rp(cb); }   // Vulkan forbids copies inside a pass
    NEED_V(vkCmdCopyImage); p_vkCmdCopyImage(cb, s, sl, d, dl, n, r);
    dv_resume_rp(cb);
}
VK(vkCmdCopyImageToBuffer, void, VkCommandBuffer cb, VkImage s, VkImageLayout sl, VkBuffer d, uint32_t n, const VkBufferImageCopy *r) {
    if (dv_rp_active(cb)) dv_close_rp(cb);
    NEED_V(vkCmdCopyImageToBuffer); p_vkCmdCopyImageToBuffer(cb, s, sl, d, n, r);
    dv_resume_rp(cb);
}
VK(vkCmdBeginQuery, void, VkCommandBuffer cb, VkQueryPool p, uint32_t q, VkQueryControlFlags f) { NEED_V(vkCmdBeginQuery); p_vkCmdBeginQuery(cb, p, q, f); }
VK(vkCmdEndQuery, void, VkCommandBuffer cb, VkQueryPool p, uint32_t q) { NEED_V(vkCmdEndQuery); p_vkCmdEndQuery(cb, p, q); }
VK(vkCmdResetQueryPool, void, VkCommandBuffer cb, VkQueryPool p, uint32_t f, uint32_t n) { NEED_V(vkCmdResetQueryPool); p_vkCmdResetQueryPool(cb, p, f, n); }
VK(vkCmdWriteTimestamp, void, VkCommandBuffer cb, VkPipelineStageFlagBits s, VkQueryPool p, uint32_t q) {
    NEED_V(vkCmdWriteTimestamp); p_vkCmdWriteTimestamp(cb, s, p, q);
}

// ---------- Submission and synchronisation ----------
VK(vkQueueSubmit, VkResult, VkQueue q, uint32_t n, const VkSubmitInfo *si, VkFence f) {
    (void)q;
    if (getenv("DM_VK_LOG")) {
        VLOG("QueueSubmit %u fence %p", n, (void *)(uintptr_t)f);
        for (uint32_t i = 0; i < n; i++) VLOG("  submit %u: %u cb, %u waits, %u signals", i, si[i].commandBufferCount, si[i].waitSemaphoreCount, si[i].signalSemaphoreCount);
    }
    pthread_mutex_lock(&V.qmu);
    VkResult r = vk.vkQueueSubmit(V.q, n, si, f);
    pthread_mutex_unlock(&V.qmu);
    return r;
}
VK(vkQueueWaitIdle, VkResult, VkQueue q) { (void)q; NEED_R(vkQueueWaitIdle); return p_vkQueueWaitIdle(V.q); }
VK(vkDeviceWaitIdle, VkResult, VkDevice d) { (void)d; return vk.vkDeviceWaitIdle(V.dev); }
VK(vkCreateFence, VkResult, VkDevice d, const VkFenceCreateInfo *ci, const VkAllocationCallbacks *a, VkFence *out) {
    (void)d; (void)a; VkResult r = vk.vkCreateFence(V.dev, ci, NULL, out);
    if (getenv("DM_VK_LOG")) VLOG("CreateFence -> %p flags %d r=%d", (void *)(uintptr_t)*out, ci->flags, r);
    return r;
}
VK(vkDestroyFence, void, VkDevice d, VkFence f, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroyFence(V.dev, f, NULL); }
VK(vkResetFences, VkResult, VkDevice d, uint32_t n, const VkFence *f) {
    (void)d; static unsigned k; unsigned call = ++k;
    if (getenv("DM_VK_LOG") && (call <= 8 || call % 256 == 0)) VLOG("ResetFences n=%u first=%p (call %u)", n, n ? (void *)(uintptr_t)f[0] : NULL, call);
    return vk.vkResetFences(V.dev, n, f);
}
VK(vkGetFenceStatus, VkResult, VkDevice d, VkFence f) {
    (void)d; VkResult r = vk.vkGetFenceStatus(V.dev, f);
    static unsigned k; unsigned call = ++k;   // an error is always logged; successes only at the start, so a poll loop stays readable
    if (getenv("DM_VK_LOG") && ((r != VK_SUCCESS && r != VK_NOT_READY) || call <= 8)) VLOG("GetFenceStatus %p -> %d (call %u)", (void *)(uintptr_t)f, r, call);
    return r;
}
VK(vkWaitForFences, VkResult, VkDevice d, uint32_t n, const VkFence *f, VkBool32 all, uint64_t ns) {
    (void)d;
    // Turnip returns VK_ERROR_DEVICE_LOST from vkWaitForFences here although the fences are valid and later submits
    // succeed. Poll the fence status instead, which is the same answer without that driver behaviour.
    uint64_t start = now_ns();
    for (;;) {
        unsigned sig = 0;
        for (uint32_t i = 0; i < n; i++) {
            VkResult sr = vk.vkGetFenceStatus(V.dev, f[i]);
            if (getenv("DM_VK_LOG") && i == 0) { static unsigned poll; if ((poll++ % 200) == 0) VLOG("fence poll %p -> %d", (void *)(uintptr_t)f[i], sr); }
            if (sr == VK_SUCCESS) sig++;
            else if (sr == VK_ERROR_DEVICE_LOST) return sr;
        }
        if (all ? sig == n : sig > 0) return VK_SUCCESS;
        if (ns != UINT64_MAX && now_ns() - start >= ns) return VK_TIMEOUT;
        usleep(200);
    }
}
VK(vkCreateSemaphore, VkResult, VkDevice d, const VkSemaphoreCreateInfo *ci, const VkAllocationCallbacks *a, VkSemaphore *out) {
    (void)d; (void)a; VkSemaphoreCreateInfo c = *ci; c.pNext = NULL; return vk.vkCreateSemaphore(V.dev, &c, NULL, out);
}
VK(vkDestroySemaphore, void, VkDevice d, VkSemaphore s, const VkAllocationCallbacks *a) { (void)d; (void)a; vk.vkDestroySemaphore(V.dev, s, NULL); }
VK(vkCreateQueryPool, VkResult, VkDevice d, const VkQueryPoolCreateInfo *ci, const VkAllocationCallbacks *a, VkQueryPool *out) {
    (void)d; (void)a; NEED_R(vkCreateQueryPool); VkQueryPoolCreateInfo c = *ci; c.pNext = NULL; return p_vkCreateQueryPool(V.dev, &c, NULL, out);
}
VK(vkDestroyQueryPool, void, VkDevice d, VkQueryPool p, const VkAllocationCallbacks *a) { (void)d; (void)a; NEED_V(vkDestroyQueryPool); p_vkDestroyQueryPool(V.dev, p, NULL); }
VK(vkGetQueryPoolResults, VkResult, VkDevice d, VkQueryPool p, uint32_t first, uint32_t n, size_t sz, void *out, VkDeviceSize stride, VkQueryResultFlags f) {
    (void)d; static unsigned k; unsigned call = ++k;
    if (getenv("DM_VK_LOG") && (call <= 8 || call % 256 == 0)) VLOG("GetQueryPoolResults pool=%p first=%u n=%u flags=%#x (call %u)", (void *)(uintptr_t)p, first, n, f, call);
    NEED_R(vkGetQueryPoolResults); return p_vkGetQueryPoolResults(V.dev, p, first, n, sz, out, stride, f);
}

// ---------- Swapchain and present ----------
// Do not make a second surface over the launcher's window: the replay's present thread takes that window and
// vkCreateAndroidSurfaceKHR races with it (VK_ERROR_SURFACE_LOST_KHR). The replay keeps the real phone swapchain;
// the guest gets its own virtual images at the extent/format it asked for (hle_vk.m:1469-1480) and the host blit
// puts the presented virtual image into the phone swapchain.
static VkSwapchainKHR g_swap;
static VkImage g_img[8];
static uint32_t g_nimg, g_w, g_h, g_last_idx;
static VkFormat g_fmt;
static int dv_is_swap_image(VkImage img) {
    for (int i = 0; i < g_nvimg; i++) if (g_vimg[i] == img) return 1;
    return 0;
}
// Hagi never reaches its own vkQueuePresentKHR hook in this bring-up: it blocks on the next real acquire instead. Drive
// the shared swapchain from the host at the display rate with the last image the game drew into.
static VkCommandPool g_bpool; static VkCommandBuffer g_bcb; static VkFence g_bfence; static VkSemaphore g_bacq, g_bsig;
static void dv_blit_init(void) {
    if (g_bcb) return;
    VkCommandPoolCreateInfo pi = {VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO, .flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT, .queueFamilyIndex = V.qf};
    if (vk.vkCreateCommandPool(V.dev, &pi, NULL, &g_bpool)) return;
    VkCommandBufferAllocateInfo ai = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO, .commandPool = g_bpool, .level = VK_COMMAND_BUFFER_LEVEL_PRIMARY, .commandBufferCount = 1};
    if (vk.vkAllocateCommandBuffers(V.dev, &ai, &g_bcb)) return;
    VkFenceCreateInfo fi = {VK_STRUCTURE_TYPE_FENCE_CREATE_INFO, .flags = VK_FENCE_CREATE_SIGNALED_BIT};
    VkSemaphoreCreateInfo sci = {VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
    vk.vkCreateFence(V.dev, &fi, NULL, &g_bfence); vk.vkCreateSemaphore(V.dev, &sci, NULL, &g_bacq); vk.vkCreateSemaphore(V.dev, &sci, NULL, &g_bsig);
}
static void dv_present_blit(uint32_t idx) {
    dv_blit_init();
    if (!g_bcb || !g_swap) return;
    int vi = atomic_load_explicit(&g_vpresent, memory_order_acquire);
    int use_v = vi >= 0 && vi < g_nvimg && g_vimg[vi] != VK_NULL_HANDLE;
    if (!use_v && !dv_efb_img) return;
    VkImage src = use_v ? g_vimg[vi] : dv_efb_img;
    uint32_t sw = use_v ? g_vw : dv_efb_w, sh = use_v ? g_vh : dv_efb_h;
    VkImageLayout sl = use_v ? g_vlayout[vi] : g_efb_layout;
    static int told_layout; if (sl != VK_IMAGE_LAYOUT_GENERAL && !told_layout++) VLOG("blit source layout now %d", sl);
    int crop[4] = {0, 0, (int)sw, (int)sh};
    {   // Apple's present shows only the vi layer crop (hle_vk.m:1523-1527), for either source
        int c[4]; dm_vi_layer_crop(c);
        if (c[2] > 0 && c[3] > 0 && c[0] >= 0 && c[1] >= 0 && c[0] + c[2] <= (int)sw && c[1] + c[3] <= (int)sh) {
            crop[0] = c[0]; crop[1] = c[1]; crop[2] = c[2]; crop[3] = c[3];
        }
    }
    pthread_mutex_lock(&V.qmu);
    // Turnip reports VK_ERROR_DEVICE_LOST from vkWaitForFences on a valid fence while the queue keeps working (the same
    // behaviour the guest's hook at vkWaitForFences works around). Poll the fence status instead, and still surface any
    // real error instead of ignoring it.
    uint64_t wt0 = now_ns(); VkResult wr = VK_NOT_READY;
    for (;;) {
        wr = vk.vkGetFenceStatus(V.dev, g_bfence);
        if (wr == VK_SUCCESS) break;
        if (wr != VK_NOT_READY || now_ns() - wt0 >= 1000000000ull) {
            VRED("direct vk: blit fence status -> %d (vka_hung=%d), present skipped", wr, vka_hung());
            pthread_mutex_unlock(&V.qmu); return;
        }
        usleep(200);
    }
    vk.vkResetFences(V.dev, 1, &g_bfence);
    vk.vkResetCommandBuffer(g_bcb, 0);
    VkCommandBufferBeginInfo bi = {VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO, .flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT};
    vk.vkBeginCommandBuffer(g_bcb, &bi);
    VkImageMemoryBarrier b[2] = {
        {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT, VK_ACCESS_TRANSFER_READ_BIT,
         sl, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, V.qf, V.qf, src, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}},
        {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, 0, VK_ACCESS_TRANSFER_WRITE_BIT,
         VK_IMAGE_LAYOUT_UNDEFINED, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, V.qf, V.qf, g_img[idx], {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}},
    };
    vk.vkCmdPipelineBarrier(g_bcb, VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 2, b);
    VkImageBlit r = {{VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{crop[0], crop[1], 0}, {crop[0] + crop[2], crop[1] + crop[3], 1}},
                     {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1}, {{0, 0, 0}, {g_w, g_h, 1}}};
    vk.vkCmdBlitImage(g_bcb, src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, g_img[idx], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r, VK_FILTER_LINEAR);
    if (use_v) {   // leave the virtual image in the layout a swapchain image is expected to be in
        VkImageMemoryBarrier back = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_READ_BIT, 0,
            VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, V.qf, V.qf, src, {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
        vk.vkCmdPipelineBarrier(g_bcb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1, &back);
        g_vlayout[vi] = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
    }
    VkImageMemoryBarrier done = {VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER, NULL, VK_ACCESS_TRANSFER_WRITE_BIT, VK_ACCESS_MEMORY_READ_BIT,
        VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, VK_IMAGE_LAYOUT_PRESENT_SRC_KHR, V.qf, V.qf, g_img[idx], {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1}};
    vk.vkCmdPipelineBarrier(g_bcb, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0, NULL, 1, &done);
    vk.vkEndCommandBuffer(g_bcb);
    VkSubmitInfo si = {VK_STRUCTURE_TYPE_SUBMIT_INFO, .waitSemaphoreCount = 1, .pWaitSemaphores = &g_bacq, .pWaitDstStageMask = (VkPipelineStageFlags[]){VK_PIPELINE_STAGE_TRANSFER_BIT},
                       .commandBufferCount = 1, .pCommandBuffers = &g_bcb, .signalSemaphoreCount = 1, .pSignalSemaphores = &g_bsig};
    VkResult sr = vk.vkQueueSubmit(V.q, 1, &si, g_bfence);
    pthread_mutex_unlock(&V.qmu);
    static unsigned n; unsigned k = ++n;
    if (getenv("DM_VK_LOG") && (k <= 8 || k % 100 == 0)) VLOG("blit submit %u src=%p virtual=%d crop=%d,%d %dx%d layout=%d -> %d",
        k, (void *)(uintptr_t)src, use_v, crop[0], crop[1], crop[2], crop[3], sl, sr);
}
static void dv_sync_swap(void) {
    uint64_t sw = vka_swap();
    if (!sw || (VkSwapchainKHR)(uintptr_t)sw == g_swap) return;
    g_swap = (VkSwapchainKHR)(uintptr_t)sw;
    g_fmt = (VkFormat)vka_swap_format();
    vka_swap_extent(&g_w, &g_h);
    g_nimg = vka_swap_images((uint64_t *)g_img, 8);
}
static void *dv_present_thread(void *arg) {
    (void)arg;
    for (;;) {
        usleep(16000);
        dv_sync_swap();
        if (!g_swap || !g_nimg) continue;
        dv_blit_init();
        uint32_t idx = 0;
        VkResult ar = vk.vkAcquireNextImageKHR(V.dev, g_swap, 0, g_bacq, VK_NULL_HANDLE, &idx);
        if (ar != VK_SUCCESS) continue;   // no image released yet; try again next frame
        g_last_idx = idx;
        dv_present_blit(idx);   // blit the game's EFB into this swapchain image
        VkPresentInfoKHR pi = {VK_STRUCTURE_TYPE_PRESENT_INFO_KHR, .swapchainCount = 1, .pSwapchains = &g_swap, .pImageIndices = &idx,
                               .waitSemaphoreCount = 1, .pWaitSemaphores = &g_bsig};
        pthread_mutex_lock(&V.qmu);
        VkResult pr = vk.vkQueuePresentKHR(V.q, &pi);
        pthread_mutex_unlock(&V.qmu);
        static int n; if ((n++ % 100) == 0) VLOG("host present idx %u -> %d", idx, pr);
        if (pr == VK_SUCCESS) dm_guest_frame_tick();
        if (pr != VK_SUCCESS) dv_sync_swap();
    }
    return NULL;
}
static void dv_vfree(void) {
    atomic_store(&g_vpresent, -1);
    for (int i = 0; i < g_nvimg; i++) {
        if (g_vimg[i]) vk.vkDestroyImage(V.dev, g_vimg[i], NULL);
        if (g_vmem[i]) vk.vkFreeMemory(V.dev, g_vmem[i], NULL);
        g_vimg[i] = VK_NULL_HANDLE; g_vmem[i] = VK_NULL_HANDLE;
    }
    g_nvimg = 0;
}
VK(vkCreateSwapchainKHR, VkResult, VkDevice d, const VkSwapchainCreateInfoKHR *ci, const VkAllocationCallbacks *a, VkSwapchainKHR *out) {
    (void)d; (void)a;
    if (getenv("DM_VK_LOG")) VLOG("CreateSwapchain %ux%u format=%d minImages=%u usage=%#x preTransform=%#x presentMode=%d",
        ci->imageExtent.width, ci->imageExtent.height, ci->imageFormat, ci->minImageCount, ci->imageUsage, ci->preTransform, ci->presentMode);
    for (int i = 0; i < 300 && !vka_swap(); i++) usleep(10000);   // the present thread creates it after taking the window
    uint64_t sw = vka_swap();
    if (!sw) { DVRED("direct vk: the replay has no swapchain to share"); return VK_ERROR_SURFACE_LOST_KHR; }
    g_swap = (VkSwapchainKHR)(uintptr_t)sw;
    g_fmt = (VkFormat)vka_swap_format();
    vka_swap_extent(&g_w, &g_h);
    g_nimg = vka_swap_images((uint64_t *)g_img, 8);
    vka_present_direct(1);   // the replay stops presenting its own frames; this front end drives the shared swapchain

    // Give the guest virtual images of its own, at the extent/format it asked for, as hle_vk.m:1469-1480 does. The
    // replay's 1080x2400 phone swapchain is only the host blit's destination.
    dv_vfree();
    uint32_t nv = ci->minImageCount ? ci->minImageCount : 1; if (nv > VMAX) nv = VMAX;
    for (uint32_t i = 0; i < nv; i++) {
        VkImageCreateInfo ii = {VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO, .imageType = VK_IMAGE_TYPE_2D, .format = ci->imageFormat,
            .extent = {ci->imageExtent.width, ci->imageExtent.height, 1}, .mipLevels = 1, .arrayLayers = 1, .samples = VK_SAMPLE_COUNT_1_BIT,
            .tiling = VK_IMAGE_TILING_OPTIMAL, .usage = ci->imageUsage | VK_IMAGE_USAGE_TRANSFER_SRC_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT,
            .sharingMode = VK_SHARING_MODE_EXCLUSIVE, .initialLayout = VK_IMAGE_LAYOUT_UNDEFINED};
        VkResult r = vk.vkCreateImage(V.dev, &ii, NULL, &g_vimg[i]);
        if (r) { VRED("direct vk: virtual swapchain image %u (%ux%u format %d usage %#x): %d", i, ci->imageExtent.width, ci->imageExtent.height, ci->imageFormat, ii.usage, r);
                 dv_vfree(); return r; }
        VkMemoryRequirements mr = {0}; vk.vkGetImageMemoryRequirements(V.dev, g_vimg[i], &mr);
        uint32_t mt = vka_mem_type(mr.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0);
        if (mt == UINT32_MAX) mt = vka_mem_type(mr.memoryTypeBits, 0, 0);
        if (mt == UINT32_MAX) { VRED("direct vk: no memory type for virtual swapchain image %u", i); dv_vfree(); return VK_ERROR_OUT_OF_DEVICE_MEMORY; }
        VkMemoryAllocateInfo ai = {VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO, .allocationSize = mr.size, .memoryTypeIndex = mt};
        r = vk.vkAllocateMemory(V.dev, &ai, NULL, &g_vmem[i]);
        if (!r) r = vk.vkBindImageMemory(V.dev, g_vimg[i], g_vmem[i], 0);
        if (r) { VRED("direct vk: virtual swapchain image %u memory: %d", i, r); dv_vfree(); return r; }
        g_vlayout[i] = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        g_nvimg++;
    }
    g_vw = ci->imageExtent.width; g_vh = ci->imageExtent.height; g_vfmt = ci->imageFormat;
    g_last_idx = 0;

    static pthread_t g_pth; static int g_pth_on;
    if (!g_pth_on) { g_pth_on = 1; pthread_create(&g_pth, NULL, dv_present_thread, NULL); }
    DVLOG("replay swapchain %ux%u format %d, %u images; guest has %d virtual images %ux%u format %d", g_w, g_h, g_fmt, g_nimg, g_nvimg, g_vw, g_vh, g_vfmt);
    *out = g_swap; return VK_SUCCESS;
}
VK(vkDestroySwapchainKHR, void, VkDevice d, VkSwapchainKHR s, const VkAllocationCallbacks *a) {
    (void)d; (void)s; (void)a; dv_vfree();   // the replay swapchain belongs to vka_present.c, keep it
}
VK(vkGetSwapchainImagesKHR, VkResult, VkDevice d, VkSwapchainKHR s, uint32_t *n, VkImage *img) {
    (void)d; (void)s;
    if (!img) { *n = g_nvimg; return VK_SUCCESS; }
    uint32_t k = *n < (uint32_t)g_nvimg ? *n : (uint32_t)g_nvimg;
    for (uint32_t i = 0; i < k; i++) img[i] = g_vimg[i];
    *n = k; return k < (uint32_t)g_nvimg ? VK_INCOMPLETE : VK_SUCCESS;
}
VK(vkAcquireNextImageKHR, VkResult, VkDevice d, VkSwapchainKHR s, uint64_t timeout, VkSemaphore sem, VkFence f, uint32_t *out) {
    (void)d; (void)s; (void)timeout;
    *out = g_last_idx++ % (g_nvimg ? (uint32_t)g_nvimg : 1);   // non-blocking: a real acquire deadlocks once the game stops presenting
    // The game waits on these in its submits. Signal them here, as a real acquire would.
    if (sem) {
        NEED_R(vkSignalSemaphore);
        VkSemaphoreSignalInfo info = {VK_STRUCTURE_TYPE_SEMAPHORE_SIGNAL_INFO, NULL, sem, 0};
        VkResult r = p_vkSignalSemaphore(V.dev, &info);
        if (r) return r;
    }
    if (f) {
        VkSubmitInfo empty = {VK_STRUCTURE_TYPE_SUBMIT_INFO};
        VkResult r = vk.vkQueueSubmit(V.q, 1, &empty, f);
        if (r) return r;
    }
    return VK_SUCCESS;
}
VK(vkQueuePresentKHR, VkResult, VkQueue q, const VkPresentInfoKHR *pi) {
    (void)q;
    static int told;   // loud: the guest has never reached this hook in the bring-up runs
    if (!told++) LOG("[vk] GUEST QueuePresentKHR reached: swaps %u index %u", pi->swapchainCount, pi->swapchainCount ? pi->pImageIndices[0] : 999);
    // Do not present the replay's phone swapchain from the guest: the host present thread owns it. Hand the virtual
    // image index to that thread instead; it blits the image (with the vi crop) into the phone swapchain.
    if (pi->swapchainCount && pi->pImageIndices[0] < (uint32_t)g_nvimg)
        atomic_store(&g_vpresent, (int)pi->pImageIndices[0]);
    if (pi->pResults) for (uint32_t i = 0; i < pi->swapchainCount; i++) pi->pResults[i] = VK_SUCCESS;
    return VK_SUCCESS;
}

// Everything else the console driver exposes is left to the named unimplemented stubs for now; the list grows as
// runs on the phone show which of these Hagi actually reaches (dm/games/010099C022B96000/README.md).
