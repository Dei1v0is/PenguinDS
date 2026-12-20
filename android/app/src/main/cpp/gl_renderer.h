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
    void ResetFrames();
    void SetFilterLinear(bool linear);
    void SetLowBandwidthRgb565(bool enabled);
    void SetShaderCacheInfo(const std::string& cacheDir, const std::string& appVersion);
    bool TryRequestRender();
    void ClearRenderRequest();
    // Coordenadas normalizadas [0..1] desde esquina superior izquierda de la vista GL.
    void SetScreenRects(
        float topL, float topT, float topR, float topB,
        float botL, float botT, float botR, float botB
    );
    void SetScreenTransforms(const float* packedTransforms, int length);
    bool CaptureStackedArgb(std::vector<int32_t>& outPixels);
    void RequestScreenshotCapture();
    bool TakeScreenshotCapture(std::vector<int32_t>& outPixels);

    // Llamados desde el hilo GL de GLSurfaceView.
    void OnSurfaceCreated();
    void OnSurfaceChanged(int width, int height);
    // Dibuja los dos quads; devuelve la duracion del frame GL en nanosegundos si dibujo un frame.
    int64_t OnDrawFrame();

private:
    bool CreateProgram(bool rgb565);
    bool TryLoadProgramBinary(GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath);
    void SaveProgramBinary(GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath);
    void CreateGeometry();
    void CreateTexture(bool rgb565);
    void RecreatePipelineForFormat(bool rgb565);
    void ApplyTextureFilter(bool linear);
    void UploadScreenGeometryIfDirty();
    void BuildScreenVertices(float outVerts[72]) const;

    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint texture_ = 0;
    GLint texUniform_ = -1;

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

    // Doble buffer CPU: top (256x192) seguido de bottom (256x192). El hilo de
    // emulacion escribe en pendingFrame_; el hilo GL intercambia los vectores
    // (O(1)) bajo frameMutex_ y sube uploadFrame_ a la textura fuera del mutex,
    // sin bloquear la emulacion durante glTexSubImage2D.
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
    std::atomic<bool> screenshotCaptureRequested_{false};
    bool screenshotCaptureReady_ = false;
    std::vector<int32_t> screenshotCapturePixels_;
    std::atomic<bool> resetRequested_{false};
};
