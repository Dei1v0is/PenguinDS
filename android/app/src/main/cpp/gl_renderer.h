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

struct GlStatsSnapshot {
    uint64_t drawCalls = 0;
    uint64_t texUploads = 0;
    uint64_t shaderCompiles = 0;
    uint64_t shaderFailures = 0;
    uint64_t shaderCacheHits = 0;
    uint64_t shaderCacheMisses = 0;
    uint64_t glErrors = 0;
    uint64_t estTextureBytes = 0;
    uint64_t estFboBytes = 0;
};

class GlRenderer {
public:
    GlRenderer();
    ~GlRenderer() = default;

    GlRenderer(const GlRenderer&) = delete;
    GlRenderer& operator=(const GlRenderer&) = delete;

    // Llamado desde el hilo de emulacion al completar un frame (256x192 por pantalla).
    void SubmitFrame(const uint32_t* top, const uint32_t* bottom);
    // Subida con resolucion dinamica (256x192 o superior).
    void SubmitFrameSized(const uint32_t* top, const uint32_t* bottom, int width, int height);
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
    void SetScreenTransforms(const float* packedTransforms, int length,
                             int baseWidth = 0, int baseHeight = 0);
    bool CaptureStackedArgb(std::vector<int32_t>& outPixels);
    void RequestScreenshotCapture();
    bool TakeScreenshotCapture(std::vector<int32_t>& outPixels);
    bool IsGles3Ready() const noexcept { return gles3Ready_.load(std::memory_order_acquire); }
    int GetMaxTextureSize() const noexcept { return maxTextureSize_.load(std::memory_order_relaxed); }
    std::string GetGpuRendererName() const;
    std::string GetGpuVendorName() const;
    std::string GetGlVersionString() const;
    std::string GetGlExtensionsSummary() const;
    GlStatsSnapshot GetStats() const noexcept;

    // Llamados desde el hilo GL de GLSurfaceView.
    void OnSurfaceCreated();
    void OnSurfaceChanged(int width, int height);
    // Dibuja los dos quads; devuelve la duracion del frame GL en nanosegundos si dibujo un frame.
    int64_t OnDrawFrame();

    // v3: ruta H.264 cliente. La textura GL_TEXTURE_EXTERNAL_OES la rellena SurfaceTexture;
    // el renderer la dibuja con el shader samplerExternalOES mientras videoOesActive sea true.
    GLuint GetVideoOesTextureName() const noexcept { return oesTexture_; }
    void SetVideoOesActive(bool active) noexcept {
        videoOesActive_.store(active, std::memory_order_release);
    }
    void SetVideoOesTransform(const float matrix[16]) noexcept;

private:
    bool CreateProgramVariant(bool rgb565, GLuint& outProgram, GLint& outTexUniform, bool& outSavedToCache);
    bool CreateOesProgram(GLuint& outProgram, GLint& outTexMatrixLoc, bool& outSavedToCache);
    bool TryLoadProgramBinary(GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath);
    bool SaveProgramBinary(GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath);
    void SavePendingShaderBinaries();
    void PruneShaderCacheDir(const std::string& cacheDir);
    bool IsBinaryFormatSupported(GLenum format) const noexcept;
    void RecordGlErrors(const char* stage) noexcept;
    void CreateGeometry();
    void CreateTexture(bool rgb565, int width, int height);
    void SwitchFormatResources(bool rgb565, int width, int height);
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
    bool oesCacheSaved_ = false;
    std::atomic<bool> shaderCacheInfoSet_{false};
    std::atomic<bool> shaderCacheSavePending_{false};

    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint texture_ = 0;

    std::atomic<int> viewWidth_{0};
    std::atomic<int> viewHeight_{0};

    std::atomic<bool> filterLinear_{true};
    bool appliedFilterLinear_ = true;
    std::atomic<bool> lowBandwidthRgb565_{false};
    bool appliedRgb565_ = false;

    // Ruta externa OES (H.264 hardware -> SurfaceTexture -> shader samplerExternalOES).
    GLuint programOes_ = 0;
    GLint texMatrixOes_ = -1;
    GLuint oesTexture_ = 0;
    bool appliedOesFilterLinear_ = true;
    std::atomic<bool> videoOesActive_{false};
    std::array<float, 16> videoOesMatrix_{{
        1.0f, 0.0f, 0.0f, 0.0f,
        0.0f, 1.0f, 0.0f, 0.0f,
        0.0f, 0.0f, 1.0f, 0.0f,
        0.0f, 0.0f, 0.0f, 1.0f,
    }};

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
    int transformBaseW_ = 0;
    int transformBaseH_ = 0;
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
    int pendingW_ = 256;
    int pendingH_ = 192;
    int uploadW_ = 256;
    int uploadH_ = 192;
    int texW_ = 0;
    int texH_ = 0;
    std::atomic<bool> hasFrame_{false};
    bool hasPending_ = false;
    bool needUpload_ = false;

    bool glHasFrame_ = false;
    std::atomic<bool> gles3Ready_{false};
    std::atomic<int> maxTextureSize_{4096};
    mutable std::mutex gpuInfoMutex_;
    std::string gpuRendererName_;
    std::string gpuVendorName_;
    std::string glVersionString_;
    std::string glExtensionsSummary_;
    std::atomic<uint64_t> statDrawCalls_{0};
    std::atomic<uint64_t> statTexUploads_{0};
    std::atomic<uint64_t> statShaderCompiles_{0};
    std::atomic<uint64_t> statShaderFailures_{0};
    std::atomic<uint64_t> statShaderCacheHits_{0};
    std::atomic<uint64_t> statShaderCacheMisses_{0};
    std::atomic<uint64_t> statGlErrors_{0};
    std::atomic<uint64_t> statEstTextureBytes_{0};
    std::atomic<bool> screenshotCaptureRequested_{false};
    bool screenshotCaptureReady_ = false;
    std::vector<int32_t> screenshotCapturePixels_;
    std::atomic<bool> resetRequested_{false};
};
