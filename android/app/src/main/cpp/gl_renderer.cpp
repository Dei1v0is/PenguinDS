/*
    PenguinDS - capa propia sobre el nucleo de melonDS (GPLv3).
    Modificado por PenguinDS (2026-12-12): presentacion GLES 3.0, filtro y quads dinamicos.
    Modificado por PenguinDS (2026-12-17): subida directa sin doble copia y sin ruta EGL muerta.

    This program is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.
*/

#include "gl_renderer.h"

#include <GLES2/gl2ext.h>
#include <android/log.h>
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#include "penguinds/Emulator.h"

#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "PenguinDS-gl", __VA_ARGS__)
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO,  "PenguinDS-gl", __VA_ARGS__)

namespace {

constexpr int kW = penguinds::kScreenW;
constexpr int kH = penguinds::kScreenH;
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
out vec2 vUv;
void main() {
    vUv = aUv;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

// El framebuffer de melonDS es BGRA (byte0=B, byte1=G, byte2=R); la textura se
// sube como GL_RGBA, asi que el shader intercambia R/B al presentar.
constexpr const char* kFragmentShaderSrc = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
out vec4 fragColor;
void main() {
    vec4 c = texture(uTex, vUv);
    fragColor = vec4(c.b, c.g, c.r, 1.0);
}
)";

// Modo de bajo ancho de banda (RGB565): el empaquetado ya intercambia R/B en CPU.
constexpr const char* kFragmentShader565Src = R"(#version 300 es
precision mediump float;
in vec2 vUv;
uniform sampler2D uTex;
out vec4 fragColor;
void main() {
    fragColor = vec4(texture(uTex, vUv).rgb, 1.0);
}
)";

// Textura externa OES (SurfaceTexture del decoder H.264). Nuestros quads usan V de arriba
// hacia abajo (0=arriba, 1=abajo), mientras que la matriz de SurfaceTexture asume V de
// OpenGL (0=abajo, 1=arriba); invertimos aUv.y antes de aplicar uTexMatrix.
constexpr const char* kOesVertexShaderSrc = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
uniform mat4 uTexMatrix;
out vec2 vUv;
void main() {
    vUv = (uTexMatrix * vec4(aUv.x, 1.0 - aUv.y, 0.0, 1.0)).xy;
    gl_Position = vec4(aPos, 0.0, 1.0);
}
)";

constexpr const char* kOesFragmentShaderSrc = R"(#version 300 es
#extension GL_OES_EGL_image_external_essl3 : require
precision mediump float;
uniform samplerExternalOES uTex;
in vec2 vUv;
out vec4 fragColor;
void main() {
    fragColor = texture(uTex, vUv);
}
)";

constexpr uint32_t kShaderCacheMagic = 0x50445331u; // "PDS1"
constexpr uint32_t kShaderCacheVersion = 1u;
constexpr size_t kMaxProgramBinaryBytes = 4u * 1024u * 1024u;
constexpr uint64_t kMaxShaderCacheDirBytes = 16u * 1024u * 1024u;

uint16_t PackBgraToRgb565(uint32_t bgra) noexcept {
    // Little endian BGRA: byte0=B, byte1=G, byte2=R. GL_RGB565 espera R en bits 11..15.
    const uint32_t b = bgra & 0xFFu;
    const uint32_t g = (bgra >> 8) & 0xFFu;
    const uint32_t r = (bgra >> 16) & 0xFFu;
    return static_cast<uint16_t>(((r & 0xF8u) << 8) | ((g & 0xFCu) << 3) | (b >> 3));
}

void PackBgraToRgb565Span(const uint32_t* src, uint16_t* dst, size_t count) noexcept {
    size_t i = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    for (; i + 8 <= count; i += 8) {
        const uint8x8x4_t p = vld4_u8(reinterpret_cast<const uint8_t*>(src + i));
        const uint16x8_t r = vshll_n_u8(p.val[2], 8);
        const uint16x8_t g = vshll_n_u8(p.val[1], 8);
        const uint16x8_t b = vshll_n_u8(p.val[0], 8);
        uint16x8_t out = vsriq_n_u16(r, g, 5);
        out = vsriq_n_u16(out, b, 11);
        vst1q_u16(dst + i, out);
    }
#endif
    for (; i < count; ++i) {
        dst[i] = PackBgraToRgb565(src[i]);
    }
}

int32_t UnpackRgb565ToArgb(uint16_t p) noexcept {
    const uint32_t r5 = (p >> 11) & 0x1Fu;
    const uint32_t g6 = (p >> 5) & 0x3Fu;
    const uint32_t b5 = p & 0x1Fu;
    const uint32_t r = (r5 << 3) | (r5 >> 2);
    const uint32_t g = (g6 << 2) | (g6 >> 4);
    const uint32_t b = (b5 << 3) | (b5 >> 2);
    return static_cast<int32_t>(0xFF000000u | (r << 16) | (g << 8) | b);
}

struct ShaderCacheHeader {
    uint32_t magic;
    uint32_t version;
    uint32_t binaryFormat;
    uint32_t payloadSize;
    uint64_t sourceHash;
    uint64_t metaHash;
    uint64_t payloadHash;
};

uint64_t Fnv1a64Update(uint64_t hash, const void* data, size_t size) noexcept {
    const auto* bytes = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) {
        hash ^= bytes[i];
        hash *= 1099511628211ULL;
    }
    return hash;
}

uint64_t Fnv1a64CString(uint64_t hash, const char* text) noexcept {
    const char* safe = text ? text : "";
    const size_t len = std::strlen(safe);
    hash = Fnv1a64Update(hash, safe, len);
    const uint8_t sep = 0;
    return Fnv1a64Update(hash, &sep, 1);
}

uint64_t ComputeShaderSourceHash(const std::string& appVersion,
                                 const char* vertexSrc,
                                 const char* fragmentSrc) noexcept {
    uint64_t h = 14695981039346656037ULL;
    h = Fnv1a64CString(h, appVersion.c_str());
    h = Fnv1a64CString(h, vertexSrc);
    h = Fnv1a64CString(h, fragmentSrc);
    return h;
}

