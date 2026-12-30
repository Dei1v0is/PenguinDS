/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.

    Modified by PenguinDS (2026-12-29): standalone OpenGL ES 3.0 3D renderer with
    offscreen EGL context, single GL_TEXTURE_2D atlas (per-polygon shader wrap),
    triple-buffered streaming VBO/IBO/UBO, GL state cache, double-buffered PBO
    readback with unrolled ARM64 NEON conversion, and automatic SoftRenderer3D fallback.
*/

#pragma once

#ifdef OGLRENDERER_ENABLED

#include <atomic>
#include <cstdint>

#include "GPU3D.h"
#include "OpenGLSupport.h"
#include "GPU3D_TexcacheOpenGL.h"

namespace melonDS
{

using PfnColorMaski = void (*)(GLuint index, GLboolean r, GLboolean g, GLboolean b, GLboolean a);

class GLRenderer3D : public Renderer3D
{
public:
    explicit GLRenderer3D(melonDS::GPU3D& gpu3D) noexcept;
    ~GLRenderer3D() override;

    bool Init() override;
    void Reset() override;
    void ReleaseContext() noexcept;

    void RenderFrame() override;
    void SkipRenderFrame() override;
    void FinishRendering() override;
    u32* GetLine(int line) override;

    void SetScaleFactor(int scale) noexcept;
    void SetBetterPolygons(bool betterpolygons) noexcept;
    void SetEdgeMarkingEnabled(bool enabled) noexcept;
    [[nodiscard]] bool IsReady() const noexcept { return Initialized && !Failed; }
    [[nodiscard]] bool IsFailed() const noexcept { return Failed; }

private:
    static constexpr int kStreamSlots = 3;

    struct RendererPolygon
    {
        Polygon* PolyData {};
        u32 NumIndices {};
        u32 IndicesOffset {};
        GLuint PrimType {};
        u32 RenderKey {};
    };

    bool EnsureInitialized();
    bool CreateOffscreenContext();
    void DestroyOffscreenContext() noexcept;
    void DestroyGLObjects() noexcept;
    bool BuildRenderShader(bool wbuffer);
    void UseRenderShader(bool wbuffer);
    void ResetFrameStateCache() noexcept;
    void SetRenderMode(int mode) noexcept;
    void SetBlendEnabled(bool enabled) noexcept;
    void SetDepthMask(bool enabled) noexcept;
    void SetDepthFunc(GLenum func) noexcept;
    void SetStencilState(GLenum func, GLint ref, GLuint cmpMask,
                         GLenum sfail, GLenum dpfail, GLenum dppass, GLuint writeMask) noexcept;
    void SetDrawMasks(bool colorWrite, bool attrR, bool attrG, bool attrB, bool attrA) noexcept;
    void SetupPolygon(RendererPolygon* rp, Polygon* polygon) const;
    u32* SetupVertex(const Polygon* poly, int vid, const Vertex* vtx, u32 vtxattr, u32 texorigin, u32* vptr) const;
    bool BuildPolygons(RendererPolygon* polygons, int npolys);
    int RenderSinglePolygon(int i) noexcept;
    int RenderPolygonBatch(int i) noexcept;
    void RenderSceneChunk();
    void AllocateFramebuffers();
    void UpdateShaderConfig(int slot);
    void StartReadback();
    void ConvertRgbaToRgb6A5(const uint8_t* src, u32* dst, size_t count) noexcept;
    void MaybeLogPerfStats();

    enum
    {
        RenderMode_Opaque = 0,
        RenderMode_Translucent = 1,
        RenderMode_ShadowMask = 2,
    };

    // Offscreen EGL state (never calls eglTerminate on EGL_DEFAULT_DISPLAY).
    EGLDisplay EglDisplay = EGL_NO_DISPLAY;
    EGLConfig EglConfig = nullptr;
    EGLSurface EglSurface = EGL_NO_SURFACE;
    EGLContext EglContext = EGL_NO_CONTEXT;
    bool Initialized = false;
    bool Failed = false;
    bool LoggedInitFailure = false;
    PfnColorMaski ColorMaskiFn = nullptr;
    bool HasIndexedColorMask = false;

    RendererPolygon PolygonList[2048] {};

    bool TexEnable = false;
    TexAtlasOpenGL TexAtlas;

    GLuint ClearShaderPlain = 0;
    GLuint ClearShaderBitmap = 0;

    GLuint RenderShader[2] {};
    GLint RenderModeULoc[2] {-1, -1};
    int CurShaderID = -1;

    GLuint FinalPassEdgeShader = 0;
    GLuint FinalPassFogShader = 0;

