/*
    PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
    Modificado por PenguinDS (2026-12-12): presentacion GLES 3.0, filtro y quads dinamicos.

    This program is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.
*/

#include "gl_renderer.h"

#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstring>

#include "snods/Emulator.h"

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS-gl", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS-gl", __VA_ARGS__)

namespace {

constexpr int kW = snods::kScreenW;
constexpr int kH = snods::kScreenH;
constexpr size_t kScreenPixels = static_cast<size_t>(kW) * kH;
constexpr size_t kScreenBytes = kScreenPixels * sizeof(uint32_t);

// Coordenadas UV con medio texel de margen vertical en cada mitad para
// evitar sangrado entre pantalla superior (y=0..191) e inferior (y=192..383) con GL_LINEAR.
constexpr float kTopV0 = 0.5f / 384.0f;
constexpr float kTopV1 = 191.5f / 384.0f;
constexpr float kBotV0 = 192.5f / 384.0f;
constexpr float kBotV1 = 383.5f / 384.0f;

constexpr const char* kVertexShaderSrc = R"(#version 300 es
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 2) in float aLayer;
out vec2 vUv;
out float vLayer;
void main() {
    vUv = aUv;
    vLayer = aLayer;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

constexpr const char* kFragmentShaderSrc = R"(#version 300 es
precision mediump float;
precision lowp sampler2DArray;
in vec2 vUv;
in float vLayer;
uniform sampler2D uTex;
uniform sampler2DArray uSharedTex;
uniform bool uSharedMode;
uniform vec2 uSharedSize;
uniform float uPresentationScale;
out vec4 fragColor;
void main() {
    if (uSharedMode) {
        vec2 sampleUv = vec2(vUv.x, vUv.y * 2.0 - vLayer);
        if (uPresentationScale < 0.999) {
            vec2 scaledSize = uSharedSize * uPresentationScale;
            sampleUv = (floor(sampleUv * scaledSize) + 0.5) / scaledSize;
        }
        fragColor = texture(uSharedTex, vec3(sampleUv, vLayer));
    } else {
        vec2 sampleUv = vUv;
        if (uPresentationScale < 0.999) {
            vec2 scaledSize = vec2(256.0, 384.0) * uPresentationScale;
            sampleUv = (floor(vUv * scaledSize) + 0.5) / scaledSize;
        }
        vec4 c = texture(uTex, sampleUv);
        fragColor = vec4(c.b, c.g, c.r, 1.0);
    }
}
)";