uint64_t ComputeGlMetadataHash() noexcept {
    uint64_t h = 14695981039346656037ULL;
    h = Fnv1a64CString(h, reinterpret_cast<const char*>(glGetString(GL_VENDOR)));
    h = Fnv1a64CString(h, reinterpret_cast<const char*>(glGetString(GL_RENDERER)));
    h = Fnv1a64CString(h, reinterpret_cast<const char*>(glGetString(GL_VERSION)));
    h = Fnv1a64CString(h, reinterpret_cast<const char*>(glGetString(GL_SHADING_LANGUAGE_VERSION)));
    return h;
}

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

void BuildVerticesFromNormRects(const std::array<float, 8>& r, float outVerts[72]) {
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

    const float verts[48] = {
        tL, tT, 0.0f, kTopV0,
        tL, tB, 0.0f, kTopV1,
        tR, tB, 1.0f, kTopV1,
        tL, tT, 0.0f, kTopV0,
        tR, tB, 1.0f, kTopV1,
        tR, tT, 1.0f, kTopV0,
        bL, bT, 0.0f, kBotV0,
        bL, bB, 0.0f, kBotV1,
        bR, bB, 1.0f, kBotV1,
        bL, bT, 0.0f, kBotV0,
        bR, bB, 1.0f, kBotV1,
        bR, bT, 1.0f, kBotV0,
    };
    std::memcpy(outVerts, verts, sizeof(verts));
}

} // namespace

GlRenderer::GlRenderer() = default;

void GlRenderer::SubmitFrame(const uint32_t* top, const uint32_t* bottom) {
    SubmitFrameSized(top, bottom, kW, kH);
}

void GlRenderer::SubmitFrameSized(const uint32_t* top, const uint32_t* bottom, int width, int height) {
    if (!top || !bottom || width <= 0 || height <= 0) return;
    const size_t pixels = static_cast<size_t>(width) * static_cast<size_t>(height);
    const size_t bytes = pixels * sizeof(uint32_t);
    const bool use565 = lowBandwidthRgb565_.load(std::memory_order_acquire) && width == kW && height == kH;
    if (use565) {
        if (stagingFrame565_.size() != pixels * 2) {
            stagingFrame565_.resize(pixels * 2);
        }
        uint16_t* dst = stagingFrame565_.data();
        PackBgraToRgb565Span(top, dst, pixels);
        PackBgraToRgb565Span(bottom, dst + pixels, pixels);
        std::lock_guard<std::mutex> lk(frameMutex_);
        stagingFrame565_.swap(pendingFrame565_);
        pendingIs565_ = true;
        pendingW_ = width;
        pendingH_ = height;
        hasFrame_.store(true, std::memory_order_release);
        hasPending_ = true;
        needUpload_ = true;
    } else {
        if (stagingFrame_.size() != pixels * 2) {
            stagingFrame_.resize(pixels * 2);
        }
        std::memcpy(stagingFrame_.data(), top, bytes);
        std::memcpy(stagingFrame_.data() + pixels, bottom, bytes);
        std::lock_guard<std::mutex> lk(frameMutex_);
        stagingFrame_.swap(pendingFrame_);
        pendingIs565_ = false;
        pendingW_ = width;
        pendingH_ = height;
        hasFrame_.store(true, std::memory_order_release);
        hasPending_ = true;
        needUpload_ = true;
    }
}

void GlRenderer::SubmitFrameRgb565(const uint8_t* frame565) {
    if (!frame565) return;
    if (stagingFrame565_.size() != kScreenPixels * 2) {
        stagingFrame565_.resize(kScreenPixels * 2);
    }
    std::memcpy(stagingFrame565_.data(), frame565, kScreenPixels * 2 * sizeof(uint16_t));
    std::lock_guard<std::mutex> lk(frameMutex_);
    stagingFrame565_.swap(pendingFrame565_);
    pendingIs565_ = true;
    pendingW_ = kW;
    pendingH_ = kH;
    hasFrame_.store(true, std::memory_order_release);
    hasPending_ = true;
    needUpload_ = true;
}

std::string GlRenderer::GetGpuRendererName() const {
    std::lock_guard<std::mutex> lk(gpuInfoMutex_);
    return gpuRendererName_;
}

std::string GlRenderer::GetGpuVendorName() const {
    std::lock_guard<std::mutex> lk(gpuInfoMutex_);
    return gpuVendorName_;
}

std::string GlRenderer::GetGlVersionString() const {
    std::lock_guard<std::mutex> lk(gpuInfoMutex_);
    return glVersionString_;
}

std::string GlRenderer::GetGlExtensionsSummary() const {
    std::lock_guard<std::mutex> lk(gpuInfoMutex_);
    return glExtensionsSummary_;
}

GlStatsSnapshot GlRenderer::GetStats() const noexcept {
    GlStatsSnapshot s{};
    s.drawCalls = statDrawCalls_.load(std::memory_order_relaxed);
    s.texUploads = statTexUploads_.load(std::memory_order_relaxed);
    s.shaderCompiles = statShaderCompiles_.load(std::memory_order_relaxed);
    s.shaderFailures = statShaderFailures_.load(std::memory_order_relaxed);
    s.shaderCacheHits = statShaderCacheHits_.load(std::memory_order_relaxed);
    s.shaderCacheMisses = statShaderCacheMisses_.load(std::memory_order_relaxed);
    s.glErrors = statGlErrors_.load(std::memory_order_relaxed);
    s.estTextureBytes = statEstTextureBytes_.load(std::memory_order_relaxed);
    s.estFboBytes = 0;
    return s;
}

void GlRenderer::RecordGlErrors(const char* stage) noexcept {
    for (int i = 0; i < 4; ++i) {
        const GLenum err = glGetError();
        if (err == GL_NO_ERROR) break;
        statGlErrors_.fetch_add(1, std::memory_order_relaxed);
        LOGE("%s glError=0x%X", stage, err);
    }
}

