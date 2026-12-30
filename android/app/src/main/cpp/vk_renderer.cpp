// PenguinDS - Backend Vulkan con carga dinamica de libvulkan.so, copia directa buffer->imagen y preTransform.
#include "vk_renderer.h"

#include <android/log.h>
#include <android/native_window.h>
#include <dlfcn.h>

#define VK_NO_PROTOTYPES
#define VK_USE_PLATFORM_ANDROID_KHR
#include <vulkan/vulkan.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>
#include <memory>

#include "penguinds/Emulator.h"

#define VK_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "PenguinDS-vk", __VA_ARGS__)
#define VK_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS-vk", __VA_ARGS__)

namespace {

constexpr uint32_t kDsW = static_cast<uint32_t>(penguinds::kScreenW);
constexpr uint32_t kDsH = static_cast<uint32_t>(penguinds::kScreenH);
constexpr uint32_t kAtlasH = kDsH * 2u; // 256 x 384
constexpr VkDeviceSize kUploadBytes = static_cast<VkDeviceSize>(kDsW) * kAtlasH * 4u;
constexpr int kFramesInFlight = 2;
constexpr uint32_t kMaxVerts = 18u; // hasta 3 pantallas x 6 vertices (modo hibrido)

constexpr uint32_t kDsScreenVertSpv[] =
#include "shaders/ds_screen_vert_spv.h"
;
constexpr uint32_t kDsScreenFragSpv[] =
#include "shaders/ds_screen_frag_spv.h"
;

struct ScreenVertex {
    float x, y;
    float u, v;
};

struct VertPush {
    uint32_t preTransform; // 0=id, 1=90, 2=180, 3=270
};

bool IsProblematicAndroidSurfaceFormat(VkFormat format) noexcept {
    // Some Android gralloc stacks (e.g. Adreno 650-class) advertise A8B8G8R8 formats
    // but fail allocation later with "No map for format 0x38".
    return format == VK_FORMAT_A8B8G8R8_UNORM_PACK32 ||
           format == VK_FORMAT_A8B8G8R8_SRGB_PACK32;
}

bool IsPreferredAndroidSurfaceFormat(VkFormat format) noexcept {
    switch (format) {
        case VK_FORMAT_R8G8B8A8_UNORM:
        case VK_FORMAT_B8G8R8A8_UNORM:
        case VK_FORMAT_R8G8B8A8_SRGB:
        case VK_FORMAT_B8G8R8A8_SRGB:
        case VK_FORMAT_R5G6B5_UNORM_PACK16:
        case VK_FORMAT_A1R5G5B5_UNORM_PACK16:
        case VK_FORMAT_R5G5B5A1_UNORM_PACK16:
            return true;
        default:
            return false;
    }
}

std::vector<VkSurfaceFormatKHR> RankSurfaceFormats(const std::vector<VkSurfaceFormatKHR>& formats) {
    constexpr std::array<VkFormat, 7> kPreferred = {
        VK_FORMAT_R8G8B8A8_UNORM,
        VK_FORMAT_B8G8R8A8_UNORM,
        VK_FORMAT_R8G8B8A8_SRGB,
        VK_FORMAT_B8G8R8A8_SRGB,
        VK_FORMAT_R5G6B5_UNORM_PACK16,
        VK_FORMAT_A1R5G5B5_UNORM_PACK16,
        VK_FORMAT_R5G5B5A1_UNORM_PACK16,
    };
    if (formats.size() == 1 && formats.front().format == VK_FORMAT_UNDEFINED) {
        // Never feed VK_FORMAT_UNDEFINED into vkCreateSwapchainKHR.
        std::vector<VkSurfaceFormatKHR> ranked;
        ranked.reserve(kPreferred.size());
        for (VkFormat fmt : kPreferred) {
            ranked.push_back({fmt, formats.front().colorSpace});
        }
        return ranked;
    }

    std::vector<VkSurfaceFormatKHR> filtered;
    filtered.reserve(formats.size());
    for (const auto& f : formats) {
        if (!IsProblematicAndroidSurfaceFormat(f.format)) filtered.push_back(f);
    }
    const auto& src = filtered.empty() ? formats : filtered;
    std::vector<VkSurfaceFormatKHR> ranked;
    ranked.reserve(src.size());
    std::vector<bool> used(src.size(), false);
    auto take = [&](auto&& pred) {
        for (size_t i = 0; i < src.size(); ++i) {
            if (!used[i] && pred(src[i])) {
                ranked.push_back(src[i]);
                used[i] = true;
            }
        }
    };
    // Prefer UNORM + sRGB nonlinear first so DS colors match GLES identically across devices.
    for (VkFormat fmt : kPreferred) {
        take([fmt](const VkSurfaceFormatKHR& f) {
            return f.format == fmt && f.colorSpace == VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
        });
    }
    take([](const VkSurfaceFormatKHR& f) { return IsPreferredAndroidSurfaceFormat(f.format); });
    take([](const VkSurfaceFormatKHR&) { return true; });
    return ranked;
}

VkPresentModeKHR ChoosePresentMode(const std::vector<VkPresentModeKHR>& modes) noexcept {
    constexpr std::array<VkPresentModeKHR, 3> kPreferred = {
        VK_PRESENT_MODE_MAILBOX_KHR,
        VK_PRESENT_MODE_FIFO_RELAXED_KHR,
        VK_PRESENT_MODE_FIFO_KHR,
    };
    for (VkPresentModeKHR pref : kPreferred) {
        for (VkPresentModeKHR m : modes) {
            if (m == pref) return m;
        }
    }
    return VK_PRESENT_MODE_FIFO_KHR;
}

// Tabla minima de punteros de funcion Vulkan cargados dinamicamente.
struct VkFns {
    void* lib = nullptr;
    PFN_vkGetInstanceProcAddr getInstanceProcAddr = nullptr;
    PFN_vkGetDeviceProcAddr getDeviceProcAddr = nullptr;
    PFN_vkCreateInstance createInstance = nullptr;
    PFN_vkEnumerateInstanceExtensionProperties enumInstExt = nullptr;

    // Instance
    PFN_vkDestroyInstance destroyInstance = nullptr;
    PFN_vkEnumeratePhysicalDevices enumPhys = nullptr;
    PFN_vkGetPhysicalDeviceProperties getPhysProps = nullptr;
    PFN_vkGetPhysicalDeviceFormatProperties getFormatProps = nullptr;
    PFN_vkGetPhysicalDeviceQueueFamilyProperties getQueueProps = nullptr;
    PFN_vkGetPhysicalDeviceMemoryProperties getMemProps = nullptr;
    PFN_vkEnumerateDeviceExtensionProperties enumDevExt = nullptr;
    PFN_vkCreateDevice createDevice = nullptr;
    PFN_vkCreateAndroidSurfaceKHR createAndroidSurface = nullptr;
    PFN_vkDestroySurfaceKHR destroySurface = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceSupportKHR getSurfSupport = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceCapabilitiesKHR getSurfCaps = nullptr;
    PFN_vkGetPhysicalDeviceSurfaceFormatsKHR getSurfFormats = nullptr;
    PFN_vkGetPhysicalDeviceSurfacePresentModesKHR getSurfModes = nullptr;

    // Device
    PFN_vkDestroyDevice destroyDevice = nullptr;
    PFN_vkGetDeviceQueue getDeviceQueue = nullptr;
    PFN_vkDeviceWaitIdle deviceWaitIdle = nullptr;
    PFN_vkCreateSwapchainKHR createSwapchain = nullptr;
    PFN_vkDestroySwapchainKHR destroySwapchain = nullptr;
    PFN_vkGetSwapchainImagesKHR getSwapchainImages = nullptr;
    PFN_vkAcquireNextImageKHR acquireNextImage = nullptr;
    PFN_vkQueuePresentKHR queuePresent = nullptr;
    PFN_vkCreateImageView createImageView = nullptr;
    PFN_vkDestroyImageView destroyImageView = nullptr;
    PFN_vkCreateImage createImage = nullptr;
    PFN_vkDestroyImage destroyImage = nullptr;
    PFN_vkGetImageMemoryRequirements getImageMemReq = nullptr;
    PFN_vkCreateBuffer createBuffer = nullptr;
    PFN_vkDestroyBuffer destroyBuffer = nullptr;
    PFN_vkGetBufferMemoryRequirements getBufMemReq = nullptr;
    PFN_vkAllocateMemory allocMem = nullptr;
    PFN_vkFreeMemory freeMem = nullptr;
    PFN_vkBindBufferMemory bindBufMem = nullptr;
    PFN_vkBindImageMemory bindImgMem = nullptr;
    PFN_vkMapMemory mapMem = nullptr;
    PFN_vkUnmapMemory unmapMem = nullptr;
    PFN_vkFlushMappedMemoryRanges flushMem = nullptr;
    PFN_vkCreateSampler createSampler = nullptr;
    PFN_vkDestroySampler destroySampler = nullptr;
    PFN_vkCreateShaderModule createShader = nullptr;
    PFN_vkDestroyShaderModule destroyShader = nullptr;
    PFN_vkCreateDescriptorSetLayout createDescLayout = nullptr;
    PFN_vkDestroyDescriptorSetLayout destroyDescLayout = nullptr;
    PFN_vkCreateDescriptorPool createDescPool = nullptr;
    PFN_vkDestroyDescriptorPool destroyDescPool = nullptr;
    PFN_vkAllocateDescriptorSets allocDescSets = nullptr;
    PFN_vkUpdateDescriptorSets updateDescSets = nullptr;
    PFN_vkCreatePipelineLayout createPipeLayout = nullptr;
    PFN_vkDestroyPipelineLayout destroyPipeLayout = nullptr;
    PFN_vkCreateGraphicsPipelines createGfxPipes = nullptr;
    PFN_vkDestroyPipeline destroyPipe = nullptr;
    PFN_vkCreateRenderPass createRenderPass = nullptr;
    PFN_vkDestroyRenderPass destroyRenderPass = nullptr;
    PFN_vkCreateFramebuffer createFramebuffer = nullptr;
    PFN_vkDestroyFramebuffer destroyFramebuffer = nullptr;
    PFN_vkCreateCommandPool createCmdPool = nullptr;
    PFN_vkDestroyCommandPool destroyCmdPool = nullptr;
    PFN_vkAllocateCommandBuffers allocCmdBufs = nullptr;
    PFN_vkResetCommandBuffer resetCmdBuf = nullptr;
    PFN_vkBeginCommandBuffer beginCmdBuf = nullptr;
    PFN_vkEndCommandBuffer endCmdBuf = nullptr;
    PFN_vkCmdPipelineBarrier cmdBarrier = nullptr;
    PFN_vkCmdCopyBufferToImage cmdCopyBufToImg = nullptr;
    PFN_vkCmdBindPipeline cmdBindPipe = nullptr;
    PFN_vkCmdBindDescriptorSets cmdBindDesc = nullptr;
    PFN_vkCmdPushConstants cmdPush = nullptr;
    PFN_vkCmdBeginRenderPass cmdBeginRP = nullptr;
    PFN_vkCmdEndRenderPass cmdEndRP = nullptr;
    PFN_vkCmdSetViewport cmdSetViewport = nullptr;
    PFN_vkCmdSetScissor cmdSetScissor = nullptr;
    PFN_vkCmdBindVertexBuffers cmdBindVB = nullptr;
    PFN_vkCmdDraw cmdDraw = nullptr;
    PFN_vkCreateSemaphore createSema = nullptr;
    PFN_vkDestroySemaphore destroySema = nullptr;
    PFN_vkCreateFence createFence = nullptr;
    PFN_vkDestroyFence destroyFence = nullptr;
    PFN_vkWaitForFences waitFences = nullptr;
    PFN_vkResetFences resetFences = nullptr;
    PFN_vkQueueSubmit queueSubmit = nullptr;

