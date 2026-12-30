// PenguinDS - Backend de presentacion Vulkan con carga directa buffer->imagen (sin compute shader).
// Carga libvulkan.so dinamicamente (dlopen/dlsym) para evitar fallos en dispositivos sin Vulkan.
#pragma once

#include <array>
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

struct ANativeWindow;

class VkRenderer {
public:
    VkRenderer();
    ~VkRenderer();

    VkRenderer(const VkRenderer&) = delete;
    VkRenderer& operator=(const VkRenderer&) = delete;

    // Prueba rapida (cacheada) de disponibilidad de libvulkan.so + ICD con cola grafica.
    static bool IsVulkanSupported();

    bool AttachWindow(ANativeWindow* window, int width, int height);
    void Resize(int width, int height);
    void DetachWindow();
    bool IsReady() const noexcept { return ready_.load(std::memory_order_acquire); }

    void SubmitFrame(const uint32_t* top, const uint32_t* bottom);
    void SubmitFrameRgb565(const uint8_t* frame565);
    void ResetFrames();
    void SetFilterLinear(bool linear) noexcept { filterLinear_.store(linear, std::memory_order_relaxed); }
    void SetScreenRects(
        float topL, float topT, float topR, float topB,
        float botL, float botT, float botR, float botB);
    void SetScreenTransforms(const float* packedTransforms, int length,
                             int baseWidth, int baseHeight);
    bool CaptureStackedArgb(std::vector<int32_t>& outPixels);
    bool HasFrame() const noexcept { return hasFrame_.load(std::memory_order_acquire); }
    bool TryRequestRender() noexcept { return !renderRequested_.exchange(true, std::memory_order_acq_rel); }
    void ClearRenderRequest() noexcept { renderRequested_.store(false, std::memory_order_release); }

    // Dibuja un frame via vkCmdCopyBufferToImage + swizzle BGRA->RGBA en fragment shader + swapchain preTransform.
    // Devuelve >0 (duracion ns) si presento un frame, 0 si no habia frame/se omitio, o <0 en fallo fatal (fallback GLES).
    int64_t RenderFrame();
    std::string GetDeviceName() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    std::atomic<bool> ready_{false};
    std::atomic<bool> filterLinear_{true};
    std::atomic<bool> hasFrame_{false};
    std::atomic<bool> renderRequested_{false};
    std::atomic<int> viewWidth_{0};
    std::atomic<int> viewHeight_{0};

    std::mutex deviceNameMutex_;
    std::string deviceName_;

    std::mutex frameMutex_;
    std::vector<uint32_t> stagingBgra_;
    std::vector<uint32_t> pendingBgra_;
    std::vector<uint32_t> staging565_;
    std::vector<uint32_t> pending565_;
    bool pendingIs565_ = false;
    bool hasPending_ = false;
    bool hasValidFrame_ = false;

    std::mutex geomMutex_;
    std::array<float, 8> screenRects_{{
        0.0f, 0.0f, 1.0f, 0.5f,
        0.0f, 0.5f, 1.0f, 1.0f,
    }};
    std::array<float, 22> packedTransforms_{};
    int screenTransformCount_ = 0;
    int transformBaseW_ = 0;
    int transformBaseH_ = 0;
    bool useScreenTransforms_ = false;
    bool geomDirty_ = true;
};