void GlRenderer::SetLowBandwidthRgb565(bool enabled) {
    lowBandwidthRgb565_.store(enabled, std::memory_order_release);
}

void GlRenderer::ResetFrames() {
    std::lock_guard<std::mutex> lk(frameMutex_);
    hasFrame_.store(false, std::memory_order_release);
    hasPending_ = false;
    needUpload_ = false;
    pendingFrame_.clear();
    pendingFrame565_.clear();
    uploadFrame_.clear();
    uploadFrame565_.clear();
    pendingW_ = 0;
    pendingH_ = 0;
    uploadW_ = 0;
    uploadH_ = 0;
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

bool GlRenderer::HasFrame() const noexcept {
    return hasFrame_.load(std::memory_order_acquire);
}

void GlRenderer::SetFilterLinear(bool linear) {
    filterLinear_.store(linear, std::memory_order_release);
}

void GlRenderer::SetShaderCacheInfo(const std::string& cacheDir, const std::string& appVersion) {
    {
        std::lock_guard<std::mutex> lk(shaderCacheMutex_);
        shaderCacheDir_ = cacheDir;
        shaderCacheVersion_ = appVersion;
    }
    shaderCacheInfoSet_.store(!cacheDir.empty(), std::memory_order_release);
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

void GlRenderer::SetScreenTransforms(const float* packedTransforms, int length,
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

    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        packedTransforms_.fill(0.0f);
        std::copy(packedTransforms, packedTransforms + 1 + count * 7, packedTransforms_.begin());
        screenTransformCount_ = count;
        transformBaseW_ = baseWidth > 0 ? baseWidth : 0;
        transformBaseH_ = baseHeight > 0 ? baseHeight : 0;
        useScreenTransforms_ = true;
    }
    geomDirty_.store(true, std::memory_order_release);
}

void GlRenderer::BuildScreenVertices(float outVerts[72]) const {
    if (!useScreenTransforms_) {
        BuildVerticesFromNormRects(screenNormRects_, outVerts);
        std::fill(outVerts + 48, outVerts + 72, 0.0f);
        return;
    }
    // Usa la resolucion base con la que se calcularon las matrices para evitar estiramientos
    // o recortes durante la ventana transitoria entre onSurfaceChanged() y onLayout() al rotar.
    const int baseW = transformBaseW_ > 0 ? transformBaseW_ : viewWidth_.load(std::memory_order_relaxed);
    const int baseH = transformBaseH_ > 0 ? transformBaseH_ : viewHeight_.load(std::memory_order_relaxed);
    if (baseW <= 0 || baseH <= 0) {
        std::fill(outVerts, outVerts + 72, 0.0f);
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
            const int output = screen * 24 + vertex * 4;
            outVerts[output] = (x / static_cast<float>(baseW)) * 2.0f - 1.0f;
            outVerts[output + 1] = 1.0f - (y / static_cast<float>(baseH)) * 2.0f;
            outVerts[output + 2] = u;
            outVerts[output + 3] = v;
        }
    }
    std::fill(outVerts + screenTransformCount_ * 24, outVerts + 72, 0.0f);
}