GLuint CompileShader(GLenum type, const char* src) {
    GLuint shader = glCreateShader(type);
    if (!shader) return 0;
    glShaderSource(shader, 1, &src, nullptr);
    glCompileShader(shader);
    GLint compiled = 0;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (!compiled) {
        char logBuf[512];
        glGetShaderInfoLog(shader, sizeof(logBuf), nullptr, logBuf);
        LOGE("Shader compile failed: %s", logBuf);
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

void BuildVerticesFromNormRects(const std::array<float, 8>& r, float outVerts[60]) {
    auto ndcX = [](float nx) { return nx * 2.0f - 1.0f; };
    auto ndcY = [](float ny) { return 1.0f - ny * 2.0f; };

    const float tL = ndcX(r[0]);
    const float tT = ndcY(r[1]);
    const float tR = ndcX(r[2]);
    const float tB = ndcY(r[3]);

    const float bL = ndcX(r[4]);
    const float bT = ndcY(r[5]);
    const float bR = ndcX(r[6]);
    const float bB = ndcY(r[7]);

    const float verts[60] = {
        tL, tT, 0.0f, kTopV0, 0.0f,
        tL, tB, 0.0f, kTopV1, 0.0f,
        tR, tB, 1.0f, kTopV1, 0.0f,
        tL, tT, 0.0f, kTopV0, 0.0f,
        tR, tB, 1.0f, kTopV1, 0.0f,
        tR, tT, 1.0f, kTopV0, 0.0f,
        bL, bT, 0.0f, kBotV0, 1.0f,
        bL, bB, 0.0f, kBotV1, 1.0f,
        bR, bB, 1.0f, kBotV1, 1.0f,
        bL, bT, 0.0f, kBotV0, 1.0f,
        bR, bB, 1.0f, kBotV1, 1.0f,
        bR, bT, 1.0f, kBotV0, 1.0f,
    };
    std::memcpy(outVerts, verts, sizeof(verts));
}

} // namespace

GlRenderer::GlRenderer()
    : sharedTop_(kScreenPixels, 0xFF000000u),
      sharedBottom_(kScreenPixels, 0xFF000000u),
      glFrame_(kScreenPixels * 2, 0xFF000000u) {}

void GlRenderer::SubmitFrame(const uint32_t* top, const uint32_t* bottom) {
    if (!top || !bottom) return;
    std::lock_guard<std::mutex> lk(frameMutex_);
    std::memcpy(sharedTop_.data(), top, kScreenBytes);
    std::memcpy(sharedBottom_.data(), bottom, kScreenBytes);
    hasFrame_ = true;
    dirty_ = true;
}

bool GlRenderer::SubmitSharedFrame(uint32_t texture, int width, int height, uintptr_t producerFence) {
    if (!texture || width <= 0 || height <= 0 || !producerFence) return false;
    std::lock_guard<std::mutex> lk(frameMutex_);
    sharedFrames_.push_back({texture, width, height, reinterpret_cast<GLsync>(producerFence)});
    return true;
}

bool GlRenderer::CancelSharedFrame(uintptr_t producerFence) {
    std::lock_guard<std::mutex> lk(frameMutex_);
    const auto it = std::find_if(sharedFrames_.begin(), sharedFrames_.end(), [producerFence](const SharedFrame& frame) {
        return reinterpret_cast<uintptr_t>(frame.producerFence) == producerFence;
    });
    if (it == sharedFrames_.end()) return false;
    sharedFrames_.erase(it);
    return true;
}

void GlRenderer::SetSharedFrameConsumedCallback(std::function<void(uint32_t, uintptr_t)> callback) {
    std::lock_guard<std::mutex> lk(frameMutex_);
    sharedFrameConsumedCallback_ = std::move(callback);
}

void GlRenderer::ResetFrames() {
    std::lock_guard<std::mutex> lk(frameMutex_);
    sharedFrames_.clear();
    hasFrame_ = false;
    dirty_ = false;
    screenshotCaptureReady_ = false;
    screenshotCapturePixels_.clear();
    screenshotCaptureRequested_.store(false, std::memory_order_release);
    resetRequested_.store(true, std::memory_order_release);
}

bool GlRenderer::TryRequestRender() {
    return !renderRequestPending_.exchange(true, std::memory_order_acq_rel);
}

void GlRenderer::ClearRenderRequest() {
    renderRequestPending_.store(false, std::memory_order_release);
}

void GlRenderer::SetFilterLinear(bool linear) {
    filterLinear_.store(linear, std::memory_order_release);
}

void GlRenderer::SetPresentationScale(float scale) {
    presentationScale_.store(std::clamp(scale, 0.75f, 1.0f), std::memory_order_release);
}

void GlRenderer::SetScreenRects(
    float topL, float topT, float topR, float topB,
    float botL, float botT, float botR, float botB
) {
    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        screenNormRects_ = {topL, topT, topR, topB, botL, botT, botR, botB};
        useScreenTransforms_ = false;
    }
    geomDirty_.store(true, std::memory_order_release);
}

void GlRenderer::SetScreenTransforms(const float* packedTransforms, int length) {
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

    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        packedTransforms_.fill(0.0f);
        std::copy(packedTransforms, packedTransforms + 1 + count * 7, packedTransforms_.begin());
        screenTransformCount_ = count;
        useScreenTransforms_ = true;
    }
    geomDirty_.store(true, std::memory_order_release);
}

