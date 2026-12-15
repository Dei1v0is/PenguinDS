/*
    PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
    Modificado por PenguinDS (2026-12-12): presentacion GLES 3.0, filtro y quads dinamicos.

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
#include <deque>
#include <functional>
#include <mutex>
#include <vector>

class GlRenderer {
public:
    GlRenderer();
    ~GlRenderer() = default;

    GlRenderer(const GlRenderer&) = delete;
    GlRenderer& operator=(const GlRenderer&) = delete;

    // Llamado desde el hilo de emulacion al completar un frame (256x192 por pantalla).
    void SubmitFrame(const uint32_t* top, const uint32_t* bottom);
    bool SubmitSharedFrame(uint32_t texture, int width, int height, uintptr_t producerFence);
    bool CancelSharedFrame(uintptr_t producerFence);
    void SetSharedFrameConsumedCallback(std::function<void(uint32_t, uintptr_t)> callback);
    void ResetFrames();
    void SetFilterLinear(bool linear);
    void SetPresentationScale(float scale);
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
    int64_t OnDrawFrame(bool allowLastFrameCapture = false);

private:
    bool CreateProgram();
    void CreateGeometry();
    void CreateTexture();
    void ApplyTextureFilter(bool linear);
    void UploadScreenGeometryIfDirty();
    void BuildScreenVertices(float outVerts[90]) const;
    bool CaptureSharedTexture(uint32_t texture, int width, int height, std::vector<int32_t>& outPixels);

    GLuint program_ = 0;
    GLuint vao_ = 0;
    GLuint vbo_ = 0;
    GLuint texture_ = 0;
    GLuint captureFramebuffer_ = 0;
    GLint texUniform_ = -1;
    GLint sharedTexUniform_ = -1;
    GLint sharedModeUniform_ = -1;
    GLint sharedSizeUniform_ = -1;
    GLint presentationScaleUniform_ = -1;

    int viewWidth_ = 0;
    int viewHeight_ = 0;

    std::atomic<bool> filterLinear_{true};
    std::atomic<float> presentationScale_{1.0f};
    bool appliedFilterLinear_ = true;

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

    // Double buffer: emu writes shared under lock and GL copies it once to its upload buffer.
    struct SharedFrame {
        uint32_t texture = 0;
        int width = 0;
        int height = 0;
        GLsync producerFence = nullptr;
    };
    std::mutex frameMutex_;
    std::deque<SharedFrame> sharedFrames_;
    std::function<void(uint32_t, uintptr_t)> sharedFrameConsumedCallback_;
    std::vector<uint32_t> sharedTop_;
    std::vector<uint32_t> sharedBottom_;
    bool hasFrame_ = false;
    bool dirty_ = false;

    std::vector<uint32_t> glFrame_;
    bool glHasFrame_ = false;
    uint32_t lastSharedTexture_ = 0;
    int lastSharedWidth_ = 0;
    int lastSharedHeight_ = 0;
    std::atomic<bool> screenshotCaptureRequested_{false};
    bool screenshotCaptureReady_ = false;
    std::vector<int32_t> screenshotCapturePixels_;
    std::atomic<bool> resetRequested_{false};
};