bool GlRenderer::CaptureStackedArgb(std::vector<int32_t>& outPixels) {
    std::lock_guard<std::mutex> lk(frameMutex_);
    if (!hasFrame_) return false;
    // Si hay un frame pendiente aun no presentado, ese es el mas reciente;
    // si no, el ultimo subido sigue siendo el ultimo frame completo.
    const bool use565 = hasPending_ ? pendingIs565_ : uploadIs565_;
    if (use565) {
        const std::vector<uint16_t>& src = hasPending_ ? pendingFrame565_ : uploadFrame565_;
        if (src.size() != kScreenPixels * 2) return false;
        outPixels.resize(kScreenPixels * 2);
        for (size_t i = 0; i < kScreenPixels * 2; ++i) {
            outPixels[i] = UnpackRgb565ToArgb(src[i]);
        }
        return true;
    }
    const std::vector<uint32_t>& src = hasPending_ ? pendingFrame_ : uploadFrame_;
    const int srcW = hasPending_ ? pendingW_ : uploadW_;
    const int srcH = hasPending_ ? pendingH_ : uploadH_;
    const size_t srcPixels = static_cast<size_t>(srcW) * static_cast<size_t>(srcH);
    if (srcW <= 0 || srcH <= 0 || src.size() != srcPixels * 2) {
        return false;
    }
    outPixels.resize(kScreenPixels * 2);
    if (srcW == kW && srcH == kH) {
        for (size_t i = 0; i < kScreenPixels * 2; ++i) {
            outPixels[i] = static_cast<int32_t>((src[i] & 0x00FFFFFFu) | 0xFF000000u);
        }
    } else {
        for (int half = 0; half < 2; ++half) {
            const uint32_t* sPlane = src.data() + static_cast<size_t>(half) * srcPixels;
            int32_t* dPlane = outPixels.data() + static_cast<size_t>(half) * kScreenPixels;
            for (int y = 0; y < kH; ++y) {
                const int sy = y * srcH / kH;
                for (int x = 0; x < kW; ++x) {
                    const int sx = x * srcW / kW;
                    dPlane[y * kW + x] = static_cast<int32_t>(
                        (sPlane[sy * srcW + sx] & 0x00FFFFFFu) | 0xFF000000u);
                }
            }
        }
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

void GlRenderer::ApplyTextureFilter(bool linear) {
    if (!texture_) return;
    const GLint mode = linear ? GL_LINEAR : GL_NEAREST;
    glBindTexture(GL_TEXTURE_2D, texture_);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mode);
    appliedFilterLinear_ = linear;
}

bool GlRenderer::IsBinaryFormatSupported(GLenum format) const noexcept {
    const GLint target = static_cast<GLint>(format);
    for (GLint supported : supportedBinaryFormats_) {
        if (supported == target) return true;
    }
    return false;
}

bool GlRenderer::TryLoadProgramBinary(
    GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath
) {
    if (cachePath.empty() || supportedBinaryFormats_.empty()) return false;
    FILE* f = std::fopen(cachePath.c_str(), "rb");
    if (!f) return false;

    ShaderCacheHeader header{};
    if (std::fread(&header, sizeof(header), 1, f) != 1 ||
        header.magic != kShaderCacheMagic ||
        header.version != kShaderCacheVersion ||
        header.sourceHash != sourceHash ||
        header.metaHash != metaHash ||
        header.payloadSize == 0 ||
        header.payloadSize > kMaxProgramBinaryBytes ||
        !IsBinaryFormatSupported(static_cast<GLenum>(header.binaryFormat))) {
        std::fclose(f);
        ::unlink(cachePath.c_str());
        return false;
    }

    std::vector<uint8_t> binary(header.payloadSize);
    const size_t readBytes = std::fread(binary.data(), 1, binary.size(), f);
    std::fclose(f);
    if (readBytes != binary.size()) {
        ::unlink(cachePath.c_str());
        return false;
    }

    const uint64_t actualHash = Fnv1a64Update(14695981039346656037ULL, binary.data(), binary.size());
    if (actualHash != header.payloadHash) {
        ::unlink(cachePath.c_str());
        return false;
    }

    glProgramBinary(prog, static_cast<GLenum>(header.binaryFormat),
                    binary.data(), static_cast<GLsizei>(binary.size()));
    GLint linked = 0;
    glGetProgramiv(prog, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        ::unlink(cachePath.c_str());
        return false;
    }
    return true;
}

bool GlRenderer::SaveProgramBinary(
    GLuint prog, uint64_t sourceHash, uint64_t metaHash, const std::string& cachePath
) {
    if (cachePath.empty() || !prog) return false;
    GLint binLength = 0;
    glGetProgramiv(prog, GL_PROGRAM_BINARY_LENGTH, &binLength);
    if (binLength <= 0 || static_cast<size_t>(binLength) > kMaxProgramBinaryBytes) return false;

    std::vector<uint8_t> binary(static_cast<size_t>(binLength));
    GLsizei written = 0;
    GLenum format = 0;
    glGetProgramBinary(prog, binLength, &written, &format, binary.data());
    if (written <= 0 || static_cast<size_t>(written) > binary.size()) return false;
    binary.resize(static_cast<size_t>(written));

    ShaderCacheHeader header{};
    header.magic = kShaderCacheMagic;
    header.version = kShaderCacheVersion;
    header.binaryFormat = static_cast<uint32_t>(format);
    header.payloadSize = static_cast<uint32_t>(binary.size());
    header.sourceHash = sourceHash;
    header.metaHash = metaHash;
    header.payloadHash = Fnv1a64Update(14695981039346656037ULL, binary.data(), binary.size());

    const std::string tempPath = cachePath + ".tmp";
    FILE* f = std::fopen(tempPath.c_str(), "wb");
    if (!f) return false;
    const bool writeOk =
        std::fwrite(&header, sizeof(header), 1, f) == 1 &&
        std::fwrite(binary.data(), 1, binary.size(), f) == binary.size() &&
        std::fflush(f) == 0 &&
        ::fsync(::fileno(f)) == 0;
    const bool closeOk = std::fclose(f) == 0;
    if (!writeOk || !closeOk || std::rename(tempPath.c_str(), cachePath.c_str()) != 0) {
        ::unlink(tempPath.c_str());
        return false;
    }
    return true;
}

void GlRenderer::PruneShaderCacheDir(const std::string& cacheDir) {
    if (cacheDir.empty()) return;
    DIR* dir = ::opendir(cacheDir.c_str());
    if (!dir) return;
    struct Entry {
        std::string path;
        uint64_t size;
        time_t mtime;
    };
    std::vector<Entry> entries;
    uint64_t totalBytes = 0;
    while (struct dirent* ent = ::readdir(dir)) {
        if (ent->d_name[0] == '.') continue;
        const std::string name = ent->d_name;
        const std::string full = cacheDir + "/" + name;
        if (name.size() > 4 && name.compare(name.size() - 4, 4, ".tmp") == 0) {
            ::unlink(full.c_str());
            continue;
        }
        struct stat st{};
        if (::stat(full.c_str(), &st) != 0 || !S_ISREG(st.st_mode)) continue;
        const uint64_t sz = static_cast<uint64_t>(st.st_size > 0 ? st.st_size : 0);
        entries.push_back({full, sz, st.st_mtime});
        totalBytes += sz;
    }
    ::closedir(dir);
    if (totalBytes <= kMaxShaderCacheDirBytes) return;
    std::sort(entries.begin(), entries.end(), [](const Entry& a, const Entry& b) {
        return a.mtime < b.mtime;
    });
    for (const auto& e : entries) {
        if (totalBytes <= kMaxShaderCacheDirBytes) break;
        if (::unlink(e.path.c_str()) == 0) {
            totalBytes = totalBytes >= e.size ? totalBytes - e.size : 0;
        }
    }
}

bool GlRenderer::CreateOesProgram(GLuint& outProgram, GLint& outTexMatrixLoc, bool& outSavedToCache) {
    std::string cacheDir;
    std::string appVersion;
    {
        std::lock_guard<std::mutex> lk(shaderCacheMutex_);
        cacheDir = shaderCacheDir_;
        appVersion = shaderCacheVersion_;
    }
    const bool binarySupported = !supportedBinaryFormats_.empty();
    std::string cachePath;
    if (binarySupported && !cacheDir.empty()) {
        ::mkdir(cacheDir.c_str(), 0700);
        cachePath = cacheDir + "/present_program_oes_v1.bin";
    }
    const uint64_t sourceHash = ComputeShaderSourceHash(appVersion, kOesVertexShaderSrc, kOesFragmentShaderSrc);

    GLuint prog = glCreateProgram();
    if (!prog) {
        statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    bool loadedFromCache = false;
    if (binarySupported && !cachePath.empty()) {
        loadedFromCache = TryLoadProgramBinary(prog, sourceHash, shaderMetaHash_, cachePath);
        if (!loadedFromCache) {
            glDeleteProgram(prog);
            prog = glCreateProgram();
            if (!prog) {
                statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }
    }

    bool saved = loadedFromCache;
    if (loadedFromCache) {
        statShaderCacheHits_.fetch_add(1, std::memory_order_relaxed);
    } else {
        statShaderCacheMisses_.fetch_add(1, std::memory_order_relaxed);
        statShaderCompiles_.fetch_add(1, std::memory_order_relaxed);
        GLuint vs = CompileShader(GL_VERTEX_SHADER, kOesVertexShaderSrc);
        GLuint fs = CompileShader(GL_FRAGMENT_SHADER, kOesFragmentShaderSrc);
        if (!vs || !fs) {
            if (vs) glDeleteShader(vs);
            if (fs) glDeleteShader(fs);
            glDeleteProgram(prog);
            statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (binarySupported) {
            glProgramParameteri(prog, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        }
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
            LOGE("OES program link failed: %s", logBuf);
            glDeleteProgram(prog);
            statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (binarySupported && !cachePath.empty()) {
            saved = SaveProgramBinary(prog, sourceHash, shaderMetaHash_, cachePath);
        }
    }

    outProgram = prog;
    outTexMatrixLoc = glGetUniformLocation(prog, "uTexMatrix");
    outSavedToCache = saved;
    const GLint texLoc = glGetUniformLocation(prog, "uTex");
    if (texLoc >= 0) {
        glUseProgram(prog);
        glUniform1i(texLoc, 0);
        glUseProgram(0);
    }
    return true;
}

bool GlRenderer::CreateProgramVariant(
    bool rgb565, GLuint& outProgram, GLint& outTexUniform, bool& outSavedToCache
) {
    using namespace std::chrono;
    const auto t0 = steady_clock::now();

    std::string cacheDir;
    std::string appVersion;
    {
        std::lock_guard<std::mutex> lk(shaderCacheMutex_);
        cacheDir = shaderCacheDir_;
        appVersion = shaderCacheVersion_;
    }

    const bool binarySupported = !supportedBinaryFormats_.empty();
    std::string cachePath;
    if (binarySupported && !cacheDir.empty()) {
        ::mkdir(cacheDir.c_str(), 0700);
        cachePath = cacheDir + (rgb565 ? "/present_program_565_v1.bin" : "/present_program_v1.bin");
    }
    const char* fragmentSrc = rgb565 ? kFragmentShader565Src : kFragmentShaderSrc;
    const uint64_t sourceHash = ComputeShaderSourceHash(appVersion, kVertexShaderSrc, fragmentSrc);

    GLuint prog = glCreateProgram();
    if (!prog) {
        statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
        return false;
    }

    bool loadedFromCache = false;
    if (binarySupported && !cachePath.empty()) {
        loadedFromCache = TryLoadProgramBinary(prog, sourceHash, shaderMetaHash_, cachePath);
        if (!loadedFromCache) {
            glDeleteProgram(prog);
            prog = glCreateProgram();
            if (!prog) {
                statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
                return false;
            }
        }
    }

    bool saved = loadedFromCache;
    if (loadedFromCache) {
        statShaderCacheHits_.fetch_add(1, std::memory_order_relaxed);
    } else {
        statShaderCacheMisses_.fetch_add(1, std::memory_order_relaxed);
        statShaderCompiles_.fetch_add(1, std::memory_order_relaxed);
        GLuint vs = CompileShader(GL_VERTEX_SHADER, kVertexShaderSrc);
        GLuint fs = CompileShader(GL_FRAGMENT_SHADER, fragmentSrc);
        if (!vs || !fs) {
            if (vs) glDeleteShader(vs);
            if (fs) glDeleteShader(fs);
            glDeleteProgram(prog);
            statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }

        if (binarySupported) {
            glProgramParameteri(prog, GL_PROGRAM_BINARY_RETRIEVABLE_HINT, GL_TRUE);
        }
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
            LOGE("Program link failed (%s): %s", rgb565 ? "RGB565" : "RGBA8", logBuf);
            glDeleteProgram(prog);
            statShaderFailures_.fetch_add(1, std::memory_order_relaxed);
            return false;
        }
        if (binarySupported && !cachePath.empty()) {
            saved = SaveProgramBinary(prog, sourceHash, shaderMetaHash_, cachePath);
        }
    }

    outProgram = prog;
    outTexUniform = glGetUniformLocation(prog, "uTex");
    outSavedToCache = saved;
    if (outTexUniform >= 0) {
        glUseProgram(prog);
        glUniform1i(outTexUniform, 0);
        glUseProgram(0);
    }
    const auto elapsedUs = duration_cast<microseconds>(steady_clock::now() - t0).count();
    LOGI("Shader program ready (variant=%s, cache=%s, binaryFormats=%zu, %.2f ms)",
         rgb565 ? "RGB565" : "RGBA8",
         loadedFromCache ? "HIT" : "MISS",
         supportedBinaryFormats_.size(),
         static_cast<double>(elapsedUs) / 1000.0);
    return true;
}

void GlRenderer::SavePendingShaderBinaries() {
    if (supportedBinaryFormats_.empty()) {
        shaderCacheSavePending_.store(false, std::memory_order_release);
        return;
    }
    std::string cacheDir;
    std::string appVersion;
    {
        std::lock_guard<std::mutex> lk(shaderCacheMutex_);
        cacheDir = shaderCacheDir_;
        appVersion = shaderCacheVersion_;
    }
    if (cacheDir.empty()) return;
    ::mkdir(cacheDir.c_str(), 0700);
    if (!rgbaCacheSaved_ && programRgba_) {
        const uint64_t hash = ComputeShaderSourceHash(appVersion, kVertexShaderSrc, kFragmentShaderSrc);
        rgbaCacheSaved_ = SaveProgramBinary(
            programRgba_, hash, shaderMetaHash_, cacheDir + "/present_program_v1.bin");
    }
    if (!rgb565CacheSaved_ && program565_) {
        const uint64_t hash = ComputeShaderSourceHash(appVersion, kVertexShaderSrc, kFragmentShader565Src);
        rgb565CacheSaved_ = SaveProgramBinary(
            program565_, hash, shaderMetaHash_, cacheDir + "/present_program_565_v1.bin");
    }
    if (!oesCacheSaved_ && programOes_) {
        const uint64_t hash = ComputeShaderSourceHash(appVersion, kOesVertexShaderSrc, kOesFragmentShaderSrc);
        oesCacheSaved_ = SaveProgramBinary(
            programOes_, hash, shaderMetaHash_, cacheDir + "/present_program_oes_v1.bin");
    }
    if ((rgbaCacheSaved_ || !programRgba_) &&
        (rgb565CacheSaved_ || !program565_) &&
        (oesCacheSaved_ || !programOes_)) {
        PruneShaderCacheDir(cacheDir);
        shaderCacheSavePending_.store(false, std::memory_order_release);
    }
}

void GlRenderer::CreateGeometry() {
    float vertices[72];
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
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(0));
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float), reinterpret_cast<void*>(2 * sizeof(float)));

    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glBindVertexArray(0);
}

void GlRenderer::UploadScreenGeometryIfDirty() {
    if (!geomDirty_.exchange(false, std::memory_order_acquire) || !vbo_) return;
    float vertices[72];
    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        BuildScreenVertices(vertices);
    }
    glBindBuffer(GL_ARRAY_BUFFER, vbo_);
    glBufferSubData(GL_ARRAY_BUFFER, 0, sizeof(vertices), vertices);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
}