void GlRenderer::BuildScreenVertices(float outVerts[90]) const {
    if (!useScreenTransforms_) {
        BuildVerticesFromNormRects(screenNormRects_, outVerts);
        std::fill(outVerts + 60, outVerts + 90, 0.0f);
        return;
    }
    if (viewWidth_ <= 0 || viewHeight_ <= 0) {
        std::fill(outVerts, outVerts + 90, 0.0f);
        return;
    }

    constexpr float sourceX[6] = {0.0f, 0.0f, 256.0f, 0.0f, 256.0f, 256.0f};
    constexpr float sourceY[6] = {0.0f, 192.0f, 192.0f, 0.0f, 192.0f, 0.0f};
    for (int screen = 0; screen < screenTransformCount_; ++screen) {
        const int base = 1 + screen * 7;
        const int kind = static_cast<int>(packedTransforms_[base]);
        const float* matrix = packedTransforms_.data() + base + 1;
        const float v0 = kind == 0 ? kTopV0 : kBotV0;
        const float v1 = kind == 0 ? kTopV1 : kBotV1;
        for (int vertex = 0; vertex < 6; ++vertex) {
            const float srcX = sourceX[vertex];
            const float srcY = sourceY[vertex];
            const float x = srcX * matrix[0] + srcY * matrix[2] + matrix[4];
            const float y = srcX * matrix[1] + srcY * matrix[3] + matrix[5];
            const float u = srcX / 256.0f;
            const float v = v0 + (srcY / 192.0f) * (v1 - v0);
            const int output = screen * 30 + vertex * 5;
            outVerts[output] = (x / viewWidth_) * 2.0f - 1.0f;
            outVerts[output + 1] = 1.0f - (y / viewHeight_) * 2.0f;
            outVerts[output + 2] = u;
            outVerts[output + 3] = v;
            outVerts[output + 4] = static_cast<float>(kind);
        }
    }
    std::fill(outVerts + screenTransformCount_ * 30, outVerts + 90, 0.0f);
}

bool GlRenderer::CaptureStackedArgb(std::vector<int32_t>& outPixels) {
    std::lock_guard<std::mutex> lk(frameMutex_);
    if (!hasFrame_ || sharedTop_.size() != kScreenPixels || sharedBottom_.size() != kScreenPixels) {
        return false;
    }
    outPixels.resize(kScreenPixels * 2);
    for (size_t i = 0; i < kScreenPixels; ++i) {
        outPixels[i] = static_cast<int32_t>((sharedTop_[i] & 0x00FFFFFFu) | 0xFF000000u);
    }
    for (size_t i = 0; i < kScreenPixels; ++i) {
        outPixels[kScreenPixels + i] = static_cast<int32_t>((sharedBottom_[i] & 0x00FFFFFFu) | 0xFF000000u);
    }
    return true;
}

void GlRenderer::RequestScreenshotCapture() {
    screenshotCaptureRequested_.store(true, std::memory_order_release);
}

bool GlRenderer::TakeScreenshotCapture(std::vector<int32_t>& outPixels) {
    std::lock_guard<std::mutex> lk(frameMutex_);
    if (!screenshotCaptureReady_) return false;
    outPixels = std::move(screenshotCapturePixels_);
    screenshotCapturePixels_.clear();
    screenshotCaptureReady_ = false;
    return true;
}

bool GlRenderer::CaptureSharedTexture(
    uint32_t texture, int width, int height, std::vector<int32_t>& outPixels) {
    if (!captureFramebuffer_ || !texture || width < kW || height < kH ||
        width % kW != 0 || height % kH != 0) return false;

    const int scaleX = width / kW;
    const int scaleY = height / kH;
    std::vector<uint8_t> pixels(static_cast<size_t>(width) * height * 4);
    outPixels.resize(kScreenPixels * 2);
    glBindFramebuffer(GL_READ_FRAMEBUFFER, captureFramebuffer_);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    for (int layer = 0; layer < 2; ++layer) {
        glFramebufferTextureLayer(
            GL_READ_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, texture, 0, layer);
        if (glCheckFramebufferStatus(GL_READ_FRAMEBUFFER) != GL_FRAMEBUFFER_COMPLETE) {
            glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
            outPixels.clear();
            return false;
        }
        glReadPixels(0, 0, width, height, GL_RGBA, GL_UNSIGNED_BYTE, pixels.data());
        for (int y = 0; y < kH; ++y) {
            const int sourceY = y * scaleY + scaleY / 2;
            for (int x = 0; x < kW; ++x) {
                const int sourceX = x * scaleX + scaleX / 2;
                const uint8_t* pixel = &pixels[
                    (static_cast<size_t>(sourceY) * width + sourceX) * 4];
                outPixels[static_cast<size_t>(layer) * kScreenPixels + y * kW + x] =
                    static_cast<int32_t>(0xFF000000u | (static_cast<uint32_t>(pixel[0]) << 16) |
                                         (static_cast<uint32_t>(pixel[1]) << 8) | pixel[2]);
            }
        }
    }
    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    return true;
}

void GlRenderer::ApplyTextureFilter(bool linear) {
    if (!texture_) return;
    const GLint mode = linear ? GL_LINEAR : GL_NEAREST;
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mode);
    appliedFilterLinear_ = linear;
}