    bool LoadGlobal() {
        if (lib) return getInstanceProcAddr != nullptr;
        lib = ::dlopen("libvulkan.so", RTLD_NOW | RTLD_LOCAL);
        if (!lib) return false;
        getInstanceProcAddr = reinterpret_cast<PFN_vkGetInstanceProcAddr>(
            ::dlsym(lib, "vkGetInstanceProcAddr"));
        if (!getInstanceProcAddr) {
            ::dlclose(lib);
            lib = nullptr;
            return false;
        }
        createInstance = reinterpret_cast<PFN_vkCreateInstance>(
            getInstanceProcAddr(nullptr, "vkCreateInstance"));
        enumInstExt = reinterpret_cast<PFN_vkEnumerateInstanceExtensionProperties>(
            getInstanceProcAddr(nullptr, "vkEnumerateInstanceExtensionProperties"));
        return createInstance != nullptr && enumInstExt != nullptr;
    }

    template <typename T>
    bool LoadInst(VkInstance inst, T& out, const char* name) {
        out = reinterpret_cast<T>(getInstanceProcAddr(inst, name));
        return out != nullptr;
    }

    template <typename T>
    bool LoadDev(VkDevice dev, T& out, const char* name) {
        out = reinterpret_cast<T>(getDeviceProcAddr(dev, name));
        return out != nullptr;
    }

    bool LoadInstanceFns(VkInstance inst) {
        return LoadInst(inst, destroyInstance, "vkDestroyInstance") &&
               LoadInst(inst, enumPhys, "vkEnumeratePhysicalDevices") &&
               LoadInst(inst, getPhysProps, "vkGetPhysicalDeviceProperties") &&
               LoadInst(inst, getFormatProps, "vkGetPhysicalDeviceFormatProperties") &&
               LoadInst(inst, getQueueProps, "vkGetPhysicalDeviceQueueFamilyProperties") &&
               LoadInst(inst, getMemProps, "vkGetPhysicalDeviceMemoryProperties") &&
               LoadInst(inst, enumDevExt, "vkEnumerateDeviceExtensionProperties") &&
               LoadInst(inst, createDevice, "vkCreateDevice") &&
               LoadInst(inst, createAndroidSurface, "vkCreateAndroidSurfaceKHR") &&
               LoadInst(inst, destroySurface, "vkDestroySurfaceKHR") &&
               LoadInst(inst, getSurfSupport, "vkGetPhysicalDeviceSurfaceSupportKHR") &&
               LoadInst(inst, getSurfCaps, "vkGetPhysicalDeviceSurfaceCapabilitiesKHR") &&
               LoadInst(inst, getSurfFormats, "vkGetPhysicalDeviceSurfaceFormatsKHR") &&
               LoadInst(inst, getSurfModes, "vkGetPhysicalDeviceSurfacePresentModesKHR") &&
               LoadInst(inst, getDeviceProcAddr, "vkGetDeviceProcAddr");
    }

    bool LoadDeviceFns(VkDevice dev) {
        return LoadDev(dev, destroyDevice, "vkDestroyDevice") &&
               LoadDev(dev, getDeviceQueue, "vkGetDeviceQueue") &&
               LoadDev(dev, deviceWaitIdle, "vkDeviceWaitIdle") &&
               LoadDev(dev, createSwapchain, "vkCreateSwapchainKHR") &&
               LoadDev(dev, destroySwapchain, "vkDestroySwapchainKHR") &&
               LoadDev(dev, getSwapchainImages, "vkGetSwapchainImagesKHR") &&
               LoadDev(dev, acquireNextImage, "vkAcquireNextImageKHR") &&
               LoadDev(dev, queuePresent, "vkQueuePresentKHR") &&
               LoadDev(dev, createImageView, "vkCreateImageView") &&
               LoadDev(dev, destroyImageView, "vkDestroyImageView") &&
               LoadDev(dev, createImage, "vkCreateImage") &&
               LoadDev(dev, destroyImage, "vkDestroyImage") &&
               LoadDev(dev, getImageMemReq, "vkGetImageMemoryRequirements") &&
               LoadDev(dev, createBuffer, "vkCreateBuffer") &&
               LoadDev(dev, destroyBuffer, "vkDestroyBuffer") &&
               LoadDev(dev, getBufMemReq, "vkGetBufferMemoryRequirements") &&
               LoadDev(dev, allocMem, "vkAllocateMemory") &&
               LoadDev(dev, freeMem, "vkFreeMemory") &&
               LoadDev(dev, bindBufMem, "vkBindBufferMemory") &&
               LoadDev(dev, bindImgMem, "vkBindImageMemory") &&
               LoadDev(dev, mapMem, "vkMapMemory") &&
               LoadDev(dev, unmapMem, "vkUnmapMemory") &&
               LoadDev(dev, flushMem, "vkFlushMappedMemoryRanges") &&
               LoadDev(dev, createSampler, "vkCreateSampler") &&
               LoadDev(dev, destroySampler, "vkDestroySampler") &&
               LoadDev(dev, createShader, "vkCreateShaderModule") &&
               LoadDev(dev, destroyShader, "vkDestroyShaderModule") &&
               LoadDev(dev, createDescLayout, "vkCreateDescriptorSetLayout") &&
               LoadDev(dev, destroyDescLayout, "vkDestroyDescriptorSetLayout") &&
               LoadDev(dev, createDescPool, "vkCreateDescriptorPool") &&
               LoadDev(dev, destroyDescPool, "vkDestroyDescriptorPool") &&
               LoadDev(dev, allocDescSets, "vkAllocateDescriptorSets") &&
               LoadDev(dev, updateDescSets, "vkUpdateDescriptorSets") &&
               LoadDev(dev, createPipeLayout, "vkCreatePipelineLayout") &&
               LoadDev(dev, destroyPipeLayout, "vkDestroyPipelineLayout") &&
               LoadDev(dev, createGfxPipes, "vkCreateGraphicsPipelines") &&
               LoadDev(dev, destroyPipe, "vkDestroyPipeline") &&
               LoadDev(dev, createRenderPass, "vkCreateRenderPass") &&
               LoadDev(dev, destroyRenderPass, "vkDestroyRenderPass") &&
               LoadDev(dev, createFramebuffer, "vkCreateFramebuffer") &&
               LoadDev(dev, destroyFramebuffer, "vkDestroyFramebuffer") &&
               LoadDev(dev, createCmdPool, "vkCreateCommandPool") &&
               LoadDev(dev, destroyCmdPool, "vkDestroyCommandPool") &&
               LoadDev(dev, allocCmdBufs, "vkAllocateCommandBuffers") &&
               LoadDev(dev, resetCmdBuf, "vkResetCommandBuffer") &&
               LoadDev(dev, beginCmdBuf, "vkBeginCommandBuffer") &&
               LoadDev(dev, endCmdBuf, "vkEndCommandBuffer") &&
               LoadDev(dev, cmdBarrier, "vkCmdPipelineBarrier") &&
               LoadDev(dev, cmdCopyBufToImg, "vkCmdCopyBufferToImage") &&
               LoadDev(dev, cmdBindPipe, "vkCmdBindPipeline") &&
               LoadDev(dev, cmdBindDesc, "vkCmdBindDescriptorSets") &&
               LoadDev(dev, cmdPush, "vkCmdPushConstants") &&
               LoadDev(dev, cmdBeginRP, "vkCmdBeginRenderPass") &&
               LoadDev(dev, cmdEndRP, "vkCmdEndRenderPass") &&
               LoadDev(dev, cmdSetViewport, "vkCmdSetViewport") &&
               LoadDev(dev, cmdSetScissor, "vkCmdSetScissor") &&
               LoadDev(dev, cmdBindVB, "vkCmdBindVertexBuffers") &&
               LoadDev(dev, cmdDraw, "vkCmdDraw") &&
               LoadDev(dev, createSema, "vkCreateSemaphore") &&
               LoadDev(dev, destroySema, "vkDestroySemaphore") &&
               LoadDev(dev, createFence, "vkCreateFence") &&
               LoadDev(dev, destroyFence, "vkDestroyFence") &&
               LoadDev(dev, waitFences, "vkWaitForFences") &&
               LoadDev(dev, resetFences, "vkResetFences") &&
               LoadDev(dev, queueSubmit, "vkQueueSubmit");
    }
};

uint32_t FindMemoryType(const VkPhysicalDeviceMemoryProperties& props, uint32_t typeBits, VkMemoryPropertyFlags req) {
    for (uint32_t i = 0; i < props.memoryTypeCount; ++i) {
        if ((typeBits & (1u << i)) && (props.memoryTypes[i].propertyFlags & req) == req) {
            return i;
        }
    }
    return UINT32_MAX;
}

uint32_t TransformToCode(VkSurfaceTransformFlagBitsKHR t) noexcept {
    switch (t) {
        case VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR: return 1u;
        case VK_SURFACE_TRANSFORM_ROTATE_180_BIT_KHR: return 2u;
        case VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR: return 3u;
        default: return 0u;
    }
}

void BuildQuads(const std::array<float, 8>& r, ScreenVertex outVerts[kMaxVerts], uint32_t& outCount) noexcept {
    constexpr float kTopV0 = 0.5f / 384.0f;
    constexpr float kTopV1 = 191.5f / 384.0f;
    constexpr float kBotV0 = 192.5f / 384.0f;
    constexpr float kBotV1 = 383.5f / 384.0f;
    auto writeQuad = [&](int base, float l, float t, float ri, float b, float v0, float v1) {
        // Vulkan NDC: Y va hacia abajo (-1 arriba, +1 abajo), alineado directo con UV.
        const float x0 = l * 2.0f - 1.0f;
        const float x1 = ri * 2.0f - 1.0f;
        const float y0 = t * 2.0f - 1.0f;
        const float y1 = b * 2.0f - 1.0f;
        outVerts[base + 0] = {x0, y0, 0.0f, v0};
        outVerts[base + 1] = {x1, y0, 1.0f, v0};
        outVerts[base + 2] = {x0, y1, 0.0f, v1};
        outVerts[base + 3] = {x1, y0, 1.0f, v0};
        outVerts[base + 4] = {x1, y1, 1.0f, v1};
        outVerts[base + 5] = {x0, y1, 0.0f, v1};
    };
    writeQuad(0, r[0], r[1], r[2], r[3], kTopV0, kTopV1);
    writeQuad(6, r[4], r[5], r[6], r[7], kBotV0, kBotV1);
    std::fill(outVerts + 12, outVerts + kMaxVerts, ScreenVertex{0.0f, 0.0f, 0.0f, 0.0f});
    outCount = 12u;
}

void BuildTransformQuads(const std::array<float, 22>& packed, int count, int baseW, int baseH,
                         ScreenVertex outVerts[kMaxVerts], uint32_t& outCount) noexcept {
    constexpr float kTopV0 = 0.5f / 384.0f;
    constexpr float kTopV1 = 191.5f / 384.0f;
    constexpr float kBotV0 = 192.5f / 384.0f;
    constexpr float kBotV1 = 383.5f / 384.0f;
    if (baseW <= 0 || baseH <= 0 || count <= 0) {
        std::fill(outVerts, outVerts + kMaxVerts, ScreenVertex{0.0f, 0.0f, 0.0f, 0.0f});
        outCount = 0u;
        return;
    }
    const int safeCount = std::min(count, 3);
    constexpr float sourceX[6] = {0.0f, 0.0f, 256.0f, 0.0f, 256.0f, 256.0f};
    constexpr float sourceY[6] = {0.0f, 192.0f, 192.0f, 0.0f, 192.0f, 0.0f};
    for (int s = 0; s < safeCount; ++s) {
        const int base = 1 + s * 7;
        const int kind = static_cast<int>(packed[base]);
        const float* m = packed.data() + base + 1;
        const float v0 = (kind == 0) ? kTopV0 : kBotV0;
        const float v1 = (kind == 0) ? kTopV1 : kBotV1;
        for (int vi = 0; vi < 6; ++vi) {
            const float sx = sourceX[vi];
            const float sy = sourceY[vi];
            const float x = sx * m[0] + sy * m[2] + m[4];
            const float y = sx * m[1] + sy * m[3] + m[5];
            const float u = sx / 256.0f;
            const float v = v0 + (sy / 192.0f) * (v1 - v0);
            // Vulkan NDC: Y va hacia abajo (-1 arriba, +1 abajo).
            outVerts[s * 6 + vi] = {
                (x / static_cast<float>(baseW)) * 2.0f - 1.0f,
                (y / static_cast<float>(baseH)) * 2.0f - 1.0f,
                u,
                v,
            };
        }
    }
    for (uint32_t i = static_cast<uint32_t>(safeCount * 6); i < kMaxVerts; ++i) {
        outVerts[i] = {0.0f, 0.0f, 0.0f, 0.0f};
    }
    outCount = static_cast<uint32_t>(safeCount * 6);
}

} // namespace