void GlRenderer::SetVideoOesTransform(const float matrix[16]) noexcept {
    if (!matrix) return;
    for (int i = 0; i < 16; ++i) videoOesMatrix_[static_cast<std::size_t>(i)] = matrix[i];
    static std::atomic<bool> loggedMat{false};
    if (!loggedMat.exchange(true, std::memory_order_relaxed)) {
        LOGI("OES uTexMatrix=[%.3f,%.3f,%.3f,%.3f | %.3f,%.3f,%.3f,%.3f | %.3f,%.3f,%.3f,%.3f | %.3f,%.3f,%.3f,%.3f]",
             matrix[0], matrix[1], matrix[2], matrix[3],
             matrix[4], matrix[5], matrix[6], matrix[7],
             matrix[8], matrix[9], matrix[10], matrix[11],
             matrix[12], matrix[13], matrix[14], matrix[15]);
    }
}

void GlRenderer::CreateTexture(bool rgb565, int width, int height) {
    if (width <= 0 || height <= 0) { width = kW; height = kH; }
    glGenTextures(1, &texture_);
    glBindTexture(GL_TEXTURE_2D, texture_);
    const bool linear = filterLinear_.load(std::memory_order_acquire);
    const GLint mode = linear ? GL_LINEAR : GL_NEAREST;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, mode);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, mode);
    appliedFilterLinear_ = linear;
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glPixelStorei(GL_UNPACK_ALIGNMENT, rgb565 ? 2 : 4);
    glTexStorage2D(GL_TEXTURE_2D, 1, rgb565 ? GL_RGB565 : GL_RGBA8, width, height * 2);
    const GLenum texErr = glGetError();
    if (texErr != GL_NO_ERROR) {
        statGlErrors_.fetch_add(1, std::memory_order_relaxed);
        LOGE("CreateTexture(rgb565=%d,%dx%d) glError=0x%X", rgb565 ? 1 : 0, width, height, texErr);
    }
    texW_ = width;
    texH_ = height;
    statEstTextureBytes_.store(
        static_cast<uint64_t>(width) * static_cast<uint64_t>(height * 2) * (rgb565 ? 2u : 4u),
        std::memory_order_relaxed);
    glBindTexture(GL_TEXTURE_2D, 0);
    appliedRgb565_ = rgb565;
}