bool GlRenderer::CreateProgram() {
    GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShaderSrc);
    GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kFragmentShaderSrc);
    if (!vs || !fs) {
        if (vs) glDeleteShader(vs);
        if (fs) glDeleteShader(fs);
        return false;
    }

    GLuint prog = glCreateProgram();
    glAttachShader(prog, vs);
    glAttachShader(prog, fs);
    glLinkProgram(prog);
    glDeleteShader(vs);
    glDeleteShader(fs);

    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (!linked) {
        char logBuf[512];
        glGetProgramInfoLog(prog, sizeof(logBuf), nullptr, logBuf);
        LOGE("Program link failed: %s", logBuf);
        glDeleteProgram(prog);
        return false;
    }

    program_ = prog;
    texUniform_ = glGetUniformLocation(program_, "uTex");
    sharedTexUniform_ = glGetUniformLocation(program_, "uSharedTex");
    sharedModeUniform_ = glGetUniformLocation(program_, "uSharedMode");
    sharedSizeUniform_ = glGetUniformLocation(program_, "uSharedSize");
    presentationScaleUniform_ = glGetUniformLocation(program_, "uPresentationScale");
    return true;
}

void GlRenderer::CreateGeometry() {
    float vertices[90];
    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        BuildScreenVertices(vertices);
    }
    geomDirty_.store(false, std::memory_order_release);

    glGenVertexArrays(1, &vao_);
    glGenBuffers(1, &vbo_);
    glBindVertexArray(vao_);
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferData(GL_ARRAY_BUFFER, sizeof(vertices), vertices, GL_DYNAMIC_DRAW);

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));
    glEnableVertexAttribArray(2);
    glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 5 * sizeof(float), reinterpret_cast<void*>(4 * sizeof(float)));

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void GlRenderer::UploadScreenGeometryIfDirty() {
    if (!geomDirty_.exchange(false, std::memory_order_acquire) || !vbo_) return;
    float vertices[90];
    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        BuildScreenVertices(vertices);
    }
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void GlRenderer::CreateTexture() {
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    const bool linear = filterLinear_.load(std::memory_order_acquire);
    const GLint mode = linear ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mode);
    appliedFilterLinear_ = linear;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    glTexStorage2D(GL_TEXTURE_2D, 1, GL_RGBA8, kW, kH * 2);
    glBindTexture(GL_TEXTURE_2D, 0);
}

void GlRenderer::OnSurfaceCreated() {
    // El contexto EGL anterior ya no existe cuando onSurfaceCreated vuelve a llamarse.
    program_ = 0;
    vao_ = 0;
    vbo_ = 0;
    texture_ = 0;
    captureFramebuffer_ = 0;
    lastSharedTexture_ = 0;
    lastSharedWidth_ = 0;
    lastSharedHeight_ = 0;
    texUniform_ = -1;
    sharedTexUniform_ = -1;
    sharedModeUniform_ = -1;
    sharedSizeUniform_ = -1;
    presentationScaleUniform_ = -1;

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    if (!CreateProgram()) return;
    CreateGeometry();
    CreateTexture();
    glGenFramebuffers(1, &captureFramebuffer_);

    // Si ya habia un frame listo antes de recrear el contexto, forzamos re-subida.
    {
        std::lock_guard<std::mutex> lk(frameMutex_);
        if (hasFrame_) dirty_ = true;
    }

    LOGI("GLES 3.0 initialized: renderer=%s | version=%s",
         glGetString(GL_RENDERER), glGetString(GL_VERSION));
}

void GlRenderer::OnSurfaceChanged(int width, int height) {
    viewWidth_ = width;
    viewHeight_ = height;
    geomDirty_.store(true, std::memory_order_release);
    glViewport(0, 0, width, height);
}