struct VkRenderer::Impl {
    VkFns fn{};
    VkInstance instance = VK_NULL_HANDLE;
    VkPhysicalDevice phys = VK_NULL_HANDLE;
    VkPhysicalDeviceMemoryProperties memProps{};
    VkDevice device = VK_NULL_HANDLE;
    VkQueue queue = VK_NULL_HANDLE;
    uint32_t queueFamily = 0;
    std::string deviceName;

    VkSurfaceKHR surface = VK_NULL_HANDLE;
    VkSwapchainKHR swapchain = VK_NULL_HANDLE;
    VkFormat swapFormat = VK_FORMAT_B8G8R8A8_UNORM;
    VkPresentModeKHR presentMode = VK_PRESENT_MODE_FIFO_KHR;
    uint32_t driverVersion = 0;
    uint32_t apiVersion = 0;
    VkExtent2D swapExtent{};
    VkSurfaceTransformFlagBitsKHR preTransform = VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;
    std::vector<VkImage> swapImages;
    std::vector<VkImageView> swapViews;
    std::vector<VkFramebuffer> framebuffers;
    VkRenderPass renderPass = VK_NULL_HANDLE;

    VkCommandPool cmdPool = VK_NULL_HANDLE;
    VkCommandBuffer cmdBuf[kFramesInFlight]{};
    VkSemaphore imgAvailSema[kFramesInFlight]{};
    std::vector<VkSemaphore> renderDoneSema; // indexado por imgIdx (swapImages.size())
    VkFence inFlightFence[kFramesInFlight]{};
    int frameIdx = 0;
    int lastUploadedSlot = -1;

    // Staging buffer (host visible, preferiblemente coherent) + vertex buffer por frame en vuelo
    VkBuffer uploadBuf[kFramesInFlight]{};
    VkDeviceMemory uploadMem[kFramesInFlight]{};
    void* uploadMapped[kFramesInFlight]{};
    bool uploadCoherent[kFramesInFlight]{};
    VkBuffer vbBuf[kFramesInFlight]{};
    VkDeviceMemory vbMem[kFramesInFlight]{};
    void* vbMapped[kFramesInFlight]{};
    bool vbCoherent[kFramesInFlight]{};
    uint32_t vbVertCount[kFramesInFlight]{};
    bool vbDirty[kFramesInFlight] = {true, true};

    // Double-buffered BGRA8-in-RGBA8_UNORM textures uploaded via vkCmdCopyBufferToImage
    // (no compute shader, no STORAGE_IMAGE_BIT, zero cross-frame hazard).
    VkImage atlasImg[kFramesInFlight]{};
    VkDeviceMemory atlasMem[kFramesInFlight]{};
    VkImageView atlasView[kFramesInFlight]{};
    bool atlasInitialized[kFramesInFlight]{};
    VkSampler samplerLinear = VK_NULL_HANDLE;
    VkSampler samplerNearest = VK_NULL_HANDLE;

    // Pipelines & descriptors
    VkDescriptorPool descPool = VK_NULL_HANDLE;
    VkDescriptorSetLayout gfxDescLayout = VK_NULL_HANDLE;
    VkPipelineLayout gfxPipeLayout = VK_NULL_HANDLE;
    VkPipeline gfxPipe = VK_NULL_HANDLE;
    VkDescriptorSet gfxDescSetLinear[kFramesInFlight]{};
    VkDescriptorSet gfxDescSetNearest[kFramesInFlight]{};

    bool CreateShaderModule(const uint32_t* words, size_t byteSize, VkShaderModule& out) {
        VkShaderModuleCreateInfo ci{};
        ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
        ci.codeSize = byteSize;
        ci.pCode = words;
        return fn.createShader(device, &ci, nullptr, &out) == VK_SUCCESS;
    }