void GlRenderer::SwitchFormatResources(bool rgb565, int width, int height) {
    if (texture_) {
        glDeleteTextures(1, &texture_);
        texture_ = 0;
    }
    if (rgb565 && !program565_) {
        CreateProgramVariant(true, program565_, texUniform565_, rgb565CacheSaved_);
    } else if (!rgb565 && !programRgba_) {
        CreateProgramVariant(false, programRgba_, texUniformRgba_, rgbaCacheSaved_);
    }
    CreateTexture(rgb565, width, height);
}

void GlRenderer::OnSurfaceCreated() {
    // El contexto EGL anterior ya no existe cuando onSurfaceCreated vuelve a llamarse.
    glHasFrame_ = false;
    programRgba_ = 0;
    texUniformRgba_ = -1;
    program565_ = 0;
    texUniform565_ = -1;
    programOes_ = 0;
    texMatrixOes_ = -1;
    oesTexture_ = 0;
    rgbaCacheSaved_ = false;
    rgb565CacheSaved_ = false;
    oesCacheSaved_ = false;
    vao_ = 0;
    vbo_ = 0;
    texture_ = 0;
    statEstTextureBytes_.store(0, std::memory_order_relaxed);
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);

    {
        std::lock_guard<std::mutex> lk(shaderCacheMutex_);
        if (!shaderCacheDir_.empty()) {
            PruneShaderCacheDir(shaderCacheDir_);
        }
    }

    supportedBinaryFormats_.clear();
    GLint numFormats = 0;
    glGetIntegerv(GL_NUM_PROGRAM_BINARY_FORMATS, &numFormats);
    if (numFormats > 0) {
        supportedBinaryFormats_.resize(static_cast<size_t>(numFormats));
        glGetIntegerv(GL_PROGRAM_BINARY_FORMATS, supportedBinaryFormats_.data());
    }
    shaderMetaHash_ = ComputeGlMetadataHash();

    // Precargar las tres variantes (RGBA8, RGB565 y OES H.264) al crear el contexto para evitar
    // cualquier tiron de compilacion durante la partida o al entrar en multijugador LAN.
    const bool rgbaOk = CreateProgramVariant(false, programRgba_, texUniformRgba_, rgbaCacheSaved_);
    const bool rgb565Ok = CreateProgramVariant(true, program565_, texUniform565_, rgb565CacheSaved_);
    const bool oesOk = CreateOesProgram(programOes_, texMatrixOes_, oesCacheSaved_);
    if (!supportedBinaryFormats_.empty() &&
        ((rgbaOk && !rgbaCacheSaved_) || (rgb565Ok && !rgb565CacheSaved_) || (oesOk && !oesCacheSaved_))) {
        shaderCacheSavePending_.store(true, std::memory_order_release);
    } else {
        shaderCacheSavePending_.store(false, std::memory_order_release);
    }

    if (oesOk && programOes_) {
        glGenTextures(1, &oesTexture_);
        if (oesTexture_) {
            glBindTexture(GL_TEXTURE_EXTERNAL_OES, oesTexture_);
            const bool initLinear = filterLinear_.load(std::memory_order_acquire);
            const GLint initMode = initLinear ? GL_LINEAR : GL_NEAREST;
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, initMode);
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, initMode);
            appliedOesFilterLinear_ = initLinear;
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
            glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
        }
    }
    if (!programOes_ || !oesTexture_) {
        LOGE("Ruta OES no disponible (program=%u tex=%u); fallback a pipeline CPU",
             programOes_, oesTexture_);
    }

    const bool use565 = lowBandwidthRgb565_.load(std::memory_order_acquire);
    CreateGeometry();
    texW_ = 0;
    texH_ = 0;
    if (use565 ? rgb565Ok : rgbaOk) CreateTexture(use565, kW, kH);

    GLint maxTex = 4096;
    glGetIntegerv(GL_MAX_TEXTURE_SIZE, &maxTex);
    maxTextureSize_.store(maxTex > 0 ? maxTex : 4096, std::memory_order_relaxed);
    const char* rendStr = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* vendStr = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    const char* verStr = reinterpret_cast<const char*>(glGetString(GL_VERSION));
    const char* extStr = reinterpret_cast<const char*>(glGetString(GL_EXTENSIONS));
    std::string extSummary;
    if (extStr) {
        extSummary.assign(extStr, std::min<size_t>(std::strlen(extStr), 1024));
    }
    {
        std::lock_guard<std::mutex> lk(gpuInfoMutex_);
        gpuRendererName_ = rendStr ? rendStr : "";
        gpuVendorName_ = vendStr ? vendStr : "";
        glVersionString_ = verStr ? verStr : "";
        glExtensionsSummary_ = std::move(extSummary);
    }
    RecordGlErrors("OnSurfaceCreated");
    gles3Ready_.store(true, std::memory_order_release);

    // Si ya habia un frame listo antes de recrear el contexto, forzamos re-subida.
    {
        std::lock_guard<std::mutex> lk(frameMutex_);
        if (hasFrame_.load(std::memory_order_relaxed)) needUpload_ = true;
    }

    LOGI("GLES 3.0 initialized: renderer=%s | version=%s | format=%s | preloaded=(rgba=%d,565=%d,oes=%d)",
         rendStr ? rendStr : "?", verStr ? verStr : "?", use565 ? "RGB565" : "RGBA8",
         rgbaOk ? 1 : 0, rgb565Ok ? 1 : 0, oesOk ? 1 : 0);
}