int64_t GlRenderer::OnDrawFrame(bool allowLastFrameCapture) {
    using namespace std::chrono;
    const auto t0 = steady_clock::now();
    ClearRenderRequest();

    if (resetRequested_.exchange(false, std::memory_order_acquire)) {
        glHasFrame_ = false;
        lastSharedTexture_ = 0;
    }

    std::deque<SharedFrame> frames;
    std::function<void(uint32_t, uintptr_t)> consumedCallback;
    bool needUpload = false;
    {
        std::lock_guard<std::mutex> lk(frameMutex_);
        frames.swap(sharedFrames_);
        consumedCallback = sharedFrameConsumedCallback_;
        if (hasFrame_) {
            glHasFrame_ = true;
            if (dirty_) {
                std::memcpy(glFrame_.data(), sharedTop_.data(), kScreenBytes);
                std::memcpy(glFrame_.data() + kScreenPixels, sharedBottom_.data(), kScreenBytes);
                dirty_ = false;
                needUpload = true;
            }
        }
    }

    glClear(GL_COLOR_BUFFER_BIT);
    const bool captureRequested = screenshotCaptureRequested_.load(std::memory_order_acquire);
    if (frames.empty() && !glHasFrame_ && captureRequested && allowLastFrameCapture && lastSharedTexture_) {
        std::vector<int32_t> pixels;
        CaptureSharedTexture(lastSharedTexture_, lastSharedWidth_, lastSharedHeight_, pixels);
        {
            std::lock_guard<std::mutex> lk(frameMutex_);
            screenshotCapturePixels_ = std::move(pixels);
            screenshotCaptureReady_ = true;
        }
        screenshotCaptureRequested_.store(false, std::memory_order_release);
    }

    if (frames.empty() && (!glHasFrame_ || !program_ || !vao_ || !texture_)) {
        return 0;
    }

    if (!program_ || !vao_ || !texture_) {
        for (const SharedFrame& frame : frames) {
            glWaitSync(frame.producerFence, 0, GL_TIMEOUT_IGNORED);
            if (consumedCallback) consumedCallback(frame.texture, 0);
        }
        return 0;
    }

    UploadScreenGeometryIfDirty();
    const bool desiredLinear = filterLinear_.load(std::memory_order_acquire);
    if (desiredLinear != appliedFilterLinear_) ApplyTextureFilter(desiredLinear);
    const float presentationScale = presentationScale_.load(std::memory_order_acquire);
    int vertexCount = 12;
    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        if (useScreenTransforms_) vertexCount = screenTransformCount_ * 6;
    }

    auto draw = [&](bool shared, uint32_t sharedTexture, int width, int height) {
        glUseProgram(program_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D_ARRAY, shared ? sharedTexture : 0);
        glUniform1i(texUniform_, 0);
        glUniform1i(sharedTexUniform_, 1);
        glUniform1i(sharedModeUniform_, shared ? GL_TRUE : GL_FALSE);
        glUniform2f(sharedSizeUniform_, static_cast<float>(width), static_cast<float>(height));
        glUniform1f(presentationScaleUniform_, presentationScale);
        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLES, 0, vertexCount);
        glBindVertexArray(0);
    };

    if (!frames.empty()) {
        for (size_t index = 0; index < frames.size(); ++index) {
            const SharedFrame& frame = frames[index];
            glWaitSync(frame.producerFence, 0, GL_TIMEOUT_IGNORED);
            draw(true, frame.texture, frame.width, frame.height);
            lastSharedTexture_ = frame.texture;
            lastSharedWidth_ = frame.width;
            lastSharedHeight_ = frame.height;
            if (index + 1 == frames.size() &&
                screenshotCaptureRequested_.exchange(false, std::memory_order_acq_rel)) {
                std::vector<int32_t> pixels;
                CaptureSharedTexture(frame.texture, frame.width, frame.height, pixels);
                std::lock_guard<std::mutex> lk(frameMutex_);
                screenshotCapturePixels_ = std::move(pixels);
                screenshotCaptureReady_ = true;
            }
            GLsync consumerFence = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
            if (!consumerFence) {
                glFinish();
                if (consumedCallback) consumedCallback(frame.texture, 0);
            } else {
                glFlush();
                if (consumedCallback) {
                    consumedCallback(frame.texture, reinterpret_cast<uintptr_t>(consumerFence));
                } else {
                    glDeleteSync(consumerFence);
                }
            }
        }
    } else {
        if (needUpload) {
            glActiveTexture(GL_TEXTURE0);
            glBindTexture(GL_TEXTURE_2D, texture_);
            glTexSubImage2D(
                GL_TEXTURE_2D, 0, 0, 0, kW, kH * 2,
                GL_RGBA, GL_UNSIGNED_BYTE, glFrame_.data());
        }
        draw(false, 0, kW, kH * 2);
    }

    const auto t1 = steady_clock::now();
    return duration_cast<nanoseconds>(t1 - t0).count();
}