    bool CreateBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props,
                      VkBuffer& outBuf, VkDeviceMemory& outMem, void** outMap, bool* outCoherent = nullptr) {
        VkBufferCreateInfo bci{};
        bci.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
        bci.size = size;
        bci.usage = usage;
        bci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
        if (fn.createBuffer(device, &bci, nullptr, &outBuf) != VK_SUCCESS) return false;
        VkMemoryRequirements req{};
        fn.getBufMemReq(device, outBuf, &req);
        uint32_t memIdx = FindMemoryType(memProps, req.memoryTypeBits, props);
        bool coherent = (props & VK_MEMORY_PROPERTY_HOST_COHERENT_BIT) != 0;
        if (memIdx == UINT32_MAX && coherent) {
            memIdx = FindMemoryType(memProps, req.memoryTypeBits, props & ~VK_MEMORY_PROPERTY_HOST_COHERENT_BIT);
            coherent = false;
        }
        if (memIdx == UINT32_MAX) return false;
        VkMemoryAllocateInfo mai{};
        mai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
        mai.allocationSize = req.size;
        mai.memoryTypeIndex = memIdx;
        if (fn.allocMem(device, &mai, nullptr, &outMem) != VK_SUCCESS) return false;
        if (fn.bindBufMem(device, outBuf, outMem, 0) != VK_SUCCESS) return false;
        if (outMap) {
            if (fn.mapMem(device, outMem, 0, size, 0, outMap) != VK_SUCCESS) return false;
        }
        if (outCoherent) *outCoherent = coherent;
        return true;
    }

    void FlushMappedIfNeeded(VkDeviceMemory mem, VkDeviceSize /*size*/, bool coherent) {
        if (coherent || mem == VK_NULL_HANDLE) return;
        VkMappedMemoryRange range{VK_STRUCTURE_TYPE_MAPPED_MEMORY_RANGE};
        range.memory = mem;
        range.offset = 0;
        range.size = VK_WHOLE_SIZE;
        fn.flushMem(device, 1, &range);
    }

    void DestroySwapchain() {
        for (auto s : renderDoneSema) if (s) fn.destroySema(device, s, nullptr);
        renderDoneSema.clear();
        for (auto fb : framebuffers) if (fb) fn.destroyFramebuffer(device, fb, nullptr);
        framebuffers.clear();
        for (auto v : swapViews) if (v) fn.destroyImageView(device, v, nullptr);
        swapViews.clear();
        swapImages.clear();
        if (gfxPipe) { fn.destroyPipe(device, gfxPipe, nullptr); gfxPipe = VK_NULL_HANDLE; }
        if (renderPass) { fn.destroyRenderPass(device, renderPass, nullptr); renderPass = VK_NULL_HANDLE; }
        if (swapchain) { fn.destroySwapchain(device, swapchain, nullptr); swapchain = VK_NULL_HANDLE; }
    }

    void DestroyAll() {
        if (device) fn.deviceWaitIdle(device);
        DestroySwapchain();
        if (gfxPipeLayout) { fn.destroyPipeLayout(device, gfxPipeLayout, nullptr); gfxPipeLayout = VK_NULL_HANDLE; }
        if (gfxDescLayout) { fn.destroyDescLayout(device, gfxDescLayout, nullptr); gfxDescLayout = VK_NULL_HANDLE; }
        if (descPool) { fn.destroyDescPool(device, descPool, nullptr); descPool = VK_NULL_HANDLE; }
        if (samplerLinear) { fn.destroySampler(device, samplerLinear, nullptr); samplerLinear = VK_NULL_HANDLE; }
        if (samplerNearest) { fn.destroySampler(device, samplerNearest, nullptr); samplerNearest = VK_NULL_HANDLE; }
        for (int i = 0; i < kFramesInFlight; ++i) {
            if (atlasView[i]) { fn.destroyImageView(device, atlasView[i], nullptr); atlasView[i] = VK_NULL_HANDLE; }
            if (atlasImg[i]) { fn.destroyImage(device, atlasImg[i], nullptr); atlasImg[i] = VK_NULL_HANDLE; }
            if (atlasMem[i]) { fn.freeMem(device, atlasMem[i], nullptr); atlasMem[i] = VK_NULL_HANDLE; }
            atlasInitialized[i] = false;
        }
        lastUploadedSlot = -1;
        for (int i = 0; i < kFramesInFlight; ++i) {
            if (vbBuf[i]) { fn.destroyBuffer(device, vbBuf[i], nullptr); vbBuf[i] = VK_NULL_HANDLE; }
            if (vbMem[i]) {
                if (vbMapped[i]) fn.unmapMem(device, vbMem[i]);
                fn.freeMem(device, vbMem[i], nullptr);
                vbMem[i] = VK_NULL_HANDLE;
                vbMapped[i] = nullptr;
            }
            if (uploadBuf[i]) { fn.destroyBuffer(device, uploadBuf[i], nullptr); uploadBuf[i] = VK_NULL_HANDLE; }
            if (uploadMem[i]) {
                if (uploadMapped[i]) fn.unmapMem(device, uploadMem[i]);
                fn.freeMem(device, uploadMem[i], nullptr);
                uploadMem[i] = VK_NULL_HANDLE;
                uploadMapped[i] = nullptr;
            }
            if (imgAvailSema[i]) { fn.destroySema(device, imgAvailSema[i], nullptr); imgAvailSema[i] = VK_NULL_HANDLE; }
            if (inFlightFence[i]) { fn.destroyFence(device, inFlightFence[i], nullptr); inFlightFence[i] = VK_NULL_HANDLE; }
        }
        if (cmdPool) { fn.destroyCmdPool(device, cmdPool, nullptr); cmdPool = VK_NULL_HANDLE; }
        if (device) { fn.destroyDevice(device, nullptr); device = VK_NULL_HANDLE; }
        if (surface) { fn.destroySurface(instance, surface, nullptr); surface = VK_NULL_HANDLE; }
        if (instance) { fn.destroyInstance(instance, nullptr); instance = VK_NULL_HANDLE; }
    }

    bool InitDeviceAndSurface(ANativeWindow* window) {
        if (!fn.LoadGlobal()) return false;
        const char* instExts[] = {
            VK_KHR_SURFACE_EXTENSION_NAME,
            VK_KHR_ANDROID_SURFACE_EXTENSION_NAME,
        };
        VkApplicationInfo app{};
        app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
        app.pApplicationName = "PenguinDS";
        app.apiVersion = VK_API_VERSION_1_0;
        VkInstanceCreateInfo ici{};
        ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
        ici.pApplicationInfo = &app;
        ici.enabledExtensionCount = 2;
        ici.ppEnabledExtensionNames = instExts;
        if (fn.createInstance(&ici, nullptr, &instance) != VK_SUCCESS) {
            VK_LOGE("vkCreateInstance fallo");
            return false;
        }
        if (!fn.LoadInstanceFns(instance)) return false;

        VkAndroidSurfaceCreateInfoKHR sci{};
        sci.sType = VK_STRUCTURE_TYPE_ANDROID_SURFACE_CREATE_INFO_KHR;
        sci.window = window;
        if (fn.createAndroidSurface(instance, &sci, nullptr, &surface) != VK_SUCCESS) {
            VK_LOGE("vkCreateAndroidSurfaceKHR fallo");
            return false;
        }

        uint32_t gpuCount = 0;
        fn.enumPhys(instance, &gpuCount, nullptr);
        if (gpuCount == 0) return false;
        std::vector<VkPhysicalDevice> gpus(gpuCount);
        fn.enumPhys(instance, &gpuCount, gpus.data());

        bool found = false;
        for (auto g : gpus) {
            uint32_t extCount = 0;
            fn.enumDevExt(g, nullptr, &extCount, nullptr);
            std::vector<VkExtensionProperties> devExtsAvail(extCount);
            if (extCount > 0) fn.enumDevExt(g, nullptr, &extCount, devExtsAvail.data());
            bool hasSwapchainExt = false;
            for (const auto& ep : devExtsAvail) {
                if (std::strcmp(ep.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
                    hasSwapchainExt = true;
                    break;
                }
            }
            if (!hasSwapchainExt) continue;

            VkFormatProperties fmtProps{};
            fn.getFormatProps(g, VK_FORMAT_R8G8B8A8_UNORM, &fmtProps);
            const VkFormatFeatureFlags needFmt =
                VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT;
            if ((fmtProps.optimalTilingFeatures & needFmt) != needFmt) continue;

            uint32_t qCount = 0;
            fn.getQueueProps(g, &qCount, nullptr);
            std::vector<VkQueueFamilyProperties> qProps(qCount);
            fn.getQueueProps(g, &qCount, qProps.data());
            for (uint32_t qi = 0; qi < qCount; ++qi) {
                if ((qProps[qi].queueFlags & VK_QUEUE_GRAPHICS_BIT) == 0) continue;
                VkBool32 presentOk = VK_FALSE;
                fn.getSurfSupport(g, qi, surface, &presentOk);
                if (!presentOk) continue;
                phys = g;
                queueFamily = qi;
                found = true;
                break;
            }
            if (found) break;
        }
        if (!found) {
            VK_LOGE("No hay GPU/cola Vulkan compatible (grafica+present+swapchain+RGBA8 sampled)");
            return false;
        }

        VkPhysicalDeviceProperties props{};
        fn.getPhysProps(phys, &props);
        deviceName = props.deviceName;
        driverVersion = props.driverVersion;
        apiVersion = props.apiVersion;
        fn.getMemProps(phys, &memProps);

        const float prio = 1.0f;
        VkDeviceQueueCreateInfo qci{};
        qci.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
        qci.queueFamilyIndex = queueFamily;
        qci.queueCount = 1;
        qci.pQueuePriorities = &prio;

        const char* devExts[] = {VK_KHR_SWAPCHAIN_EXTENSION_NAME};
        VkDeviceCreateInfo dci{};
        dci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
        dci.queueCreateInfoCount = 1;
        dci.pQueueCreateInfos = &qci;
        dci.enabledExtensionCount = 1;
        dci.ppEnabledExtensionNames = devExts;
        if (fn.createDevice(phys, &dci, nullptr, &device) != VK_SUCCESS) {
            VK_LOGE("vkCreateDevice fallo");
            return false;
        }
        if (!fn.LoadDeviceFns(device)) return false;
        fn.getDeviceQueue(device, queueFamily, 0, &queue);
        return true;
    }

    bool InitResources() {
        VkCommandPoolCreateInfo cpci{};
        cpci.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
        cpci.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
        cpci.queueFamilyIndex = queueFamily;
        if (fn.createCmdPool(device, &cpci, nullptr, &cmdPool) != VK_SUCCESS) return false;
        VkCommandBufferAllocateInfo cbai{};
        cbai.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        cbai.commandPool = cmdPool;
        cbai.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        cbai.commandBufferCount = kFramesInFlight;
        if (fn.allocCmdBufs(device, &cbai, cmdBuf) != VK_SUCCESS) return false;

        VkSemaphoreCreateInfo sci{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        VkFenceCreateInfo fci{VK_STRUCTURE_TYPE_FENCE_CREATE_INFO};
        fci.flags = VK_FENCE_CREATE_SIGNALED_BIT;
        for (int i = 0; i < kFramesInFlight; ++i) {
            if (fn.createSema(device, &sci, nullptr, &imgAvailSema[i]) != VK_SUCCESS) return false;
            if (fn.createFence(device, &fci, nullptr, &inFlightFence[i]) != VK_SUCCESS) return false;
            if (!CreateBuffer(kUploadBytes, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                              uploadBuf[i], uploadMem[i], &uploadMapped[i], &uploadCoherent[i])) {
                VK_LOGE("CreateBuffer upload[%d] fallo", i);
                return false;
            }
            if (!CreateBuffer(sizeof(ScreenVertex) * kMaxVerts, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                              VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT,
                              vbBuf[i], vbMem[i], &vbMapped[i], &vbCoherent[i])) {
                VK_LOGE("CreateBuffer vb[%d] fallo", i);
                return false;
            }
            vbDirty[i] = true;
            vbVertCount[i] = 0;
        }

        // Doble buffer de textura 256x384 (R8G8B8A8_UNORM obligatorio en Vulkan 1.0):
        // subida directa vkCmdCopyBufferToImage sin compute shader ni STORAGE_IMAGE_BIT.
        for (int i = 0; i < kFramesInFlight; ++i) {
            VkImageCreateInfo ici{};
            ici.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
            ici.imageType = VK_IMAGE_TYPE_2D;
            ici.format = VK_FORMAT_R8G8B8A8_UNORM;
            ici.extent = {kDsW, kAtlasH, 1};
            ici.mipLevels = 1;
            ici.arrayLayers = 1;
            ici.samples = VK_SAMPLE_COUNT_1_BIT;
            ici.tiling = VK_IMAGE_TILING_OPTIMAL;
            ici.usage = VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT;
            ici.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            if (fn.createImage(device, &ici, nullptr, &atlasImg[i]) != VK_SUCCESS) return false;
            VkMemoryRequirements ireq{};
            fn.getImageMemReq(device, atlasImg[i], &ireq);
            const uint32_t imgMemIdx = FindMemoryType(memProps, ireq.memoryTypeBits, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
            if (imgMemIdx == UINT32_MAX) return false;
            VkMemoryAllocateInfo mai{VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO};
            mai.allocationSize = ireq.size;
            mai.memoryTypeIndex = imgMemIdx;
            if (fn.allocMem(device, &mai, nullptr, &atlasMem[i]) != VK_SUCCESS) return false;
            if (fn.bindImgMem(device, atlasImg[i], atlasMem[i], 0) != VK_SUCCESS) return false;

            VkImageViewCreateInfo ivci{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            ivci.image = atlasImg[i];
            ivci.viewType = VK_IMAGE_VIEW_TYPE_2D;
            ivci.format = VK_FORMAT_R8G8B8A8_UNORM;
            ivci.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (fn.createImageView(device, &ivci, nullptr, &atlasView[i]) != VK_SUCCESS) return false;
            atlasInitialized[i] = false;
        }
        lastUploadedSlot = -1;

        auto makeSampler = [&](VkFilter f, VkSampler& out) -> bool {
            VkSamplerCreateInfo sm{VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO};
            sm.magFilter = f;
            sm.minFilter = f;
            sm.addressModeU = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sm.addressModeV = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            sm.addressModeW = VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
            return fn.createSampler(device, &sm, nullptr, &out) == VK_SUCCESS;
        };
        if (!makeSampler(VK_FILTER_LINEAR, samplerLinear) ||
            !makeSampler(VK_FILTER_NEAREST, samplerNearest)) return false;

        // Descriptor layout & pool (solo graphics combined image sampler, 2 filtros x 2 slots).
        VkDescriptorSetLayoutBinding gfxBinding{0, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, 1, VK_SHADER_STAGE_FRAGMENT_BIT, nullptr};
        VkDescriptorSetLayoutCreateInfo dlci{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO};
        dlci.bindingCount = 1;
        dlci.pBindings = &gfxBinding;
        if (fn.createDescLayout(device, &dlci, nullptr, &gfxDescLayout) != VK_SUCCESS) return false;

        VkDescriptorPoolSize poolSize{VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, kFramesInFlight * 2};
        VkDescriptorPoolCreateInfo dpci{VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO};
        dpci.maxSets = kFramesInFlight * 2;
        dpci.poolSizeCount = 1;
        dpci.pPoolSizes = &poolSize;
        if (fn.createDescPool(device, &dpci, nullptr, &descPool) != VK_SUCCESS) return false;

        VkDescriptorSetLayout gfxLayouts[kFramesInFlight * 2] = {
            gfxDescLayout, gfxDescLayout, gfxDescLayout, gfxDescLayout,
        };
        VkDescriptorSetAllocateInfo dsai{VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO};
        dsai.descriptorPool = descPool;
        dsai.descriptorSetCount = kFramesInFlight * 2;
        dsai.pSetLayouts = gfxLayouts;
        VkDescriptorSet gfxSets[kFramesInFlight * 2]{};
        if (fn.allocDescSets(device, &dsai, gfxSets) != VK_SUCCESS) return false;

        for (int i = 0; i < kFramesInFlight; ++i) {
            gfxDescSetLinear[i] = gfxSets[i * 2 + 0];
            gfxDescSetNearest[i] = gfxSets[i * 2 + 1];
            VkDescriptorImageInfo linInfo{samplerLinear, atlasView[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkDescriptorImageInfo nearInfo{samplerNearest, atlasView[i], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL};
            VkWriteDescriptorSet gwrites[2] = {
                {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, gfxDescSetLinear[i], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &linInfo, nullptr, nullptr},
                {VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET, nullptr, gfxDescSetNearest[i], 0, 0, 1, VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER, &nearInfo, nullptr, nullptr},
            };
            fn.updateDescSets(device, 2, gwrites, 0, nullptr);
        }

        VkPushConstantRange gpcr{VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(VertPush)};
        VkPipelineLayoutCreateInfo plci{VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO};
        plci.setLayoutCount = 1;
        plci.pSetLayouts = &gfxDescLayout;
        plci.pushConstantRangeCount = 1;
        plci.pPushConstantRanges = &gpcr;
        if (fn.createPipeLayout(device, &plci, nullptr, &gfxPipeLayout) != VK_SUCCESS) return false;
        return true;
    }

    bool InitSwapchain(int width, int height) {
        DestroySwapchain();
        VkSurfaceCapabilitiesKHR caps{};
        if (fn.getSurfCaps(phys, surface, &caps) != VK_SUCCESS) return false;

        uint32_t fmtCount = 0;
        fn.getSurfFormats(phys, surface, &fmtCount, nullptr);
        if (fmtCount == 0) return false;
        std::vector<VkSurfaceFormatKHR> fmts(fmtCount);
        fn.getSurfFormats(phys, surface, &fmtCount, fmts.data());
        const auto rankedFormats = RankSurfaceFormats(fmts);
        if (rankedFormats.empty()) return false;

        uint32_t pmCount = 0;
        fn.getSurfModes(phys, surface, &pmCount, nullptr);
        std::vector<VkPresentModeKHR> pModes(pmCount);
        if (pmCount > 0) fn.getSurfModes(phys, surface, &pmCount, pModes.data());
        presentMode = ChoosePresentMode(pModes);

        preTransform = (caps.supportedTransforms & caps.currentTransform)
            ? caps.currentTransform
            : VK_SURFACE_TRANSFORM_IDENTITY_BIT_KHR;

        if (!(caps.supportedUsageFlags & VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT)) {
            VK_LOGE("Swapchain no soporta COLOR_ATTACHMENT (flags=0x%x)", caps.supportedUsageFlags);
            return false;
        }

        if (caps.currentExtent.width != UINT32_MAX && caps.currentExtent.height != UINT32_MAX) {
            // En Android, currentExtent ya viene en coordenadas nativas del panel (preTransform);
            // NO intercambiar ancho y alto aqui o se produce doble rotacion/extent invalido.
            swapExtent = caps.currentExtent;
        } else {
            uint32_t targetW = static_cast<uint32_t>(std::max(1, width));
            uint32_t targetH = static_cast<uint32_t>(std::max(1, height));
            if (preTransform == VK_SURFACE_TRANSFORM_ROTATE_90_BIT_KHR ||
                preTransform == VK_SURFACE_TRANSFORM_ROTATE_270_BIT_KHR) {
                std::swap(targetW, targetH);
            }
            swapExtent.width = std::clamp<uint32_t>(targetW, caps.minImageExtent.width, caps.maxImageExtent.width);
            swapExtent.height = std::clamp<uint32_t>(targetH, caps.minImageExtent.height, caps.maxImageExtent.height);
        }
        if (swapExtent.width == 0 || swapExtent.height == 0) return false;

        uint32_t imgCount = std::max(caps.minImageCount + 1u, 3u);
        if (caps.maxImageCount > 0 && imgCount > caps.maxImageCount) imgCount = caps.maxImageCount;

        VkCompositeAlphaFlagBitsKHR alpha = VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR;
        if (!(caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)) {
            if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR) alpha = VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
            else if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR) alpha = VK_COMPOSITE_ALPHA_PRE_MULTIPLIED_BIT_KHR;
            else if (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR) alpha = VK_COMPOSITE_ALPHA_POST_MULTIPLIED_BIT_KHR;
        }

        VkResult swRes = VK_ERROR_INITIALIZATION_FAILED;
        for (const auto& candidate : rankedFormats) {
            VkSwapchainCreateInfoKHR swci{VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR};
            swci.surface = surface;
            swci.minImageCount = imgCount;
            swci.imageFormat = candidate.format;
            swci.imageColorSpace = candidate.colorSpace;
            swci.imageExtent = swapExtent;
            swci.imageArrayLayers = 1;
            swci.imageUsage = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT;
            swci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
            swci.preTransform = preTransform;
            swci.compositeAlpha = alpha;
            swci.presentMode = presentMode;
            swci.clipped = VK_TRUE;
            swRes = fn.createSwapchain(device, &swci, nullptr, &swapchain);
            if (swRes == VK_SUCCESS) {
                swapFormat = candidate.format;
                break;
            }
            VK_LOGE("vkCreateSwapchainKHR fallo fmt=%d cs=%d pm=%d res=%d; probando siguiente",
                    static_cast<int>(candidate.format), static_cast<int>(candidate.colorSpace),
                    static_cast<int>(presentMode), static_cast<int>(swRes));
        }
        if (swRes != VK_SUCCESS) {
            VK_LOGE("vkCreateSwapchainKHR sin formato valido (%ux%u preTransform=%u)",
                    swapExtent.width, swapExtent.height, TransformToCode(preTransform));
            return false;
        }

        uint32_t scCount = 0;
        fn.getSwapchainImages(device, swapchain, &scCount, nullptr);
        swapImages.resize(scCount);
        fn.getSwapchainImages(device, swapchain, &scCount, swapImages.data());
        swapViews.resize(scCount);
        renderDoneSema.resize(scCount, VK_NULL_HANDLE);
        VkSemaphoreCreateInfo smi{VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO};
        for (uint32_t i = 0; i < scCount; ++i) {
            VkImageViewCreateInfo iv{VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO};
            iv.image = swapImages[i];
            iv.viewType = VK_IMAGE_VIEW_TYPE_2D;
            iv.format = swapFormat;
            iv.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
            if (fn.createImageView(device, &iv, nullptr, &swapViews[i]) != VK_SUCCESS) return false;
            if (fn.createSema(device, &smi, nullptr, &renderDoneSema[i]) != VK_SUCCESS) return false;
        }

        VkAttachmentDescription colorAtt{};
        colorAtt.format = swapFormat;
        colorAtt.samples = VK_SAMPLE_COUNT_1_BIT;
        colorAtt.loadOp = VK_ATTACHMENT_LOAD_OP_CLEAR;
        colorAtt.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        colorAtt.stencilLoadOp = VK_ATTACHMENT_LOAD_OP_DONT_CARE;
        colorAtt.stencilStoreOp = VK_ATTACHMENT_STORE_OP_DONT_CARE;
        colorAtt.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        colorAtt.finalLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        VkAttachmentReference colorRef{0, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL};
        VkSubpassDescription sub{};
        sub.pipelineBindPoint = VK_PIPELINE_BIND_POINT_GRAPHICS;
        sub.colorAttachmentCount = 1;
        sub.pColorAttachments = &colorRef;
        VkSubpassDependency dep{};
        dep.srcSubpass = VK_SUBPASS_EXTERNAL;
        dep.dstSubpass = 0;
        dep.srcStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.srcAccessMask = 0;
        dep.dstStageMask = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
        dep.dstAccessMask = VK_ACCESS_COLOR_ATTACHMENT_WRITE_BIT;
        VkRenderPassCreateInfo rpci{VK_STRUCTURE_TYPE_RENDER_PASS_CREATE_INFO};
        rpci.attachmentCount = 1;
        rpci.pAttachments = &colorAtt;
        rpci.subpassCount = 1;
        rpci.pSubpasses = &sub;
        rpci.dependencyCount = 1;
        rpci.pDependencies = &dep;
        if (fn.createRenderPass(device, &rpci, nullptr, &renderPass) != VK_SUCCESS) return false;

        framebuffers.resize(scCount);
        for (uint32_t i = 0; i < scCount; ++i) {
            VkFramebufferCreateInfo fci{VK_STRUCTURE_TYPE_FRAMEBUFFER_CREATE_INFO};
            fci.renderPass = renderPass;
            fci.attachmentCount = 1;
            fci.pAttachments = &swapViews[i];
            fci.width = swapExtent.width;
            fci.height = swapExtent.height;
            fci.layers = 1;
            if (fn.createFramebuffer(device, &fci, nullptr, &framebuffers[i]) != VK_SUCCESS) return false;
        }

        VkShaderModule vertMod = VK_NULL_HANDLE;
        VkShaderModule fragMod = VK_NULL_HANDLE;
        if (!CreateShaderModule(kDsScreenVertSpv, sizeof(kDsScreenVertSpv), vertMod) ||
            !CreateShaderModule(kDsScreenFragSpv, sizeof(kDsScreenFragSpv), fragMod)) {
            if (vertMod) fn.destroyShader(device, vertMod, nullptr);
            if (fragMod) fn.destroyShader(device, fragMod, nullptr);
            return false;
        }
        VkPipelineShaderStageCreateInfo stages[2] = {
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_VERTEX_BIT, vertMod, "main", nullptr},
            {VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO, nullptr, 0, VK_SHADER_STAGE_FRAGMENT_BIT, fragMod, "main", nullptr},
        };
        VkVertexInputBindingDescription bindDesc{0, sizeof(ScreenVertex), VK_VERTEX_INPUT_RATE_VERTEX};
        VkVertexInputAttributeDescription attrDesc[2] = {
            {0, 0, VK_FORMAT_R32G32_SFLOAT, 0},
            {1, 0, VK_FORMAT_R32G32_SFLOAT, 8},
        };
        VkPipelineVertexInputStateCreateInfo vi{VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO};
        vi.vertexBindingDescriptionCount = 1;
        vi.pVertexBindingDescriptions = &bindDesc;
        vi.vertexAttributeDescriptionCount = 2;
        vi.pVertexAttributeDescriptions = attrDesc;
        VkPipelineInputAssemblyStateCreateInfo ia{VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO};
        ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
        VkPipelineViewportStateCreateInfo vp{VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO};
        vp.viewportCount = 1;
        vp.scissorCount = 1;
        VkPipelineRasterizationStateCreateInfo rs{VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO};
        rs.polygonMode = VK_POLYGON_MODE_FILL;
        rs.cullMode = VK_CULL_MODE_NONE;
        rs.frontFace = VK_FRONT_FACE_CLOCKWISE;
        rs.lineWidth = 1.0f;
        VkPipelineMultisampleStateCreateInfo ms{VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO};
        ms.rasterizationSamples = VK_SAMPLE_COUNT_1_BIT;
        VkPipelineColorBlendAttachmentState cba{};
        cba.colorWriteMask = 0xF;
        VkPipelineColorBlendStateCreateInfo cb{VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO};
        cb.attachmentCount = 1;
        cb.pAttachments = &cba;
        VkDynamicState dynStates[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
        VkPipelineDynamicStateCreateInfo ds{VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO};
        ds.dynamicStateCount = 2;
        ds.pDynamicStates = dynStates;

        VkGraphicsPipelineCreateInfo gpci{VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO};
        gpci.stageCount = 2;
        gpci.pStages = stages;
        gpci.pVertexInputState = &vi;
        gpci.pInputAssemblyState = &ia;
        gpci.pViewportState = &vp;
        gpci.pRasterizationState = &rs;
        gpci.pMultisampleState = &ms;
        gpci.pColorBlendState = &cb;
        gpci.pDynamicState = &ds;
        gpci.layout = gfxPipeLayout;
        gpci.renderPass = renderPass;
        const VkResult gRes = fn.createGfxPipes(device, VK_NULL_HANDLE, 1, &gpci, nullptr, &gfxPipe);
        fn.destroyShader(device, vertMod, nullptr);
        fn.destroyShader(device, fragMod, nullptr);
        return gRes == VK_SUCCESS;
    }
};

VkRenderer::VkRenderer() = default;
VkRenderer::~VkRenderer() { DetachWindow(); }

bool VkRenderer::IsVulkanSupported() {
    static std::atomic<int> s_cached{-1};
    const int prev = s_cached.load(std::memory_order_acquire);
    if (prev >= 0) return prev == 1;

    VkFns fn{};
    bool ok = false;
    if (fn.LoadGlobal()) {
        VkApplicationInfo app{VK_STRUCTURE_TYPE_APPLICATION_INFO};
        app.pApplicationName = "PenguinDS-probe";
        app.apiVersion = VK_API_VERSION_1_0;
        const char* exts[] = {VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_ANDROID_SURFACE_EXTENSION_NAME};
        VkInstanceCreateInfo ici{VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO};
        ici.pApplicationInfo = &app;
        ici.enabledExtensionCount = 2;
        ici.ppEnabledExtensionNames = exts;
        VkInstance inst = VK_NULL_HANDLE;
        if (fn.createInstance(&ici, nullptr, &inst) == VK_SUCCESS) {
            if (fn.LoadInstanceFns(inst)) {
                uint32_t count = 0;
                fn.enumPhys(inst, &count, nullptr);
                if (count > 0) {
                    std::vector<VkPhysicalDevice> gpus(count);
                    fn.enumPhys(inst, &count, gpus.data());
                    for (auto g : gpus) {
                        uint32_t extCount = 0;
                        fn.enumDevExt(g, nullptr, &extCount, nullptr);
                        std::vector<VkExtensionProperties> extsAvail(extCount);
                        if (extCount > 0) fn.enumDevExt(g, nullptr, &extCount, extsAvail.data());
                        bool hasSwap = false;
                        for (const auto& ep : extsAvail) {
                            if (std::strcmp(ep.extensionName, VK_KHR_SWAPCHAIN_EXTENSION_NAME) == 0) {
                                hasSwap = true;
                                break;
                            }
                        }
                        if (!hasSwap) continue;
                        uint32_t qCount = 0;
                        fn.getQueueProps(g, &qCount, nullptr);
                        std::vector<VkQueueFamilyProperties> qProps(qCount);
                        fn.getQueueProps(g, &qCount, qProps.data());
                        for (const auto& q : qProps) {
                            if ((q.queueFlags & VK_QUEUE_GRAPHICS_BIT) != 0) {
                                ok = true;
                                break;
                            }
                        }
                        if (ok) break;
                    }
                }
            }
            if (fn.destroyInstance) fn.destroyInstance(inst, nullptr);
        }
        ::dlclose(fn.lib);
    }
    s_cached.store(ok ? 1 : 0, std::memory_order_release);
    return ok;
}

bool VkRenderer::AttachWindow(ANativeWindow* window, int width, int height) {
    DetachWindow();
    if (!window) return false;
    auto impl = std::make_unique<Impl>();
    if (!impl->InitDeviceAndSurface(window) ||
        !impl->InitResources() ||
        !impl->InitSwapchain(width, height)) {
        impl->DestroyAll();
        if (impl->fn.lib) ::dlclose(impl->fn.lib);
        return false;
    }
    impl_ = std::move(impl);
    {
        std::lock_guard<std::mutex> lk(deviceNameMutex_);
        deviceName_ = impl_->deviceName;
    }
    viewWidth_.store(std::max(1, width), std::memory_order_relaxed);
    viewHeight_.store(std::max(1, height), std::memory_order_relaxed);
    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        geomDirty_ = true;
    }
    ready_.store(true, std::memory_order_release);
    VK_LOGI("Vulkan backend activo: %s (drv=0x%x api=0x%x %ux%u fmt=%d pm=%d preTransform=%u copyUpload=1)",
            impl_->deviceName.c_str(), impl_->driverVersion, impl_->apiVersion,
            impl_->swapExtent.width, impl_->swapExtent.height,
            static_cast<int>(impl_->swapFormat), static_cast<int>(impl_->presentMode),
            TransformToCode(impl_->preTransform));
    return true;
}

void VkRenderer::Resize(int width, int height) {
    if (!impl_ || !ready_.load(std::memory_order_acquire)) return;
    viewWidth_.store(std::max(1, width), std::memory_order_relaxed);
    viewHeight_.store(std::max(1, height), std::memory_order_relaxed);
    impl_->fn.deviceWaitIdle(impl_->device);
    if (!impl_->InitSwapchain(width, height)) {
        ready_.store(false, std::memory_order_release);
    }
    std::lock_guard<std::mutex> lk(geomMutex_);
    geomDirty_ = true;
}

void VkRenderer::DetachWindow() {
    ready_.store(false, std::memory_order_release);
    {
        std::lock_guard<std::mutex> lk(deviceNameMutex_);
        deviceName_.clear();
    }
    if (impl_) {
        impl_->DestroyAll();
        if (impl_->fn.lib) ::dlclose(impl_->fn.lib);
        impl_.reset();
    }
}

void VkRenderer::SubmitFrame(const uint32_t* top, const uint32_t* bottom) {
    if (!top || !bottom) return;
    constexpr size_t kScreenPx = static_cast<size_t>(kDsW) * kDsH;
    if (stagingBgra_.size() != kScreenPx * 2) stagingBgra_.resize(kScreenPx * 2);
    std::memcpy(stagingBgra_.data(), top, kScreenPx * 4);
    std::memcpy(stagingBgra_.data() + kScreenPx, bottom, kScreenPx * 4);
    std::lock_guard<std::mutex> lk(frameMutex_);
    pendingBgra_.swap(stagingBgra_);
    pendingIs565_ = false;
    hasPending_ = true;
    hasValidFrame_ = true;
    hasFrame_.store(true, std::memory_order_release);
}

void VkRenderer::SubmitFrameRgb565(const uint8_t* frame565) {
    if (!frame565) return;
    constexpr size_t kWords = (static_cast<size_t>(kDsW) * kAtlasH) / 2;
    if (staging565_.size() != kWords) staging565_.resize(kWords);
    std::memcpy(staging565_.data(), frame565, kWords * 4);
    std::lock_guard<std::mutex> lk(frameMutex_);
    pending565_.swap(staging565_);
    pendingIs565_ = true;
    hasPending_ = true;
    hasValidFrame_ = true;
    hasFrame_.store(true, std::memory_order_release);
}

void VkRenderer::ResetFrames() {
    std::lock_guard<std::mutex> lk(frameMutex_);
    hasPending_ = false;
    hasValidFrame_ = false;
    hasFrame_.store(false, std::memory_order_release);
    renderRequested_.store(false, std::memory_order_release);
}

void VkRenderer::SetScreenRects(float topL, float topT, float topR, float topB,
                                float botL, float botT, float botR, float botB) {
    std::lock_guard<std::mutex> lk(geomMutex_);
    screenRects_ = {topL, topT, topR, topB, botL, botT, botR, botB};
    useScreenTransforms_ = false;
    geomDirty_ = true;
}

void VkRenderer::SetScreenTransforms(const float* packedTransforms, int length,
                                     int baseWidth, int baseHeight) {
    if (!packedTransforms || length < 1 || !std::isfinite(packedTransforms[0])) return;
    const int count = static_cast<int>(packedTransforms[0]);
    if (count < 1 || count > 3 || length < 1 + count * 7) return;
    for (int i = 0; i < 1 + count * 7; ++i) {
        if (!std::isfinite(packedTransforms[i])) return;
    }
    for (int i = 0; i < count; ++i) {
        const int kind = static_cast<int>(packedTransforms[1 + i * 7]);
        if (kind != 0 && kind != 1) return;
    }
    std::lock_guard<std::mutex> lk(geomMutex_);
    packedTransforms_.fill(0.0f);
    std::copy(packedTransforms, packedTransforms + 1 + count * 7, packedTransforms_.begin());
    screenTransformCount_ = count;
    transformBaseW_ = baseWidth > 0 ? baseWidth : 0;
    transformBaseH_ = baseHeight > 0 ? baseHeight : 0;
    useScreenTransforms_ = true;
    geomDirty_ = true;
}

bool VkRenderer::CaptureStackedArgb(std::vector<int32_t>& outPixels) {
    std::lock_guard<std::mutex> lk(frameMutex_);
    if (!hasValidFrame_) return false;
    constexpr size_t kTotalPx = static_cast<size_t>(kDsW) * kAtlasH;
    outPixels.resize(kTotalPx);
    if (!pendingIs565_ && pendingBgra_.size() >= kTotalPx) {
        for (size_t i = 0; i < kTotalPx; ++i) {
            outPixels[i] = static_cast<int32_t>(pendingBgra_[i] | 0xFF000000u);
        }
        return true;
    }
    if (pendingIs565_ && pending565_.size() * 2 >= kTotalPx) {
        const auto* px16 = reinterpret_cast<const uint16_t*>(pending565_.data());
        for (size_t i = 0; i < kTotalPx; ++i) {
            const uint32_t c = px16[i];
            const uint32_t r = ((c >> 11) & 0x1Fu);
            const uint32_t g = ((c >> 5) & 0x3Fu);
            const uint32_t b = (c & 0x1Fu);
            const uint32_t argb = 0xFF000000u |
                (((r << 3) | (r >> 2)) << 16) |
                (((g << 2) | (g >> 4)) << 8) |
                ((b << 3) | (b >> 2));
            outPixels[i] = static_cast<int32_t>(argb);
        }
        return true;
    }
    outPixels.clear();
    return false;
}

std::string VkRenderer::GetDeviceName() const {
    std::lock_guard<std::mutex> lk(const_cast<std::mutex&>(deviceNameMutex_));
    return deviceName_;
}

int64_t VkRenderer::RenderFrame() {
    // Limpiar el flag de peticion al inicio (igual que GlRenderer::OnDrawFrame) para
    // que OnFrameReady() nunca quede bloqueado en true tras el primer fotograma.
    ClearRenderRequest();
    if (!impl_ || !ready_.load(std::memory_order_acquire)) return -1;
    Impl& vk = *impl_;
    if (vk.swapchain == VK_NULL_HANDLE) {
        ready_.store(false, std::memory_order_release);
        return -1;
    }

    const auto t0 = std::chrono::steady_clock::now();
    constexpr uint64_t kWaitTimeoutNs = 250000000ULL; // 250 ms max para no colgar surfaceDestroyed
    const int fi = vk.frameIdx;
    const VkResult wRes = vk.fn.waitFences(vk.device, 1, &vk.inFlightFence[fi], VK_TRUE, kWaitTimeoutNs);
    if (wRes == VK_TIMEOUT) {
        VK_LOGE("waitFences timeout en frameIdx=%d", fi);
        return 0;
    }
    if (wRes != VK_SUCCESS) {
        VK_LOGE("waitFences fallo: %d", static_cast<int>(wRes));
        ready_.store(false, std::memory_order_release);
        return -1;
    }

    bool needUpload = false;
    bool needAtlas = false;
    {
        std::lock_guard<std::mutex> lk(frameMutex_);
        if (!hasValidFrame_) return 0;
        needUpload = hasPending_;
        needAtlas = (vk.lastUploadedSlot >= 0);
    }
    if (!needUpload && !needAtlas) return 0;

    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        if (geomDirty_) {
            for (int i = 0; i < kFramesInFlight; ++i) vk.vbDirty[i] = true;
            geomDirty_ = false;
        }
        if (vk.vbDirty[fi] && vk.vbMapped[fi]) {
            ScreenVertex verts[kMaxVerts];
            uint32_t count = 0u;
            if (useScreenTransforms_) {
                const int bw = transformBaseW_ > 0 ? transformBaseW_ : viewWidth_.load(std::memory_order_relaxed);
                const int bh = transformBaseH_ > 0 ? transformBaseH_ : viewHeight_.load(std::memory_order_relaxed);
                BuildTransformQuads(packedTransforms_, screenTransformCount_, bw, bh, verts, count);
            } else {
                BuildQuads(screenRects_, verts, count);
            }
            std::memcpy(vk.vbMapped[fi], verts, sizeof(verts));
            vk.FlushMappedIfNeeded(vk.vbMem[fi], sizeof(verts), vk.vbCoherent[fi]);
            vk.vbVertCount[fi] = count;
            vk.vbDirty[fi] = false;
        }
    }
    if (vk.vbVertCount[fi] == 0u) return 0;

    auto recreateSwapchain = [&]() -> bool {
        vk.fn.deviceWaitIdle(vk.device);
        const int rw = std::max(1, viewWidth_.load(std::memory_order_relaxed));
        const int rh = std::max(1, viewHeight_.load(std::memory_order_relaxed));
        if (!vk.InitSwapchain(rw, rh)) {
            VK_LOGE("Recreacion de swapchain fallo (%dx%d); fallback a GLES", rw, rh);
            ready_.store(false, std::memory_order_release);
            return false;
        }
        std::lock_guard<std::mutex> lk(geomMutex_);
        geomDirty_ = true;
        return true;
    };

    uint32_t imgIdx = 0;
    const VkResult acq = vk.fn.acquireNextImage(vk.device, vk.swapchain, kWaitTimeoutNs,
                                                vk.imgAvailSema[fi], VK_NULL_HANDLE, &imgIdx);
    if (acq == VK_ERROR_OUT_OF_DATE_KHR) {
        return recreateSwapchain() ? 0 : -1;
    }
    if (acq == VK_TIMEOUT) {
        return 0;
    }
    if (acq != VK_SUCCESS && acq != VK_SUBOPTIMAL_KHR) {
        VK_LOGE("acquireNextImage fallo: %d", static_cast<int>(acq));
        ready_.store(false, std::memory_order_release);
        return -1;
    }
    if (imgIdx >= vk.framebuffers.size() || imgIdx >= vk.renderDoneSema.size()) {
        return recreateSwapchain() ? 0 : -1;
    }

    // Copiar y consumir hasPending_ SOLO tras adquirir imagen valida y con geometria lista.
    bool uploadNow = false;
    {
        std::lock_guard<std::mutex> lk(frameMutex_);
        if (hasPending_ || vk.lastUploadedSlot < 0) {
            if (!pendingIs565_ && pendingBgra_.size() * 4 <= kUploadBytes && pendingBgra_.size() > 0) {
                std::memcpy(vk.uploadMapped[fi], pendingBgra_.data(), pendingBgra_.size() * 4);
                vk.FlushMappedIfNeeded(vk.uploadMem[fi], kUploadBytes, vk.uploadCoherent[fi]);
                uploadNow = true;
            } else if (pendingIs565_ && pending565_.size() * 2 >= static_cast<size_t>(kDsW) * kAtlasH) {
                auto* dst = static_cast<uint32_t*>(vk.uploadMapped[fi]);
                const auto* px16 = reinterpret_cast<const uint16_t*>(pending565_.data());
                constexpr size_t kTotalPx = static_cast<size_t>(kDsW) * kAtlasH;
                for (size_t i = 0; i < kTotalPx; ++i) {
                    const uint32_t c = px16[i];
                    const uint32_t r5 = (c >> 11) & 0x1Fu;
                    const uint32_t g6 = (c >> 5) & 0x3Fu;
                    const uint32_t b5 = c & 0x1Fu;
                    const uint32_t r = (r5 << 3) | (r5 >> 2);
                    const uint32_t g = (g6 << 2) | (g6 >> 4);
                    const uint32_t b = (b5 << 3) | (b5 >> 2);
                    dst[i] = 0xFF000000u | (r << 16) | (g << 8) | b;
                }
                vk.FlushMappedIfNeeded(vk.uploadMem[fi], kUploadBytes, vk.uploadCoherent[fi]);
                uploadNow = true;
            }
            if (uploadNow) hasPending_ = false;
        }
    }
    if (!uploadNow && vk.lastUploadedSlot < 0) return 0;

    if (vk.fn.resetFences(vk.device, 1, &vk.inFlightFence[fi]) != VK_SUCCESS) {
        VK_LOGE("resetFences fallo");
        ready_.store(false, std::memory_order_release);
        return -1;
    }
    VkCommandBuffer cmd = vk.cmdBuf[fi];
    if (vk.fn.resetCmdBuf(cmd, 0) != VK_SUCCESS) {
        VK_LOGE("resetCmdBuf fallo");
        ready_.store(false, std::memory_order_release);
        return -1;
    }
    VkCommandBufferBeginInfo bi{VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO};
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    if (vk.fn.beginCmdBuf(cmd, &bi) != VK_SUCCESS) {
        VK_LOGE("beginCmdBuf fallo");
        ready_.store(false, std::memory_order_release);
        return -1;
    }

    int sampleSlot = vk.lastUploadedSlot;
    if (uploadNow) {
        VkImageMemoryBarrier toDst{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toDst.oldLayout = vk.atlasInitialized[fi]
            ? VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL
            : VK_IMAGE_LAYOUT_UNDEFINED;
        toDst.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toDst.srcAccessMask = vk.atlasInitialized[fi] ? VK_ACCESS_SHADER_READ_BIT : 0;
        toDst.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toDst.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDst.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toDst.image = vk.atlasImg[fi];
        toDst.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vk.fn.cmdBarrier(cmd,
                         vk.atlasInitialized[fi]
                             ? VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT
                             : VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT,
                         VK_PIPELINE_STAGE_TRANSFER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toDst);

        VkBufferImageCopy region{};
        region.bufferOffset = 0;
        region.bufferRowLength = 0;
        region.bufferImageHeight = 0;
        region.imageSubresource = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1};
        region.imageOffset = {0, 0, 0};
        region.imageExtent = {kDsW, kAtlasH, 1};
        vk.fn.cmdCopyBufToImg(cmd, vk.uploadBuf[fi], vk.atlasImg[fi],
                              VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);

        VkImageMemoryBarrier toRead{VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER};
        toRead.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        toRead.newLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
        toRead.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        toRead.dstAccessMask = VK_ACCESS_SHADER_READ_BIT;
        toRead.srcQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toRead.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        toRead.image = vk.atlasImg[fi];
        toRead.subresourceRange = {VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1};
        vk.fn.cmdBarrier(cmd, VK_PIPELINE_STAGE_TRANSFER_BIT,
                         VK_PIPELINE_STAGE_FRAGMENT_SHADER_BIT,
                         0, 0, nullptr, 0, nullptr, 1, &toRead);
        sampleSlot = fi;
    }

    VkClearValue clear{};
    clear.color = {{0.0f, 0.0f, 0.0f, 1.0f}};
    VkRenderPassBeginInfo rbi{VK_STRUCTURE_TYPE_RENDER_PASS_BEGIN_INFO};
    rbi.renderPass = vk.renderPass;
    rbi.framebuffer = vk.framebuffers[imgIdx];
    rbi.renderArea = {{0, 0}, vk.swapExtent};
    rbi.clearValueCount = 1;
    rbi.pClearValues = &clear;
    vk.fn.cmdBeginRP(cmd, &rbi, VK_SUBPASS_CONTENTS_INLINE);

    VkViewport vp{0.0f, 0.0f, static_cast<float>(vk.swapExtent.width), static_cast<float>(vk.swapExtent.height), 0.0f, 1.0f};
    VkRect2D sc{{0, 0}, vk.swapExtent};
    vk.fn.cmdSetViewport(cmd, 0, 1, &vp);
    vk.fn.cmdSetScissor(cmd, 0, 1, &sc);
    vk.fn.cmdBindPipe(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.gfxPipe);
    VkDescriptorSet gSet = filterLinear_.load(std::memory_order_relaxed)
        ? vk.gfxDescSetLinear[sampleSlot]
        : vk.gfxDescSetNearest[sampleSlot];
    vk.fn.cmdBindDesc(cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, vk.gfxPipeLayout, 0, 1, &gSet, 0, nullptr);
    VertPush vpData{TransformToCode(vk.preTransform)};
    vk.fn.cmdPush(cmd, vk.gfxPipeLayout, VK_SHADER_STAGE_VERTEX_BIT, 0, sizeof(vpData), &vpData);
    VkDeviceSize off = 0;
    vk.fn.cmdBindVB(cmd, 0, 1, &vk.vbBuf[fi], &off);
    vk.fn.cmdDraw(cmd, vk.vbVertCount[fi], 1, 0, 0);
    vk.fn.cmdEndRP(cmd);
    if (vk.fn.endCmdBuf(cmd) != VK_SUCCESS) {
        VK_LOGE("endCmdBuf fallo");
        ready_.store(false, std::memory_order_release);
        return -1;
    }

    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_COLOR_ATTACHMENT_OUTPUT_BIT;
    VkSubmitInfo si{VK_STRUCTURE_TYPE_SUBMIT_INFO};
    si.waitSemaphoreCount = 1;
    si.pWaitSemaphores = &vk.imgAvailSema[fi];
    si.pWaitDstStageMask = &waitStage;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &cmd;
    si.signalSemaphoreCount = 1;
    si.pSignalSemaphores = &vk.renderDoneSema[imgIdx];
    const VkResult subRes = vk.fn.queueSubmit(vk.queue, 1, &si, vk.inFlightFence[fi]);
    if (subRes != VK_SUCCESS) {
        VK_LOGE("vkQueueSubmit fallo: %d", static_cast<int>(subRes));
        if (uploadNow) {
            std::lock_guard<std::mutex> lk(frameMutex_);
            hasPending_ = true;
        }
        ready_.store(false, std::memory_order_release);
        return -1;
    }
    if (uploadNow) {
        vk.atlasInitialized[fi] = true;
        vk.lastUploadedSlot = fi;
    }

    VkPresentInfoKHR pi{VK_STRUCTURE_TYPE_PRESENT_INFO_KHR};
    pi.waitSemaphoreCount = 1;
    pi.pWaitSemaphores = &vk.renderDoneSema[imgIdx];
    pi.swapchainCount = 1;
    pi.pSwapchains = &vk.swapchain;
    pi.pImageIndices = &imgIdx;
    const VkResult pres = vk.fn.queuePresent(vk.queue, &pi);
    if (pres == VK_ERROR_OUT_OF_DATE_KHR) {
        if (!recreateSwapchain()) return -1;
    } else if (pres == VK_SUBOPTIMAL_KHR) {
        VkSurfaceCapabilitiesKHR caps{};
        if (vk.fn.getSurfCaps(vk.phys, vk.surface, &caps) == VK_SUCCESS) {
            const bool extentChanged = (caps.currentExtent.width != UINT32_MAX &&
                (caps.currentExtent.width != vk.swapExtent.width || caps.currentExtent.height != vk.swapExtent.height));
            const bool rotChanged = ((caps.supportedTransforms & caps.currentTransform) &&
                caps.currentTransform != vk.preTransform);
            if (extentChanged || rotChanged) {
                if (!recreateSwapchain()) return -1;
            }
        }
    } else if (pres != VK_SUCCESS) {
        VK_LOGE("vkQueuePresentKHR fallo: %d", static_cast<int>(pres));
        ready_.store(false, std::memory_order_release);
        return -1;
    }

    vk.frameIdx = (fi + 1) % kFramesInFlight;
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - t0).count();
}