void GlRenderer::OnSurfaceChanged(int width, int height) {
    if (width <= 0 || height <= 0) return;
    viewWidth_.store(width, std::memory_order_relaxed);
    viewHeight_.store(height, std::memory_order_relaxed);
    geomDirty_.store(true, std::memory_order_release);
    glViewport(0, 0, width, height);
}

int64_t GlRenderer::OnDrawFrame() {
    using namespace std::chrono;
    const auto t0 = steady_clock::now();
    ClearRenderRequest();

    if (resetRequested_.exchange(false, std::memory_order_acquire)) {
        glHasFrame_ = false;
        glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
    }

    bool doUpload = false;
    bool uploadAs565 = appliedRgb565_;
    bool doCapture = false;
    {
        std::lock_guard<std::mutex> lk(frameMutex_);
        if (hasFrame_) {
            glHasFrame_ = true;
            if (hasPending_) {
                // Intercambio O(1): el hilo de emulacion puede seguir escribiendo
                // en el buffer anterior mientras el hilo GL sube este sin mutex.
                if (pendingIs565_) {
                    pendingFrame565_.swap(uploadFrame565_);
                    uploadIs565_ = true;
                } else {
                    pendingFrame_.swap(uploadFrame_);
                    uploadIs565_ = false;
                }
                uploadW_ = pendingW_;
                uploadH_ = pendingH_;
                hasPending_ = false;
                needUpload_ = true;
            }
            if (needUpload_) {
                uploadAs565 = uploadIs565_;
                doUpload = true;
                needUpload_ = false;
            }
        }
        if (screenshotCaptureRequested_.exchange(false, std::memory_order_acq_rel)) {
            doCapture = true;
        }
    }

    if (doUpload && (uploadAs565 != appliedRgb565_ || uploadW_ != texW_ || uploadH_ != texH_)) {
        SwitchFormatResources(uploadAs565, uploadW_, uploadH_);
    }

    if (shaderCacheSavePending_.load(std::memory_order_acquire) &&
        shaderCacheInfoSet_.load(std::memory_order_acquire)) {
        SavePendingShaderBinaries();
    }

    if (doUpload && texture_) {
        const size_t pixels = static_cast<size_t>(uploadW_) * static_cast<size_t>(uploadH_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, texture_);
        glPixelStorei(GL_UNPACK_ALIGNMENT, uploadAs565 ? 2 : 4);
        if (uploadAs565 && uploadFrame565_.size() == pixels * 2) {
            glTexSubImage2D(
                GL_TEXTURE_2D, 0, 0, 0, uploadW_, uploadH_ * 2,
                GL_RGB, GL_UNSIGNED_SHORT_5_6_5, uploadFrame565_.data());
            statTexUploads_.fetch_add(1, std::memory_order_relaxed);
        } else if (!uploadAs565 && uploadFrame_.size() == pixels * 2) {
            glTexSubImage2D(
                GL_TEXTURE_2D, 0, 0, 0, uploadW_, uploadH_ * 2,
                GL_RGBA, GL_UNSIGNED_BYTE, uploadFrame_.data());
            statTexUploads_.fetch_add(1, std::memory_order_relaxed);
        }
        static std::atomic<bool> loggedUploadErr{false};
        if (!loggedUploadErr.load(std::memory_order_relaxed)) {
            const GLenum err = glGetError();
            if (err != GL_NO_ERROR) {
                loggedUploadErr.store(true, std::memory_order_relaxed);
                statGlErrors_.fetch_add(1, std::memory_order_relaxed);
                LOGE("glTexSubImage2D(rgb565=%d,%dx%d) glError=0x%X", uploadAs565 ? 1 : 0, uploadW_, uploadH_, err);
            }
        }
    }

    if (doCapture) {
        // Copia fuera del mutex; uploadFrame_* solo se sustituye en este mismo hilo GL.
        std::vector<int32_t> capturePixels;
        if (glHasFrame_) {
            const size_t srcPixels = static_cast<size_t>(uploadW_) * static_cast<size_t>(uploadH_);
            if (uploadIs565_ && uploadFrame565_.size() == kScreenPixels * 2) {
                capturePixels.resize(kScreenPixels * 2);
                for (size_t i = 0; i < kScreenPixels * 2; ++i) {
                    capturePixels[i] = UnpackRgb565ToArgb(uploadFrame565_[i]);
                }
            } else if (!uploadIs565_ && uploadW_ > 0 && uploadH_ > 0 && uploadFrame_.size() == srcPixels * 2) {
                capturePixels.resize(kScreenPixels * 2);
                if (uploadW_ == kW && uploadH_ == kH) {
                    for (size_t i = 0; i < kScreenPixels * 2; ++i) {
                        capturePixels[i] = static_cast<int32_t>(
                            (uploadFrame_[i] & 0x00FFFFFFu) | 0xFF000000u);
                    }
                } else {
                    for (int half = 0; half < 2; ++half) {
                        const uint32_t* sPlane = uploadFrame_.data() + static_cast<size_t>(half) * srcPixels;
                        int32_t* dPlane = capturePixels.data() + static_cast<size_t>(half) * kScreenPixels;
                        for (int y = 0; y < kH; ++y) {
                            const int sy = y * uploadH_ / kH;
                            for (int x = 0; x < kW; ++x) {
                                const int sx = x * uploadW_ / kW;
                                dPlane[y * kW + x] = static_cast<int32_t>(
                                    (sPlane[sy * uploadW_ + sx] & 0x00FFFFFFu) | 0xFF000000u);
                            }
                        }
                    }
                }
            }
        }
        std::lock_guard<std::mutex> lk(frameMutex_);
        screenshotCapturePixels_ = std::move(capturePixels);
        // Aunque no haya frame, avisamos para que el latch de Kotlin no espere 10 s.
        screenshotCaptureReady_ = true;
    }

    glClear(GL_COLOR_BUFFER_BIT);

    const bool useOes = videoOesActive_.load(std::memory_order_acquire) &&
                        programOes_ != 0 && oesTexture_ != 0 && vao_ != 0;
    if (useOes) {
        UploadScreenGeometryIfDirty();
        const bool desiredLinear = filterLinear_.load(std::memory_order_acquire);
        int vertexCount = 12;
        {
            std::lock_guard<std::mutex> lk(geomMutex_);
            if (useScreenTransforms_) vertexCount = screenTransformCount_ * 6;
        }
        glUseProgram(programOes_);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, oesTexture_);
        if (desiredLinear != appliedOesFilterLinear_) {
            const GLint mode = desiredLinear ? GL_LINEAR : GL_NEAREST;
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MIN_FILTER, mode);
            glTexParameteri(GL_TEXTURE_EXTERNAL_OES, GL_TEXTURE_MAG_FILTER, mode);
            appliedOesFilterLinear_ = desiredLinear;
        }
        if (texMatrixOes_ >= 0) {
            glUniformMatrix4fv(texMatrixOes_, 1, GL_FALSE, videoOesMatrix_.data());
        }
        glBindVertexArray(vao_);
        glDrawArrays(GL_TRIANGLES, 0, vertexCount);
        statDrawCalls_.fetch_add(1, std::memory_order_relaxed);
        glBindVertexArray(0);
        glBindTexture(GL_TEXTURE_EXTERNAL_OES, 0);
        const auto t1 = steady_clock::now();
        return duration_cast<nanoseconds>(t1 - t0).count();
    }

    const GLuint activeProgram = ActiveProgram();
    if (!glHasFrame_ || !activeProgram || !vao_ || !texture_) {
        return 0;
    }

    UploadScreenGeometryIfDirty();
    const bool desiredLinear = filterLinear_.load(std::memory_order_acquire);
    if (desiredLinear != appliedFilterLinear_) ApplyTextureFilter(desiredLinear);
    int vertexCount = 12;
    {
        std::lock_guard<std::mutex> lk(geomMutex_);
        if (useScreenTransforms_) vertexCount = screenTransformCount_ * 6;
    }

    glUseProgram(activeProgram);
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, texture_);
    glBindVertexArray(vao_);
    glDrawArrays(GL_TRIANGLES, 0, vertexCount);
    statDrawCalls_.fetch_add(1, std::memory_order_relaxed);
    glBindVertexArray(0);

    const auto t1 = steady_clock::now();
    return duration_cast<nanoseconds>(t1 - t0).count();
}
