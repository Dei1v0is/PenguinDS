/*
    PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
    Modificado por PenguinDS (2026-12-12): presentacion GLES 3.0, filtro y quads dinamicos.
    Modificado por PenguinDS (2026-12-17): subida directa sin doble copia y sin ruta EGL muerta.

    This program is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.
*/

#pragma once

#include <GLES3/gl3.h>
#include <array>
#include <atomic>
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

class GlRenderer {
public:
    GlRenderer();
    ~GlRenderer() = default;

    GlRenderer(const GlRenderer&) = delete;
    GlRenderer& operator=(const GlRenderer&) = delete;

    // Llamado desde el hilo de emulacion al completar un frame (256x192 por pantalla).
    void SubmitFrame(const uint32_t* top, const uint32_t* bottom);
    // Subida directa RGB565 para Thin-Client LAN (256x192x2 pantallas, cero conversion CPU).
    void SubmitFrameRgb565(const uint8_t* frame565);
    void ResetFrames();
    void SetFilterLinear(bool linear);
    void SetLowBandwidthRgb565(bool enabled);
    void SetShaderCacheInfo(const std::string& cacheDir, const std::string& appVersion);
    bool TryRequestRender();
    void ClearRenderRequest();
    bool HasFrame() const noexcept;
    // Coordenadas normalizadas [0..1] desde esquina superior izquierda de la vista GL.
    void SetScreenRects(
        float topL, float topT, float topR, float topB,
        float botL, float botT, float botR, float botB
    );
    void SetScreenTransforms(const float* packedTransforms, int length);
    bool CaptureStackedArgb(std::vector<int32_t>& outPixels);
    void RequestScreenshotCapture();
    bool TakeScreenshotCapture(std::vector<int32_t>& outPixels);
    bool IsGles3Ready() const noexcept { return gles3Ready_.load(std::memory_order_acquire); }
    int GetMaxTextureSize() const noexcept { return maxTextureSize_.load(std::memory_order_relaxed); }
    std::string GetGpuRendererName() const;

    // Llamados desde el hilo GL de GLSurfaceView.
    void OnSurfaceCreated();
    void OnSurfaceChanged(int width, int height);
    // Dibuja los dos quads; devuelve la duracion del frame GL en nanosegundos si dibujo un frame.
    int64_t OnDrawFrame();

private:
    bool CreateProgramVariant(bool rgb565, GLuint& outProgram, GLint& outTexUniform, bool& outSavedToCache);
    bool TryLoadProgramBinary(GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath);
    bool SaveProgramBinary(GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath);
    void SavePendingShaderBinaries();
    bool IsBinaryFormatSupported(GLenum format) const noexcept;
    void CreateGeometry();
    void CreateTexture(bool rgb565);
    void SwitchFormatResources(bool rgb565);
    void ApplyTextureFilter(bool linear);
    void UploadScreenGeometryIfDirty();
    void BuildScreenVertices(float outVerts[72]) const;
    GLuint ActiveProgram() const noexcept { return appliedRgb565_ ? program565_ : programRgba_; }

    GLuint programRgba_ = 0;
    GLint texUniformRgba_ = -1;
    GLuint program565_ = 0;
    GLint texUniform565_ = -1;
    std::vector<GLint> supportedBinaryFormats_;
    uint64_t shaderMetaHash_ = 0;
    bool rgbaCacheSaved_ = false;
    bool rgb565CacheSaved_ = false;
    std::atomic<bool> shaderCacheInfoSet_{false};
    std::atomic<bool> shaderCacheSavePending_{false};

    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint texture_ = 0;

    int viewWidth_ = 0;
    int viewHeight_ = 0;

    std::atomic<bool> filterLinear_{true};
    bool appliedFilterLinear_ = true;
    std::atomic<bool> lowBandwidthRgb565_{false};
    bool appliedRgb565_ = false;

    std::mutex shaderCacheMutex_;
    std::string shaderCacheDir_;
    std::string shaderCacheVersion_;

    std::mutex geomMutex_;
    std::array<float, 8> screenNormRects_{{
        0.0f, 0.0f, 1.0f, 0.5f,
        0.0f, 0.5f, 1.0f, 1.0f,
    }};
    std::array<float, 22> packedTransforms_{};
    int screenTransformCount_ = 0;
    bool useScreenTransforms_ = false;
    std::atomic<bool> geomDirty_{true};
    std::atomic<bool> renderRequestPending_{false};

    // Triple buffer CPU: el hilo de emulacion copia o convierte BGRA->RGB565 (NEON)
    // en stagingFrame_* fuera de frameMutex_; bajo el mutex solo se intercambia (O(1))
    // con pendingFrame_*, y el hilo GL intercambia con uploadFrame_* para subir sin bloquear.
    std::vector<uint32_t> stagingFrame_;
    std::vector<uint16_t> stagingFrame565_;
    std::mutex frameMutex_;
    std::vector<uint32_t> pendingFrame_;
    std::vector<uint32_t> uploadFrame_;
    std::vector<uint16_t> pendingFrame565_;
    std::vector<uint16_t> uploadFrame565_;
    bool pendingIs565_ = false;
    bool uploadIs565_ = false;
    bool hasFrame_ = false;
    bool hasPending_ = false;
    bool needUpload_ = false;

    bool glHasFrame_ = false;
    std::atomic<bool> gles3Ready_{false};
    std::atomic<int> maxTextureSize_{4096};
    mutable std::mutex gpuInfoMutex_;
    std::string gpuRendererName_;
    std::atomic<bool> screenshotCaptureRequested_{false};
    bool screenshotCaptureReady_ = false;
    std::vector<int32_t> screenshotCapturePixels_;
    std::atomic<bool> resetRequested_{false};
};