    // std140 compliant structure (must match uConfig block in 3D shaders)
    struct
    {
        float uScreenSize[2];       // vec2       0 / 2
        u32 uDispCnt;               // int        2 / 1
        u32 uAlphaRef;              // int        3 / 1
        float uToonColors[32][4];   // vec4[32]   4 / 128
        float uEdgeColors[8][4];    // vec4[8]    132 / 32
        float uFogColor[4];         // vec4       164 / 4
        float uFogDensity[34][4];   // float[34]  168 / 136
        u32 uFogOffset;             // int        304 / 1
        u32 uFogShift;              // int        305 / 1
        u32 _pad1[2];               // int        306 / 2
    } ShaderConfig {};
    static_assert(sizeof(ShaderConfig) == 1232, "ShaderConfig must match std140 layout");

    bool ConfigCacheValid = false;
    u32 LastDispCnt = 0;
    u32 LastAlphaRef = 0;
    u16 LastToonTable[32] {};
    u16 LastEdgeTable[8] {};
    u32 LastFogColor = 0;
    u8 LastFogDensity[34] {};
    u32 LastFogOffset = 0;
    u32 LastFogShift = 0;
    bool SlotConfigDirty[kStreamSlots] {true, true, true};

    GLuint ShaderConfigUBO[kStreamSlots] {};
    int StreamSlot = 0;

    int NumFinalPolys = 0;
    int NumOpaqueFinalPolys = -1;

    GLuint ClearVertexBufferID = 0;
    GLuint ClearVertexArrayID = 0;
    GLint ClearUniformLoc[4] {};

    GLint ClearBitmapULoc[2] {};
    GLuint ClearBitmapTex[2] {};
    u32* ClearBitmap[2] {};
    u8 ClearBitmapDirty = 0x3;

    GLuint VertexBufferID[kStreamSlots] {};
    GLuint VertexArrayID[kStreamSlots] {};
    GLuint IndexBufferID[kStreamSlots] {};
    static constexpr u32 MaxVertices = 10240;
    u32 VertexBuffer[MaxVertices * 7] {};
    u32 NumVertices = 0;
    static constexpr u32 MaxIndices = 2048 * 30;
    u16 IndexBuffer[MaxIndices] {};
    u32 NumIndices = 0;

    int ScaleFactor = 1;
    bool BetterPolygons = false;
    std::atomic<bool> EdgeMarkingEnabled{true};
    int ScreenW = 256;
    int ScreenH = 192;

    GLuint ColorBufferTex = 0;
    GLuint DepthBufferTex = 0;
    GLuint AttrBufferTex = 0;
    GLuint MainFramebuffer = 0;

    // Double-buffered async PBO readback for hybrid SoftRenderer2D composition.
    GLuint ReadbackPBO[2] {};
    GLsync ReadbackSync[2] {};
    int ReadbackWriteIdx = 0;
    bool HasPendingReadback = false;
    bool ReadbackValid = false;
    bool ReadbackSyncErrorLogged = false;
    u32 ReadbackBuffer[256 * 192] {};
    u32 ScrolledLine[256] {};
    uint8_t TempReadback[256 * 192 * 4] {};

    // Per-frame GL state cache.
    int CachedRenderMode = -1;
    int CachedBlendEnabled = -1;
    int CachedDepthMask = -1;
    GLenum CachedDepthFunc = 0;
    GLenum CachedStencilFunc = 0;
    GLint CachedStencilRef = -1;
    GLuint CachedStencilCmpMask = 0xFFFFFFFFu;
    GLenum CachedStencilOpFail = 0;
    GLenum CachedStencilOpZFail = 0;
    GLenum CachedStencilOpZPass = 0;
    GLuint CachedStencilWriteMask = 0xFFFFFFFFu;
    int CachedDrawMaskBits = -1;
    bool ShadowMaskDirty = false;

    // Lightweight 5-second profiling accumulators.
    int64_t PerfLastLogNs = 0;
    uint32_t PerfFrames = 0;
    uint32_t PerfIdenticalSkips = 0;
    int64_t PerfTexUpdateNs = 0;
    int64_t PerfBuildNs = 0;
    int64_t PerfDrawNs = 0;
    int64_t PerfReadbackKickNs = 0;
    int64_t PerfWaitNs = 0;
    int64_t PerfConvertNs = 0;
    uint64_t PerfDrawCalls = 0;
    uint64_t PerfPolys = 0;
    uint64_t PerfVerts = 0;
    uint32_t FrameDrawCalls = 0;
};

} // namespace melonDS

#endif // OGLRENDERER_ENABLED
