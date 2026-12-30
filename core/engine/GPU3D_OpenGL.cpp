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

#ifdef OGLRENDERER_ENABLED

#include "GPU3D_OpenGL.h"

#include <algorithm>
#include <chrono>
#include <cstring>
#include <string>

#if defined(__ARM_NEON) || defined(__ARM_NEON__)
#include <arm_neon.h>
#endif

#include "GPU.h"
#include "NDS.h"

#ifndef EGL_OPENGL_ES3_BIT
#define EGL_OPENGL_ES3_BIT 0x0040
#endif

namespace melonDS
{

using Platform::Log;
using Platform::LogLevel;

#include "OpenGL_shaders/3DClearVS.h"
#include "OpenGL_shaders/3DClearFS.h"
#include "OpenGL_shaders/3DClearBitmapVS.h"
#include "OpenGL_shaders/3DClearBitmapFS.h"
#include "OpenGL_shaders/3DRenderVS.h"
#include "OpenGL_shaders/3DRenderFS.h"
#include "OpenGL_shaders/3DFinalPassVS.h"
#include "OpenGL_shaders/3DFinalPassEdgeFS.h"
#include "OpenGL_shaders/3DFinalPassFogFS.h"

static inline int64_t SteadyNowNs() noexcept
{
    return std::chrono::duration_cast<std::chrono::nanoseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

static void SetupDefaultTexParams(GLuint tex)
{
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_BASE_LEVEL, 0);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LEVEL, 0);
}

GLRenderer3D::GLRenderer3D(melonDS::GPU3D& gpu3D) noexcept
    : Renderer3D(gpu3D), TexAtlas(gpu3D.GPU)
{
    ClearBitmap[0] = new u32[256 * 256]{};
    ClearBitmap[1] = new u32[256 * 256]{};
    memset(ReadbackBuffer, 0, sizeof(ReadbackBuffer));
    memset(ScrolledLine, 0, sizeof(ScrolledLine));
}

GLRenderer3D::~GLRenderer3D()
{
    ReleaseContext();
    delete[] ClearBitmap[0];
    delete[] ClearBitmap[1];
    ClearBitmap[0] = nullptr;
    ClearBitmap[1] = nullptr;
}

bool GLRenderer3D::CreateOffscreenContext()
{
    EglDisplay = eglGetDisplay(EGL_DEFAULT_DISPLAY);
    if (EglDisplay == EGL_NO_DISPLAY)
    {
        Log(LogLevel::Error, "GLES3 3D: eglGetDisplay failed\n");
        return false;
    }

    EGLint major = 0, minor = 0;
    if (!eglInitialize(EglDisplay, &major, &minor))
    {
        Log(LogLevel::Error, "GLES3 3D: eglInitialize failed (err=0x%x)\n", eglGetError());
        return false;
    }

    const EGLint attribsEs3[] = {
        EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
        EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT,
        EGL_RED_SIZE, 8,
        EGL_GREEN_SIZE, 8,
        EGL_BLUE_SIZE, 8,
        EGL_ALPHA_SIZE, 8,
        EGL_NONE
    };
    EGLint numConfigs = 0;
    if (!eglChooseConfig(EglDisplay, attribsEs3, &EglConfig, 1, &numConfigs) || numConfigs < 1)
    {
        const EGLint attribsEs2[] = {
            EGL_SURFACE_TYPE, EGL_PBUFFER_BIT,
            EGL_RENDERABLE_TYPE, EGL_OPENGL_ES2_BIT,
            EGL_RED_SIZE, 8,
            EGL_GREEN_SIZE, 8,
            EGL_BLUE_SIZE, 8,
            EGL_ALPHA_SIZE, 8,
            EGL_NONE
        };
        if (!eglChooseConfig(EglDisplay, attribsEs2, &EglConfig, 1, &numConfigs) || numConfigs < 1)
        {
            Log(LogLevel::Error, "GLES3 3D: eglChooseConfig failed (err=0x%x)\n", eglGetError());
            return false;
        }
    }

    const EGLint pbufAttribs[] = {
        EGL_WIDTH, 1,
        EGL_HEIGHT, 1,
        EGL_NONE
    };
    EglSurface = eglCreatePbufferSurface(EglDisplay, EglConfig, pbufAttribs);
    if (EglSurface == EGL_NO_SURFACE)
    {
        Log(LogLevel::Error, "GLES3 3D: eglCreatePbufferSurface failed (err=0x%x)\n", eglGetError());
        return false;
    }

    const EGLint ctxAttribs[] = {
        EGL_CONTEXT_CLIENT_VERSION, 3,
        EGL_NONE
    };
    EglContext = eglCreateContext(EglDisplay, EglConfig, EGL_NO_CONTEXT, ctxAttribs);
    if (EglContext == EGL_NO_CONTEXT)
    {
        Log(LogLevel::Error, "GLES3 3D: eglCreateContext(ES3) failed (err=0x%x)\n", eglGetError());
        eglDestroySurface(EglDisplay, EglSurface);
        EglSurface = EGL_NO_SURFACE;
        return false;
    }

    if (!eglMakeCurrent(EglDisplay, EglSurface, EglSurface, EglContext))
    {
        Log(LogLevel::Error, "GLES3 3D: eglMakeCurrent failed (err=0x%x)\n", eglGetError());
        eglDestroyContext(EglDisplay, EglContext);
        eglDestroySurface(EglDisplay, EglSurface);
        EglContext = EGL_NO_CONTEXT;
        EglSurface = EGL_NO_SURFACE;
        return false;
    }

    const char* glVendor = reinterpret_cast<const char*>(glGetString(GL_VENDOR));
    const char* glRenderer = reinterpret_cast<const char*>(glGetString(GL_RENDERER));
    const char* glVersion = reinterpret_cast<const char*>(glGetString(GL_VERSION));

    ColorMaskiFn = reinterpret_cast<PfnColorMaski>(eglGetProcAddress("glColorMaski"));
    if (!ColorMaskiFn)
        ColorMaskiFn = reinterpret_cast<PfnColorMaski>(eglGetProcAddress("glColorMaskiEXT"));
    if (!ColorMaskiFn)
        ColorMaskiFn = reinterpret_cast<PfnColorMaski>(eglGetProcAddress("glColorMaskiOES"));
    HasIndexedColorMask = (ColorMaskiFn != nullptr);

    Log(LogLevel::Info, "GLES3 3D: EGL %d.%d context ready | %s | %s | %s | colorMaski=%d\n",
        major, minor,
        glVendor ? glVendor : "?",
        glRenderer ? glRenderer : "?",
        glVersion ? glVersion : "?",
        HasIndexedColorMask ? 1 : 0);
    return true;
}

void GLRenderer3D::DestroyGLObjects() noexcept
{
    for (int i = 0; i < 2; i++)
    {
        if (ReadbackSync[i])
        {
            glDeleteSync(ReadbackSync[i]);
            ReadbackSync[i] = nullptr;
        }
    }
    if (ReadbackPBO[0] || ReadbackPBO[1])
    {
        glDeleteBuffers(2, ReadbackPBO);
        ReadbackPBO[0] = ReadbackPBO[1] = 0;
    }

    TexAtlas.Reset();

    if (MainFramebuffer) { glDeleteFramebuffers(1, &MainFramebuffer); MainFramebuffer = 0; }
    if (ColorBufferTex) { glDeleteTextures(1, &ColorBufferTex); ColorBufferTex = 0; }
    if (DepthBufferTex) { glDeleteTextures(1, &DepthBufferTex); DepthBufferTex = 0; }
    if (AttrBufferTex) { glDeleteTextures(1, &AttrBufferTex); AttrBufferTex = 0; }

    for (int s = 0; s < kStreamSlots; s++)
    {
        if (VertexArrayID[s]) { glDeleteVertexArrays(1, &VertexArrayID[s]); VertexArrayID[s] = 0; }
        if (VertexBufferID[s]) { glDeleteBuffers(1, &VertexBufferID[s]); VertexBufferID[s] = 0; }
        if (IndexBufferID[s]) { glDeleteBuffers(1, &IndexBufferID[s]); IndexBufferID[s] = 0; }
        if (ShaderConfigUBO[s]) { glDeleteBuffers(1, &ShaderConfigUBO[s]); ShaderConfigUBO[s] = 0; }
    }
    if (ClearVertexArrayID) { glDeleteVertexArrays(1, &ClearVertexArrayID); ClearVertexArrayID = 0; }
    if (ClearVertexBufferID) { glDeleteBuffers(1, &ClearVertexBufferID); ClearVertexBufferID = 0; }
    if (ClearBitmapTex[0] || ClearBitmapTex[1])
    {
        glDeleteTextures(2, ClearBitmapTex);
        ClearBitmapTex[0] = ClearBitmapTex[1] = 0;
    }

    for (int i = 0; i < 2; i++)
    {
        if (RenderShader[i]) { glDeleteProgram(RenderShader[i]); RenderShader[i] = 0; }
        RenderModeULoc[i] = -1;
    }
    if (ClearShaderPlain) { glDeleteProgram(ClearShaderPlain); ClearShaderPlain = 0; }
    if (ClearShaderBitmap) { glDeleteProgram(ClearShaderBitmap); ClearShaderBitmap = 0; }
    if (FinalPassEdgeShader) { glDeleteProgram(FinalPassEdgeShader); FinalPassEdgeShader = 0; }
    if (FinalPassFogShader) { glDeleteProgram(FinalPassFogShader); FinalPassFogShader = 0; }
}

void GLRenderer3D::DestroyOffscreenContext() noexcept
{
    if (EglDisplay != EGL_NO_DISPLAY && EglContext != EGL_NO_CONTEXT)
    {
        const EGLContext cur = eglGetCurrentContext();
        const bool madeCurrent = (cur == EglContext) ||
            (EglSurface != EGL_NO_SURFACE && eglMakeCurrent(EglDisplay, EglSurface, EglSurface, EglContext));
        if (madeCurrent)
        {
            DestroyGLObjects();
            eglMakeCurrent(EglDisplay, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
        }
        eglDestroyContext(EglDisplay, EglContext);
        EglContext = EGL_NO_CONTEXT;
    }
    if (EglDisplay != EGL_NO_DISPLAY && EglSurface != EGL_NO_SURFACE)
    {
        eglDestroySurface(EglDisplay, EglSurface);
        EglSurface = EGL_NO_SURFACE;
    }
    // Intentionally do NOT call eglTerminate(EglDisplay) because EGL_DEFAULT_DISPLAY
    // is process-shared with Android's UI / GlRenderer on the same process.
    EglDisplay = EGL_NO_DISPLAY;
    EglConfig = nullptr;
}

void GLRenderer3D::ReleaseContext() noexcept
{
    HasPendingReadback = false;
    ReadbackValid = false;
    ConfigCacheValid = false;
    DestroyOffscreenContext();
    Initialized = false;
}

bool GLRenderer3D::BuildRenderShader(bool wbuffer)
{
    static constexpr const char* kWBufDef = "#define WBuffer\n";
    char shadername[32];
    snprintf(shadername, sizeof(shadername), "RenderShader%c", wbuffer ? 'W' : 'Z');

    std::string vsbuf = k3DRenderVS;
    std::string fsbuf = k3DRenderFS;
    if (wbuffer)
    {
        const size_t vsPos = vsbuf.find('\n') + 1;
        vsbuf.insert(vsPos, kWBufDef);
        const size_t fsPos = fsbuf.find('\n') + 1;
        fsbuf.insert(fsPos, kWBufDef);
    }

    GLuint prog = 0;
    const bool ok = OpenGL::CompileVertexFragmentProgram(
        prog, vsbuf, fsbuf, shadername,
        {{"vPosition", 0}, {"vColor", 1}, {"vTexcoord", 2}, {"vPolygonAttr", 3}});
    if (!ok) return false;

    const GLuint blockIdx = glGetUniformBlockIndex(prog, "uConfig");
    if (blockIdx != GL_INVALID_INDEX)
        glUniformBlockBinding(prog, blockIdx, 0);

    glUseProgram(prog);
    glUniform1i(glGetUniformLocation(prog, "CurTexture"), 0);

    const int idx = wbuffer ? 1 : 0;
    RenderShader[idx] = prog;
    RenderModeULoc[idx] = glGetUniformLocation(prog, "uRenderMode");
    return true;
}

void GLRenderer3D::UseRenderShader(bool wbuffer)
{
    const int flags = wbuffer ? 1 : 0;
    if (CurShaderID == flags) return;
    glUseProgram(RenderShader[flags]);
    CurShaderID = flags;
    CachedRenderMode = -1;
}

void GLRenderer3D::ResetFrameStateCache() noexcept
{
    CachedRenderMode = -1;
    CachedBlendEnabled = -1;
    CachedDepthMask = -1;
    CachedDepthFunc = 0;
    CachedStencilFunc = 0;
    CachedStencilRef = -1;
    CachedStencilCmpMask = 0xFFFFFFFFu;
    CachedStencilOpFail = 0;
    CachedStencilOpZFail = 0;
    CachedStencilOpZPass = 0;
    CachedStencilWriteMask = 0xFFFFFFFFu;
    CachedDrawMaskBits = -1;
}

void GLRenderer3D::SetRenderMode(int mode) noexcept
{
    if (CachedRenderMode == mode || CurShaderID < 0) return;
    CachedRenderMode = mode;
    glUniform1i(RenderModeULoc[CurShaderID], mode);
}

void GLRenderer3D::SetBlendEnabled(bool enabled) noexcept
{
    const int v = enabled ? 1 : 0;
    if (CachedBlendEnabled == v) return;
    CachedBlendEnabled = v;
    if (enabled) glEnable(GL_BLEND);
    else         glDisable(GL_BLEND);
}

void GLRenderer3D::SetDepthMask(bool enabled) noexcept
{
    const int v = enabled ? 1 : 0;
    if (CachedDepthMask == v) return;
    CachedDepthMask = v;
    glDepthMask(enabled ? GL_TRUE : GL_FALSE);
}

void GLRenderer3D::SetDepthFunc(GLenum func) noexcept
{
    if (CachedDepthFunc == func) return;
    CachedDepthFunc = func;
    glDepthFunc(func);
}

void GLRenderer3D::SetStencilState(GLenum func, GLint ref, GLuint cmpMask,
                                   GLenum sfail, GLenum dpfail, GLenum dppass,
                                   GLuint writeMask) noexcept
{
    if (CachedStencilFunc != func || CachedStencilRef != ref || CachedStencilCmpMask != cmpMask)
    {
        CachedStencilFunc = func;
        CachedStencilRef = ref;
        CachedStencilCmpMask = cmpMask;
        glStencilFunc(func, ref, cmpMask);
    }
    if (CachedStencilOpFail != sfail || CachedStencilOpZFail != dpfail || CachedStencilOpZPass != dppass)
    {
        CachedStencilOpFail = sfail;
        CachedStencilOpZFail = dpfail;
        CachedStencilOpZPass = dppass;
        glStencilOp(sfail, dpfail, dppass);
    }
    if (CachedStencilWriteMask != writeMask)
    {
        CachedStencilWriteMask = writeMask;
        glStencilMask(writeMask);
    }
}

void GLRenderer3D::SetDrawMasks(bool colorWrite, bool attrR, bool attrG, bool attrB, bool attrA) noexcept
{
    const int bits = (colorWrite ? 1 : 0) |
                     (attrR ? 2 : 0) |
                     (attrG ? 4 : 0) |
                     (attrB ? 8 : 0) |
                     (attrA ? 16 : 0);
    if (CachedDrawMaskBits == bits) return;
    CachedDrawMaskBits = bits;

    const bool anyAttr = attrR || attrG || attrB || attrA;
    if (HasIndexedColorMask)
    {
        ColorMaskiFn(0, colorWrite ? GL_TRUE : GL_FALSE,
                        colorWrite ? GL_TRUE : GL_FALSE,
                        colorWrite ? GL_TRUE : GL_FALSE,
                        colorWrite ? GL_TRUE : GL_FALSE);
        ColorMaskiFn(1, attrR ? GL_TRUE : GL_FALSE,
                        attrG ? GL_TRUE : GL_FALSE,
                        attrB ? GL_TRUE : GL_FALSE,
                        attrA ? GL_TRUE : GL_FALSE);
        return;
    }

    if (!colorWrite && !anyAttr)
    {
        const GLenum none = GL_NONE;
        glDrawBuffers(1, &none);
        glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    }
    else if (colorWrite && anyAttr)
    {
        const GLenum both[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, both);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    else if (colorWrite)
    {
        const GLenum att0 = GL_COLOR_ATTACHMENT0;
        glDrawBuffers(1, &att0);
        glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    }
    else
    {
        const GLenum attrOnly[2] = {GL_NONE, GL_COLOR_ATTACHMENT1};
        glDrawBuffers(2, attrOnly);
        glColorMask(attrR ? GL_TRUE : GL_FALSE,
                    attrG ? GL_TRUE : GL_FALSE,
                    attrB ? GL_TRUE : GL_FALSE,
                    attrA ? GL_TRUE : GL_FALSE);
    }
}

void GLRenderer3D::AllocateFramebuffers()
{
    ScreenW = 256 * ScaleFactor;
    ScreenH = 192 * ScaleFactor;

    glBindTexture(GL_TEXTURE_2D, ColorBufferTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ScreenW, ScreenH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    glBindTexture(GL_TEXTURE_2D, DepthBufferTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_DEPTH24_STENCIL8, ScreenW, ScreenH, 0, GL_DEPTH_STENCIL, GL_UNSIGNED_INT_24_8, nullptr);

    glBindTexture(GL_TEXTURE_2D, AttrBufferTex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, ScreenW, ScreenH, 0, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);

    glBindFramebuffer(GL_FRAMEBUFFER, MainFramebuffer);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, ColorBufferTex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_DEPTH_STENCIL_ATTACHMENT, GL_TEXTURE_2D, DepthBufferTex, 0);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT1, GL_TEXTURE_2D, AttrBufferTex, 0);

    const GLenum fbAssign[2] = {GL_COLOR_ATTACHMENT0, GL_COLOR_ATTACHMENT1};
    glDrawBuffers(2, fbAssign);
}

bool GLRenderer3D::Init()
{
    return !Failed;
}

bool GLRenderer3D::EnsureInitialized()
{
    if (Initialized && !Failed)
    {
        if (eglGetCurrentContext() != EglContext)
        {
            if (!eglMakeCurrent(EglDisplay, EglSurface, EglSurface, EglContext))
            {
                Log(LogLevel::Error, "GLES3 3D: eglMakeCurrent lost (err=0x%x)\n", eglGetError());
                Failed = true;
                return false;
            }
        }
        return true;
    }
    if (Failed) return false;

    if (!CreateOffscreenContext())
    {
        Failed = true;
        return false;
    }

    glPixelStorei(GL_PACK_ALIGNMENT, 4);
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);

    glEnable(GL_DEPTH_TEST);
    glEnable(GL_STENCIL_TEST);
    glDepthRangef(0.0f, 1.0f);
    glClearDepthf(1.0f);

    if (!OpenGL::CompileVertexFragmentProgram(
            ClearShaderPlain, k3DClearVS, k3DClearFS, "ClearShaderPlain",
            {{"vPosition", 0}}))
    {
        Failed = true;
        DestroyOffscreenContext();
        return false;
    }
    ClearUniformLoc[0] = glGetUniformLocation(ClearShaderPlain, "uColor");
    ClearUniformLoc[1] = glGetUniformLocation(ClearShaderPlain, "uDepth");
    ClearUniformLoc[2] = glGetUniformLocation(ClearShaderPlain, "uOpaquePolyID");
    ClearUniformLoc[3] = glGetUniformLocation(ClearShaderPlain, "uFogFlag");

    if (!OpenGL::CompileVertexFragmentProgram(
            ClearShaderBitmap, k3DClearBitmapVS, k3DClearBitmapFS, "ClearShaderBitmap",
            {{"vPosition", 0}}))
    {
        Failed = true;
        DestroyOffscreenContext();
        return false;
    }
    ClearBitmapULoc[0] = glGetUniformLocation(ClearShaderBitmap, "uClearBitmapOffset");
    ClearBitmapULoc[1] = glGetUniformLocation(ClearShaderBitmap, "uOpaquePolyID");
    glUseProgram(ClearShaderBitmap);
    glUniform1i(glGetUniformLocation(ClearShaderBitmap, "ClearBitmapColor"), 0);
    glUniform1i(glGetUniformLocation(ClearShaderBitmap, "ClearBitmapDepth"), 1);

    if (!BuildRenderShader(false) || !BuildRenderShader(true))
    {
        Failed = true;
        DestroyOffscreenContext();
        return false;
    }

    if (!OpenGL::CompileVertexFragmentProgram(
            FinalPassEdgeShader, k3DFinalPassVS, k3DFinalPassEdgeFS, "FinalPassEdgeShader",
            {{"vPosition", 0}}) ||
        !OpenGL::CompileVertexFragmentProgram(
            FinalPassFogShader, k3DFinalPassVS, k3DFinalPassFogFS, "FinalPassFogShader",
            {{"vPosition", 0}}))
    {
        Failed = true;
        DestroyOffscreenContext();
        return false;
    }

    GLuint blockIdx = glGetUniformBlockIndex(FinalPassEdgeShader, "uConfig");
    if (blockIdx != GL_INVALID_INDEX) glUniformBlockBinding(FinalPassEdgeShader, blockIdx, 0);
    glUseProgram(FinalPassEdgeShader);
    glUniform1i(glGetUniformLocation(FinalPassEdgeShader, "DepthBuffer"), 0);
    glUniform1i(glGetUniformLocation(FinalPassEdgeShader, "AttrBuffer"), 1);

    blockIdx = glGetUniformBlockIndex(FinalPassFogShader, "uConfig");
    if (blockIdx != GL_INVALID_INDEX) glUniformBlockBinding(FinalPassFogShader, blockIdx, 0);
    glUseProgram(FinalPassFogShader);
    glUniform1i(glGetUniformLocation(FinalPassFogShader, "DepthBuffer"), 0);
    glUniform1i(glGetUniformLocation(FinalPassFogShader, "AttrBuffer"), 1);

    if (!TexAtlas.Init())
    {
        Log(LogLevel::Error, "GLES3 3D: TexAtlas init failed\n");
        Failed = true;
        DestroyOffscreenContext();
        return false;
    }

    memset(&ShaderConfig, 0, sizeof(ShaderConfig));
    glGenBuffers(kStreamSlots, ShaderConfigUBO);
    for (int s = 0; s < kStreamSlots; s++)
    {
        glBindBuffer(GL_UNIFORM_BUFFER, ShaderConfigUBO[s]);
        glBufferData(GL_UNIFORM_BUFFER, sizeof(ShaderConfig), &ShaderConfig, GL_DYNAMIC_DRAW);
        SlotConfigDirty[s] = true;
    }
    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ShaderConfigUBO[0]);

    static constexpr float kClearVtx[6 * 2] = {
        -1.0f, -1.0f,  1.0f,  1.0f, -1.0f,  1.0f,
        -1.0f, -1.0f,  1.0f, -1.0f,  1.0f,  1.0f
    };
    glGenBuffers(1, &ClearVertexBufferID);
    glBindBuffer(GL_ARRAY_BUFFER, ClearVertexBufferID);
    glBufferData(GL_ARRAY_BUFFER, sizeof(kClearVtx), kClearVtx, GL_STATIC_DRAW);

    glGenVertexArrays(1, &ClearVertexArrayID);
    glBindVertexArray(ClearVertexArrayID);
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, nullptr);

    glGenTextures(2, ClearBitmapTex);
    glBindTexture(GL_TEXTURE_2D, ClearBitmapTex[0]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8UI, 256, 256, 0, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, nullptr);

    glBindTexture(GL_TEXTURE_2D, ClearBitmapTex[1]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_R32UI, 256, 256, 0, GL_RED_INTEGER, GL_UNSIGNED_INT, nullptr);

    glGenBuffers(kStreamSlots, VertexBufferID);
    glGenVertexArrays(kStreamSlots, VertexArrayID);
    glGenBuffers(kStreamSlots, IndexBufferID);
    for (int s = 0; s < kStreamSlots; s++)
    {
        glBindVertexArray(VertexArrayID[s]);
        glBindBuffer(GL_ARRAY_BUFFER, VertexBufferID[s]);
        glBufferData(GL_ARRAY_BUFFER, sizeof(VertexBuffer), nullptr, GL_STREAM_DRAW);
        glEnableVertexAttribArray(0);
        glVertexAttribIPointer(0, 4, GL_UNSIGNED_SHORT, 7 * 4, reinterpret_cast<void*>(0));
        glEnableVertexAttribArray(1);
        glVertexAttribIPointer(1, 4, GL_UNSIGNED_BYTE, 7 * 4, reinterpret_cast<void*>(2 * 4));
        glEnableVertexAttribArray(2);
        glVertexAttribIPointer(2, 2, GL_SHORT, 7 * 4, reinterpret_cast<void*>(3 * 4));
        glEnableVertexAttribArray(3);
        glVertexAttribIPointer(3, 3, GL_INT, 7 * 4, reinterpret_cast<void*>(4 * 4));

        glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, IndexBufferID[s]);
        glBufferData(GL_ELEMENT_ARRAY_BUFFER, sizeof(IndexBuffer), nullptr, GL_STREAM_DRAW);
    }

    glGenFramebuffers(1, &MainFramebuffer);
    glGenTextures(1, &ColorBufferTex);
    SetupDefaultTexParams(ColorBufferTex);
    glGenTextures(1, &DepthBufferTex);
    SetupDefaultTexParams(DepthBufferTex);
    glGenTextures(1, &AttrBufferTex);
    SetupDefaultTexParams(AttrBufferTex);

    ScaleFactor = 1;
    AllocateFramebuffers();

    const GLenum fbStatus = glCheckFramebufferStatus(GL_FRAMEBUFFER);
    if (fbStatus != GL_FRAMEBUFFER_COMPLETE)
    {
        Log(LogLevel::Error, "GLES3 3D: MainFramebuffer incomplete (status=0x%x)\n", fbStatus);
        Failed = true;
        DestroyOffscreenContext();
        return false;
    }

    glGenBuffers(2, ReadbackPBO);
    for (int i = 0; i < 2; i++)
    {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, ReadbackPBO[i]);
        glBufferData(GL_PIXEL_PACK_BUFFER, 256 * 192 * 4, nullptr, GL_STREAM_READ);
    }
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    glDisable(GL_SCISSOR_TEST);
    glEnable(GL_BLEND);
    glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);

    ClearBitmapDirty = 0x3;
    ReadbackValid = false;
    HasPendingReadback = false;
    ConfigCacheValid = false;
    StreamSlot = 0;
    PerfLastLogNs = SteadyNowNs();
    PerfFrames = 0;
    PerfIdenticalSkips = 0;
    PerfTexUpdateNs = PerfBuildNs = PerfDrawNs = PerfReadbackKickNs = PerfWaitNs = PerfConvertNs = 0;
    PerfDrawCalls = PerfPolys = PerfVerts = 0;
    Initialized = true;
    Log(LogLevel::Info, "GLES3 3D: initialized (%dx%d, single atlas 2048x1024, 3x stream buffers, PBO async)\n",
        ScreenW, ScreenH);
    return true;
}

void GLRenderer3D::Reset()
{
    if (Initialized && !Failed && eglGetCurrentContext() == EglContext)
    {
        for (int i = 0; i < 2; i++)
        {
            if (ReadbackSync[i])
            {
                glDeleteSync(ReadbackSync[i]);
                ReadbackSync[i] = nullptr;
            }
        }
        TexAtlas.Reset();
        TexAtlas.Init();
    }
    ClearBitmapDirty = 0x3;
    HasPendingReadback = false;
    ReadbackValid = false;
    ConfigCacheValid = false;
    memset(ReadbackBuffer, 0, sizeof(ReadbackBuffer));
}

void GLRenderer3D::SetScaleFactor(int scale) noexcept
{
    (void)scale;
}

void GLRenderer3D::SetBetterPolygons(bool betterpolygons) noexcept
{
    BetterPolygons = betterpolygons;
}

void GLRenderer3D::SetEdgeMarkingEnabled(bool enabled) noexcept
{
    EdgeMarkingEnabled.store(enabled, std::memory_order_relaxed);
}

void GLRenderer3D::UpdateShaderConfig(int slot)
{
    bool changed = !ConfigCacheValid;
    if (!ConfigCacheValid || ShaderConfig.uScreenSize[0] != static_cast<float>(ScreenW) ||
        ShaderConfig.uScreenSize[1] != static_cast<float>(ScreenH))
    {
        ShaderConfig.uScreenSize[0] = static_cast<float>(ScreenW);
        ShaderConfig.uScreenSize[1] = static_cast<float>(ScreenH);
        changed = true;
    }
    if (!ConfigCacheValid || LastDispCnt != GPU3D.RenderDispCnt)
    {
        LastDispCnt = GPU3D.RenderDispCnt;
        ShaderConfig.uDispCnt = LastDispCnt;
        changed = true;
    }
    if (!ConfigCacheValid || LastAlphaRef != GPU3D.RenderAlphaRef)
    {
        LastAlphaRef = GPU3D.RenderAlphaRef;
        ShaderConfig.uAlphaRef = LastAlphaRef;
        changed = true;
    }
    if (!ConfigCacheValid || memcmp(LastToonTable, GPU3D.RenderToonTable, sizeof(LastToonTable)) != 0)
    {
        memcpy(LastToonTable, GPU3D.RenderToonTable, sizeof(LastToonTable));
        for (int i = 0; i < 32; i++)
        {
            const u16 c = LastToonTable[i];
            ShaderConfig.uToonColors[i][0] = static_cast<float>(c & 0x1F) / 31.0f;
            ShaderConfig.uToonColors[i][1] = static_cast<float>((c >> 5) & 0x1F) / 31.0f;
            ShaderConfig.uToonColors[i][2] = static_cast<float>((c >> 10) & 0x1F) / 31.0f;
        }
        changed = true;
    }
    if (!ConfigCacheValid || memcmp(LastEdgeTable, GPU3D.RenderEdgeTable, sizeof(LastEdgeTable)) != 0)
    {
        memcpy(LastEdgeTable, GPU3D.RenderEdgeTable, sizeof(LastEdgeTable));
        for (int i = 0; i < 8; i++)
        {
            const u16 c = LastEdgeTable[i];
            ShaderConfig.uEdgeColors[i][0] = static_cast<float>(c & 0x1F) / 31.0f;
            ShaderConfig.uEdgeColors[i][1] = static_cast<float>((c >> 5) & 0x1F) / 31.0f;
            ShaderConfig.uEdgeColors[i][2] = static_cast<float>((c >> 10) & 0x1F) / 31.0f;
        }
        changed = true;
    }
    if (!ConfigCacheValid || LastFogColor != GPU3D.RenderFogColor)
    {
        LastFogColor = GPU3D.RenderFogColor;
        ShaderConfig.uFogColor[0] = static_cast<float>(LastFogColor & 0x1F) / 31.0f;
        ShaderConfig.uFogColor[1] = static_cast<float>((LastFogColor >> 5) & 0x1F) / 31.0f;
        ShaderConfig.uFogColor[2] = static_cast<float>((LastFogColor >> 10) & 0x1F) / 31.0f;
        ShaderConfig.uFogColor[3] = static_cast<float>((LastFogColor >> 16) & 0x1F) / 31.0f;
        changed = true;
    }
    if (!ConfigCacheValid || memcmp(LastFogDensity, GPU3D.RenderFogDensityTable, sizeof(LastFogDensity)) != 0)
    {
        memcpy(LastFogDensity, GPU3D.RenderFogDensityTable, sizeof(LastFogDensity));
        for (int i = 0; i < 34; i++)
            ShaderConfig.uFogDensity[i][0] = static_cast<float>(LastFogDensity[i]) / 127.0f;
        changed = true;
    }
    if (!ConfigCacheValid || LastFogOffset != GPU3D.RenderFogOffset || LastFogShift != GPU3D.RenderFogShift)
    {
        LastFogOffset = GPU3D.RenderFogOffset;
        LastFogShift = GPU3D.RenderFogShift;
        ShaderConfig.uFogOffset = LastFogOffset;
        ShaderConfig.uFogShift = LastFogShift;
        changed = true;
    }

    if (changed)
    {
        ConfigCacheValid = true;
        for (int s = 0; s < kStreamSlots; s++)
            SlotConfigDirty[s] = true;
    }

    glBindBufferBase(GL_UNIFORM_BUFFER, 0, ShaderConfigUBO[slot]);
    if (SlotConfigDirty[slot])
    {
        glBindBuffer(GL_UNIFORM_BUFFER, ShaderConfigUBO[slot]);
        glBufferSubData(GL_UNIFORM_BUFFER, 0, sizeof(ShaderConfig), &ShaderConfig);
        SlotConfigDirty[slot] = false;
    }
}

void GLRenderer3D::SetupPolygon(RendererPolygon* rp, Polygon* polygon) const
{
    rp->PolyData = polygon;
    // With a single GL_TEXTURE_2D atlas and per-vertex wrap/mirror in the fragment shader,
    // RenderKey only tracks state that genuinely requires changing GL depth/stencil/blend modes.
    rp->RenderKey = (polygon->Attr >> 14) & 0x1; // depth func (< vs <=)
    if (!polygon->IsShadowMask)
    {
        if (polygon->Translucent)
        {
            rp->RenderKey |= polygon->IsShadow ? 0x20000u : 0x10000u;
            rp->RenderKey |= (polygon->Attr >> 10) & 0x2u;         // depth write
            rp->RenderKey |= (polygon->Attr >> 13) & 0x4u;         // fog enable
            rp->RenderKey |= (polygon->Attr & 0x3F000000u) >> 16;  // polygon ID
            if ((polygon->Attr & 0x001F0000u) == 0x001F0000u)
                rp->RenderKey |= 0x4000u;                          // need opaque pre-pass
        }
        else
        {
            rp->RenderKey |= (polygon->Attr & 0x3F000000u) >> 16;  // polygon ID (for stencil write)
        }
    }
    else
    {
        rp->RenderKey |= 0x30000u;
    }
}

u32* GLRenderer3D::SetupVertex(const Polygon* poly, int vid, const Vertex* vtx,
                               u32 vtxattr, u32 texorigin, u32* vptr) const
{
    u32 z = poly->FinalZ[vid];
    const u32 w = poly->FinalW[vid];
    const u32 alpha = (poly->Attr >> 16) & 0x1F;

    u32 zshift = 0;
    while (z > 0xFFFF) { z >>= 1; zshift++; }

    *vptr++ = static_cast<u32>(vtx->FinalPosition[0]) | (static_cast<u32>(vtx->FinalPosition[1]) << 16);
    *vptr++ = z | (w << 16);
    *vptr++ = (vtx->FinalColor[0] >> 1) |
              ((vtx->FinalColor[1] >> 1) << 8) |
              ((vtx->FinalColor[2] >> 1) << 16) |
              (alpha << 24);
    *vptr++ = static_cast<u16>(vtx->TexCoords[0]) | (static_cast<u16>(vtx->TexCoords[1]) << 16);
    *vptr++ = vtxattr | (zshift << 16);
    *vptr++ = texorigin;
    *vptr++ = TextureWidth(poly->TexParam) | (TextureHeight(poly->TexParam) << 16);
    return vptr;
}

bool GLRenderer3D::BuildPolygons(RendererPolygon* polygons, int npolys)
{
    u32* vptr = &VertexBuffer[0];
    u32 vidx = 0;
    u32 iidx = 0;

    u32 curtexparam = 0;
    u32 curtexpal = 0;
    u32 curtexorigin = 0xFFFFFFFFu;

    int builtPolys = 0;
    for (int i = 0; i < npolys; i++)
    {
        RendererPolygon* rp = &polygons[i];
        Polygon* poly = rp->PolyData;

        rp->IndicesOffset = iidx;
        rp->NumIndices = 0;

        const u32 vidx_first = vidx;
        const u32 polyattr = poly->Attr;
        const u32 texparam = poly->TexParam & ~0xC00F0000u;
        const u32 texpal = poly->TexPalette;
        const u32 alpha = (polyattr >> 16) & 0x1F;
        const u32 texrepeat = (poly->TexParam >> 16) & 0xFu;

        // Pack repeat/flip bits into unused bits 0..3 of vtxattr, preserving all 6 PolygonID bits (24..29).
        u32 vtxattr = (polyattr & 0x3F00C8F0u) | texrepeat;
        if (poly->FacingView) vtxattr |= (1u << 8);
        if (poly->WBuffer)    vtxattr |= (1u << 9);

        if ((texparam != curtexparam) || (texpal != curtexpal))
        {
            const u32 textype = (texparam >> 26) & 0x7;
            if (TexEnable && (textype != 0))
            {
                if (!TexAtlas.GetTexture(texparam, texpal, curtexorigin))
                    return false;
            }
            else
            {
                curtexorigin = 0xFFFFFFFFu;
            }
            curtexparam = texparam;
            curtexpal = texpal;
        }

        if (poly->Type == 1)
        {
            if (vidx + 2 > MaxVertices || iidx + 2 > MaxIndices) break;
            rp->PrimType = GL_LINES;
            u32 lastx = 0, lasty = 0;
            int nout = 0;
            for (u32 j = 0; j < poly->NumVertices; j++)
            {
                Vertex* vtx = poly->Vertices[j];
                if (j > 0 && lastx == static_cast<u32>(vtx->FinalPosition[0]) &&
                    lasty == static_cast<u32>(vtx->FinalPosition[1]))
                    continue;
                lastx = vtx->FinalPosition[0];
                lasty = vtx->FinalPosition[1];
                vptr = SetupVertex(poly, j, vtx, vtxattr, curtexorigin, vptr);
                IndexBuffer[iidx++] = static_cast<u16>(vidx);
                rp->NumIndices++;
                vidx++;
                nout++;
                if (nout >= 2) break;
            }
        }
        else if (poly->NumVertices == 3)
        {
            if (vidx + 3 > MaxVertices || iidx + 3 > MaxIndices) break;
            rp->PrimType = GL_TRIANGLES;
            for (int j = 0; j < 3; j++)
            {
                vptr = SetupVertex(poly, j, poly->Vertices[j], vtxattr, curtexorigin, vptr);
                vidx++;
            }
            IndexBuffer[iidx++] = static_cast<u16>(vidx_first);
            IndexBuffer[iidx++] = static_cast<u16>(vidx - 2);
            IndexBuffer[iidx++] = static_cast<u16>(vidx - 1);
            rp->NumIndices += 3;
        }
        else
        {
            const u32 neededVerts = BetterPolygons ? (poly->NumVertices + 1) : poly->NumVertices;
            const u32 neededIndices = BetterPolygons ? (poly->NumVertices * 3)
                : (poly->NumVertices >= 2 ? (poly->NumVertices - 2) * 3 : 0);
            if (vidx + neededVerts > MaxVertices || iidx + neededIndices > MaxIndices) break;
            rp->PrimType = GL_TRIANGLES;
            if (!BetterPolygons)
            {
                for (u32 j = 0; j < poly->NumVertices; j++)
                {
                    vptr = SetupVertex(poly, j, poly->Vertices[j], vtxattr, curtexorigin, vptr);
                    if (j >= 2)
                    {
                        IndexBuffer[iidx++] = static_cast<u16>(vidx_first);
                        IndexBuffer[iidx++] = static_cast<u16>(vidx - 1);
                        IndexBuffer[iidx++] = static_cast<u16>(vidx);
                        rp->NumIndices += 3;
                    }
                    vidx++;
                }
            }
            else
            {
                u32 cX = 0, cY = 0;
                float cZ = 0.0f, cW = 0.0f;
                float cR = 0.0f, cG = 0.0f, cB = 0.0f;
                float cS = 0.0f, cT = 0.0f;

                for (u32 j = 0; j < poly->NumVertices; j++)
                {
                    Vertex* vtx = poly->Vertices[j];
                    cX += vtx->HiresPosition[0];
                    cY += vtx->HiresPosition[1];
                    const float fw = std::max(1.0f, static_cast<float>(poly->FinalW[j]) * poly->NumVertices);
                    cW += 1.0f / fw;
                    if (poly->WBuffer) cZ += poly->FinalZ[j] / fw;
                    else               cZ += poly->FinalZ[j];
                    cR += (vtx->FinalColor[0] >> 1) / fw;
                    cG += (vtx->FinalColor[1] >> 1) / fw;
                    cB += (vtx->FinalColor[2] >> 1) / fw;
                    cS += vtx->TexCoords[0] / fw;
                    cT += vtx->TexCoords[1] / fw;
                }

                cX /= poly->NumVertices;
                cY /= poly->NumVertices;
                cW = (cW > 0.0f) ? (1.0f / cW) : 1.0f;
                if (poly->WBuffer) cZ *= cW;
                else               cZ /= poly->NumVertices;
                cR *= cW; cG *= cW; cB *= cW;
                cS *= cW; cT *= cW;
                cX = (cX * ScaleFactor) >> 4;
                cY = (cY * ScaleFactor) >> 4;

                u32 z = static_cast<u32>(std::max(0.0f, cZ));
                u32 zshift = 0;
                while (z > 0xFFFF) { z >>= 1; zshift++; }

                *vptr++ = cX | (cY << 16);
                *vptr++ = z | (static_cast<u32>(cW) << 16);
                *vptr++ = static_cast<u32>(cR) |
                          (static_cast<u32>(cG) << 8) |
                          (static_cast<u32>(cB) << 16) |
                          (alpha << 24);
                *vptr++ = static_cast<u16>(static_cast<s16>(cS)) |
                          (static_cast<u16>(static_cast<s16>(cT)) << 16);
                *vptr++ = vtxattr | (zshift << 16);
                *vptr++ = curtexorigin;
                *vptr++ = TextureWidth(texparam) | (TextureHeight(texparam) << 16);
                vidx++;

                for (u32 j = 0; j < poly->NumVertices; j++)
                {
                    vptr = SetupVertex(poly, j, poly->Vertices[j], vtxattr, curtexorigin, vptr);
                    if (j >= 1)
                    {
                        IndexBuffer[iidx++] = static_cast<u16>(vidx_first);
                        IndexBuffer[iidx++] = static_cast<u16>(vidx - 1);
                        IndexBuffer[iidx++] = static_cast<u16>(vidx);
                        rp->NumIndices += 3;
                    }
                    vidx++;
                }
                IndexBuffer[iidx++] = static_cast<u16>(vidx_first);
                IndexBuffer[iidx++] = static_cast<u16>(vidx - 1);
                IndexBuffer[iidx++] = static_cast<u16>(vidx_first + 1);
                rp->NumIndices += 3;
            }
        }
        builtPolys = i + 1;
    }

    if (builtPolys < npolys)
    {
        NumFinalPolys = builtPolys;
        if (NumOpaqueFinalPolys >= builtPolys)
            NumOpaqueFinalPolys = -1;
    }
    NumVertices = vidx;
    NumIndices = iidx;
    return true;
}

int GLRenderer3D::RenderSinglePolygon(int i) noexcept
{
    const RendererPolygon* rp = &PolygonList[i];
    glDrawElements(rp->PrimType, rp->NumIndices, GL_UNSIGNED_SHORT,
                   reinterpret_cast<void*>(static_cast<uintptr_t>(rp->IndicesOffset * 2)));
    FrameDrawCalls++;
    return 1;
}

int GLRenderer3D::RenderPolygonBatch(int i) noexcept
{
    const RendererPolygon* rp = &PolygonList[i];
    const GLuint primtype = rp->PrimType;
    const u32 renderkey = rp->RenderKey;
    int numpolys = 0;
    u32 numindices = 0;

    for (int iend = i; iend < NumFinalPolys; iend++)
    {
        const RendererPolygon* cur_rp = &PolygonList[iend];
        if (cur_rp->PrimType != primtype) break;
        if (cur_rp->RenderKey != renderkey) break;
        numpolys++;
        numindices += cur_rp->NumIndices;
    }

    glDrawElements(primtype, numindices, GL_UNSIGNED_SHORT,
                   reinterpret_cast<void*>(static_cast<uintptr_t>(rp->IndicesOffset * 2)));
    FrameDrawCalls++;
    return numpolys;
}

void GLRenderer3D::RenderSceneChunk()
{
    const bool wbuffer = GPU3D.RenderPolygonRAM[0]->WBuffer;
    UseRenderShader(wbuffer);

    const bool fogenable = (GPU3D.RenderDispCnt & (1 << 7)) != 0;

    // Bind the single atlas texture once for the entire frame.
    glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, TexAtlas.GetTextureID());

    // Pass 1: opaque pixels
    SetRenderMode(RenderMode_Opaque);
    SetDrawMasks(true, true, true, fogenable, false);
    SetDepthMask(true);
    SetDepthFunc(GL_LESS);

    glBindVertexArray(VertexArrayID[StreamSlot]);

    for (int i = 0; i < NumFinalPolys; )
    {
        RendererPolygon* rp = &PolygonList[i];
        if (rp->PolyData->IsShadowMask || rp->PolyData->Translucent) { i++; continue; }

        SetDepthFunc((rp->PolyData->Attr & (1 << 14)) ? GL_LEQUAL : GL_LESS);
        const u32 polyid = (rp->PolyData->Attr >> 24) & 0x3F;
        SetStencilState(GL_ALWAYS, polyid, 0xFF, GL_KEEP, GL_KEEP, GL_REPLACE, 0xFF);
        i += RenderPolygonBatch(i);
    }

    SetBlendEnabled(true);
    glBlendEquationSeparate(GL_FUNC_ADD, GL_MAX);
    if (GPU3D.RenderDispCnt & (1 << 3))
        glBlendFuncSeparate(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA, GL_ONE, GL_ONE);
    else
        glBlendFuncSeparate(GL_ONE, GL_ZERO, GL_ONE, GL_ONE);

    if (NumOpaqueFinalPolys > -1)
    {
        ShadowMaskDirty = false;
        // Pass 2: translucent pixels against transparent clear plane
        if ((GPU3D.RenderClearAttr1 & 0x001F0000) == 0)
        {
            ShadowMaskDirty = true;
            SetBlendEnabled(false);
            for (int i = 0; i < NumFinalPolys; )
            {
                RendererPolygon* rp = &PolygonList[i];
                if (rp->PolyData->IsShadowMask)
                {
                    SetRenderMode(RenderMode_ShadowMask);
                    SetBlendEnabled(false);
                    SetDrawMasks(false, false, false, false, false);
                    SetDepthMask(false);
                    SetDepthFunc(GL_LESS);
                    SetStencilState(GL_EQUAL, 0xFF, 0xFF, GL_KEEP, GL_INVERT, GL_KEEP, 0x01);
                    i += RenderPolygonBatch(i);
                }
                else if (rp->PolyData->Translucent)
                {
                    const bool needopaque = ((rp->PolyData->Attr & 0x001F0000) == 0x001F0000);
                    const u32 polyattr = rp->PolyData->Attr;
                    const u32 polyid = (polyattr >> 24) & 0x3F;
                    SetDepthFunc((polyattr & (1 << 14)) ? GL_LEQUAL : GL_LESS);

                    if (needopaque)
                    {
                        SetRenderMode(RenderMode_Opaque);
                        SetBlendEnabled(false);
                        SetDrawMasks(true, true, true, fogenable, false);
                        SetStencilState(GL_ALWAYS, polyid, 0xFF, GL_KEEP, GL_KEEP, GL_REPLACE, 0xFF);
                        SetDepthMask(true);
                        RenderSinglePolygon(i);
                    }

                    SetRenderMode(RenderMode_Translucent);
                    const bool transfog = (!(polyattr & (1 << 15))) && fogenable;

                    if (rp->PolyData->IsShadow)
                    {
                        const u32 clrpolyid = (GPU3D.RenderClearAttr1 >> 24) & 0x3F;
                        if (polyid != clrpolyid) { i++; continue; }

                        SetBlendEnabled(true);
                        SetDrawMasks(true, false, false, transfog && HasIndexedColorMask, false);
                        SetStencilState(GL_EQUAL, 0xFE, 0xFF, GL_KEEP, GL_KEEP, GL_INVERT, ~(0x40u | polyid));
                        SetDepthMask((polyattr & (1 << 11)) != 0);
                        i += needopaque ? RenderSinglePolygon(i) : RenderPolygonBatch(i);
                    }
                    else
                    {
                        SetBlendEnabled(false);
                        SetDrawMasks(true, false, false, transfog && HasIndexedColorMask, false);
                        SetStencilState(GL_EQUAL, 0xFF, 0xFE, GL_KEEP, GL_KEEP, GL_INVERT, ~(0x40u | polyid));
                        SetDepthMask((polyattr & (1 << 11)) != 0);
                        i += needopaque ? RenderSinglePolygon(i) : RenderPolygonBatch(i);
                    }
                }
                else
                {
                    i++;
                }
            }
            SetBlendEnabled(true);
            if (CachedStencilWriteMask != 0xFF)
            {
                CachedStencilWriteMask = 0xFF;
                glStencilMask(0xFF);
            }
        }

        // Pass 3: translucent pixels
        for (int i = 0; i < NumFinalPolys; )
        {
            RendererPolygon* rp = &PolygonList[i];
            if (rp->PolyData->IsShadowMask)
            {
                if (CachedStencilWriteMask != 0x80)
                {
                    CachedStencilWriteMask = 0x80;
                    glStencilMask(0x80);
                }
                if (ShadowMaskDirty)
                {
                    glClear(GL_STENCIL_BUFFER_BIT);
                }
                ShadowMaskDirty = true;
                SetRenderMode(RenderMode_ShadowMask);
                SetBlendEnabled(false);
                SetDrawMasks(false, false, false, false, false);
                SetDepthMask(false);
                SetDepthFunc(GL_LESS);
                SetStencilState(GL_ALWAYS, 0x80, 0x80, GL_KEEP, GL_REPLACE, GL_KEEP, 0x80);
                i += RenderPolygonBatch(i);
            }
            else if (rp->PolyData->Translucent)
            {
                const bool needopaque = ((rp->PolyData->Attr & 0x001F0000) == 0x001F0000);
                const u32 polyattr = rp->PolyData->Attr;
                const u32 polyid = (polyattr >> 24) & 0x3F;
                SetDepthFunc((polyattr & (1 << 14)) ? GL_LEQUAL : GL_LESS);

                if (needopaque)
                {
                    SetRenderMode(RenderMode_Opaque);
                    SetBlendEnabled(false);
                    SetDrawMasks(true, true, true, fogenable, false);
                    SetStencilState(GL_ALWAYS, polyid, 0xFF, GL_KEEP, GL_KEEP, GL_REPLACE, 0xFF);
                    SetDepthMask(true);
                    RenderSinglePolygon(i);
                }

                SetRenderMode(RenderMode_Translucent);
                const bool transfog = (!(polyattr & (1 << 15))) && fogenable;

                if (rp->PolyData->IsShadow)
                {
                    SetBlendEnabled(false);
                    SetDrawMasks(false, false, false, false, false);
                    SetDepthMask(false);
                    SetStencilState(GL_EQUAL, polyid, 0x3F, GL_KEEP, GL_KEEP, GL_ZERO, 0x80);
                    RenderSinglePolygon(i);

                    SetBlendEnabled(true);
                    SetDrawMasks(true, false, false, transfog && HasIndexedColorMask, false);
                    SetStencilState(GL_EQUAL, 0xC0u | polyid, 0x80, GL_KEEP, GL_KEEP, GL_REPLACE, 0x7F);
                    SetDepthMask((polyattr & (1 << 11)) != 0);
                    i += RenderSinglePolygon(i);
                }
                else
                {
                    SetBlendEnabled(true);
                    SetDrawMasks(true, false, false, transfog && HasIndexedColorMask, false);
                    SetStencilState(GL_NOTEQUAL, 0x40u | polyid, 0x7F, GL_KEEP, GL_KEEP, GL_REPLACE, 0x7F);
                    SetDepthMask((polyattr & (1 << 11)) != 0);
                    i += needopaque ? RenderSinglePolygon(i) : RenderPolygonBatch(i);
                }
            }
            else
            {
                i++;
            }
        }
    }

    if (fogenable)
    {
        SetDrawMasks(true, false, false, false, false);
        SetBlendEnabled(true);
        glBlendEquationSeparate(GL_FUNC_ADD, GL_FUNC_ADD);
        SetDepthFunc(GL_ALWAYS);
        SetDepthMask(false);
        SetStencilState(GL_ALWAYS, 0, 0, GL_KEEP, GL_KEEP, GL_KEEP, 0);

        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, DepthBufferTex);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, AttrBufferTex);
        glBindVertexArray(ClearVertexArrayID);

        glUseProgram(FinalPassFogShader);
        if (GPU3D.RenderDispCnt & (1 << 6))
            glBlendFuncSeparate(GL_ZERO, GL_ONE, GL_CONSTANT_COLOR, GL_ONE_MINUS_SRC_ALPHA);
        else
            glBlendFuncSeparate(GL_CONSTANT_COLOR, GL_ONE_MINUS_SRC_ALPHA, GL_CONSTANT_COLOR, GL_ONE_MINUS_SRC_ALPHA);

        const u32 c = GPU3D.RenderFogColor;
        glBlendColor(
            static_cast<float>(c & 0x1F) / 31.0f,
            static_cast<float>((c >> 5) & 0x1F) / 31.0f,
            static_cast<float>((c >> 10) & 0x1F) / 31.0f,
            static_cast<float>((c >> 16) & 0x1F) / 31.0f);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        FrameDrawCalls++;
        glActiveTexture(GL_TEXTURE0);
    }
}

void GLRenderer3D::StartReadback()
{
    glBindFramebuffer(GL_READ_FRAMEBUFFER, MainFramebuffer);
    glReadBuffer(GL_COLOR_ATTACHMENT0);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, ReadbackPBO[ReadbackWriteIdx]);
    glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, nullptr);
    glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);

    if (ReadbackSync[ReadbackWriteIdx])
    {
        glDeleteSync(ReadbackSync[ReadbackWriteIdx]);
        ReadbackSync[ReadbackWriteIdx] = nullptr;
    }
    ReadbackSync[ReadbackWriteIdx] = glFenceSync(GL_SYNC_GPU_COMMANDS_COMPLETE, 0);
    glFlush();
    HasPendingReadback = true;
}

void GLRenderer3D::ConvertRgbaToRgb6A5(const uint8_t* src, u32* dst, size_t count) noexcept
{
    const auto* src32 = reinterpret_cast<const uint32_t*>(src);
    size_t i = 0;
#if defined(__ARM_NEON) || defined(__ARM_NEON__)
    const uint32x4_t maskRgb = vdupq_n_u32(0x003F3F3Fu);
    const uint32x4_t maskA = vdupq_n_u32(0x1F000000u);
    for (; i + 16 <= count; i += 16)
    {
        __builtin_prefetch(&src32[i + 64], 0, 0);
        const uint32x4_t p0 = vld1q_u32(&src32[i + 0]);
        const uint32x4_t p1 = vld1q_u32(&src32[i + 4]);
        const uint32x4_t p2 = vld1q_u32(&src32[i + 8]);
        const uint32x4_t p3 = vld1q_u32(&src32[i + 12]);
        vst1q_u32(&dst[i + 0], vorrq_u32(vandq_u32(vshrq_n_u32(p0, 2), maskRgb), vandq_u32(vshrq_n_u32(p0, 3), maskA)));
        vst1q_u32(&dst[i + 4], vorrq_u32(vandq_u32(vshrq_n_u32(p1, 2), maskRgb), vandq_u32(vshrq_n_u32(p1, 3), maskA)));
        vst1q_u32(&dst[i + 8], vorrq_u32(vandq_u32(vshrq_n_u32(p2, 2), maskRgb), vandq_u32(vshrq_n_u32(p2, 3), maskA)));
        vst1q_u32(&dst[i + 12], vorrq_u32(vandq_u32(vshrq_n_u32(p3, 2), maskRgb), vandq_u32(vshrq_n_u32(p3, 3), maskA)));
    }
    for (; i + 4 <= count; i += 4)
    {
        const uint32x4_t px = vld1q_u32(&src32[i]);
        vst1q_u32(&dst[i], vorrq_u32(vandq_u32(vshrq_n_u32(px, 2), maskRgb), vandq_u32(vshrq_n_u32(px, 3), maskA)));
    }
#endif
    for (; i < count; ++i)
    {
        const u32 px = src32[i];
        dst[i] = ((px >> 2) & 0x003F3F3Fu) | ((px >> 3) & 0x1F000000u);
    }
}

void GLRenderer3D::MaybeLogPerfStats()
{
    const int64_t now = SteadyNowNs();
    if (now - PerfLastLogNs < 5000000000LL) return;
    PerfLastLogNs = now;

    if (PerfFrames > 0)
    {
        const double inv = 1.0 / (static_cast<double>(PerfFrames) * 1e6);
        const double avgDraws = static_cast<double>(PerfDrawCalls) / PerfFrames;
        const double avgPolys = static_cast<double>(PerfPolys) / PerfFrames;
        const double avgVerts = static_cast<double>(PerfVerts) / PerfFrames;
        const auto ts = TexAtlas.ConsumeStats();
        Log(LogLevel::Info,
            "PerfGL3D | frames=%u (ident=%u) | tex=%.2fms build=%.2fms draw=%.2fms kick=%.2fms wait=%.2fms conv=%.2fms | draws=%.1f polys=%.0f verts=%.0f | atlas hits=%llu miss=%llu inv=%llu rst=%llu entries=%llu mem=%.1fMiB\n",
            PerfFrames, PerfIdenticalSkips,
            PerfTexUpdateNs * inv,
            PerfBuildNs * inv,
            PerfDrawNs * inv,
            PerfReadbackKickNs * inv,
            PerfWaitNs * inv,
            PerfConvertNs * inv,
            avgDraws, avgPolys, avgVerts,
            static_cast<unsigned long long>(ts.Hits),
            static_cast<unsigned long long>(ts.Misses),
            static_cast<unsigned long long>(ts.Invalidations),
            static_cast<unsigned long long>(ts.AtlasResets),
            static_cast<unsigned long long>(ts.CacheEntries),
            static_cast<double>(ts.AtlasBytes) / (1024.0 * 1024.0));
    }
    PerfFrames = 0;
    PerfIdenticalSkips = 0;
    PerfTexUpdateNs = PerfBuildNs = PerfDrawNs = PerfReadbackKickNs = PerfWaitNs = PerfConvertNs = 0;
    PerfDrawCalls = PerfPolys = PerfVerts = 0;
}

void GLRenderer3D::RenderFrame()
{
    if (!EnsureInitialized())
    {
        if (!LoggedInitFailure)
        {
            LoggedInitFailure = true;
            Log(LogLevel::Error, "GLES3 3D: initialization failed, falling back to SoftRenderer3D\n");
        }
        return;
    }

    TexAtlas.BeginFrame();
    const int64_t t0 = SteadyNowNs();

    u8 clrBitmapDirty = 0;
    const bool texChanged = TexAtlas.Update(clrBitmapDirty);
    const int64_t t1 = SteadyNowNs();
    PerfTexUpdateNs += (t1 - t0);

    if (!texChanged && GPU3D.RenderFrameIdentical && ReadbackValid)
    {
        PerfIdenticalSkips++;
        MaybeLogPerfStats();
        return;
    }

    // Skip GPU work and PBO readback entirely on empty transparent 3D frames (pure 2D scenes).
    if (GPU3D.RenderNumPolygons == 0 &&
        (GPU3D.RenderDispCnt & (1u << 14)) == 0 &&
        (GPU3D.RenderClearAttr1 & 0x001F0000u) == 0)
    {
        HasPendingReadback = false;
        ReadbackValid = false;
        memset(ReadbackBuffer, 0, sizeof(ReadbackBuffer));
        MaybeLogPerfStats();
        return;
    }

    PerfFrames++;
    FrameDrawCalls = 0;
    ResetFrameStateCache();

    StreamSlot = (StreamSlot + 1) % kStreamSlots;

    ClearBitmapDirty |= clrBitmapDirty;
    if (GPU3D.RenderDispCnt & (1 << 14))
    {
        if (ClearBitmapDirty & (1 << 0))
        {
            const u16* vram = reinterpret_cast<const u16*>(&GPU.VRAMFlat_Texture[0x40000]);
            for (int i = 0; i < 256 * 256; i++)
            {
                const u16 color = vram[i];
                u32 r = (color << 1) & 0x3E; if (r) r++;
                u32 g = (color >> 4) & 0x3E; if (g) g++;
                u32 b = (color >> 9) & 0x3E; if (b) b++;
                const u32 a = (color & 0x8000) ? 31u : 0u;
                ClearBitmap[0][i] = r | (g << 8) | (b << 16) | (a << 24);
            }
            glBindTexture(GL_TEXTURE_2D, ClearBitmapTex[0]);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 256, GL_RGBA_INTEGER, GL_UNSIGNED_BYTE, ClearBitmap[0]);
        }
        if (ClearBitmapDirty & (1 << 1))
        {
            const u16* vram = reinterpret_cast<const u16*>(&GPU.VRAMFlat_Texture[0x60000]);
            for (int i = 0; i < 256 * 256; i++)
            {
                const u16 val = vram[i];
                const u32 depth = ((val & 0x7FFF) * 0x200u) + 0x1FFu;
                const u32 fog = static_cast<u32>(val & 0x8000) << 9;
                ClearBitmap[1][i] = depth | fog;
            }
            glBindTexture(GL_TEXTURE_2D, ClearBitmapTex[1]);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 256, 256, GL_RED_INTEGER, GL_UNSIGNED_INT, ClearBitmap[1]);
        }
        ClearBitmapDirty = 0;
    }

    TexEnable = (GPU3D.RenderDispCnt & (1 << 0)) != 0;
    CurShaderID = -1;

    glBindFramebuffer(GL_READ_FRAMEBUFFER, 0);
    glBindFramebuffer(GL_DRAW_FRAMEBUFFER, MainFramebuffer);
    glViewport(0, 0, ScreenW, ScreenH);

    UpdateShaderConfig(StreamSlot);

    SetBlendEnabled(false);
    SetDrawMasks(true, true, true, true, true);
    SetDepthMask(true);
    SetDepthFunc(GL_ALWAYS);
    SetStencilState(GL_ALWAYS, 0xFF, 0xFF, GL_REPLACE, GL_REPLACE, GL_REPLACE, 0xFF);

    if (GPU3D.RenderDispCnt & (1 << 14))
    {
        glUseProgram(ClearShaderBitmap);
        const u32 polyid = (GPU3D.RenderClearAttr1 >> 24) & 0x3F;
        const u8 xoff = (GPU3D.RenderClearAttr2 >> 16) & 0xFF;
        const u8 yoff = (GPU3D.RenderClearAttr2 >> 24) & 0xFF;
        glUniform2f(ClearBitmapULoc[0], static_cast<float>(xoff) / 256.0f, static_cast<float>(yoff) / 256.0f);
        glUniform1ui(ClearBitmapULoc[1], polyid);
        glActiveTexture(GL_TEXTURE0);
        glBindTexture(GL_TEXTURE_2D, ClearBitmapTex[0]);
        glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, ClearBitmapTex[1]);
        glBindVertexArray(ClearVertexArrayID);
        glDrawArrays(GL_TRIANGLES, 0, 6);
        FrameDrawCalls++;
    }
    else
    {
        // Use hardware fast-clears (LOAD_OP_CLEAR on Mali/Adreno TBDR) instead of a fullscreen quad.
        const float clearColor[4] = {
            static_cast<float>(GPU3D.RenderClearAttr1 & 0x1Fu) / 31.0f,
            static_cast<float>((GPU3D.RenderClearAttr1 >> 5) & 0x1Fu) / 31.0f,
            static_cast<float>((GPU3D.RenderClearAttr1 >> 10) & 0x1Fu) / 31.0f,
            static_cast<float>((GPU3D.RenderClearAttr1 >> 16) & 0x1Fu) / 31.0f
        };
        const u32 fog = (GPU3D.RenderClearAttr1 >> 15) & 0x1u;
        const u32 polyid = (GPU3D.RenderClearAttr1 >> 24) & 0x3Fu;
        const float clearAttr[4] = {
            static_cast<float>(polyid) / 63.0f,
            0.0f,
            static_cast<float>(fog),
            1.0f
        };
        const u32 z = ((GPU3D.RenderClearAttr2 & 0x7FFFu) * 0x200u) + 0x1FFu;
        const float clearDepth = static_cast<float>(z) / 16777216.0f;
        glClearBufferfv(GL_COLOR, 0, clearColor);
        glClearBufferfv(GL_COLOR, 1, clearAttr);
        glClearBufferfi(GL_DEPTH_STENCIL, 0, clearDepth, static_cast<GLint>(polyid));
    }

    const int64_t t2 = SteadyNowNs();
    int npolys = 0;
    if (GPU3D.RenderNumPolygons > 0)
    {
        int firsttrans = -1;
        for (u32 i = 0; i < GPU3D.RenderNumPolygons; i++)
        {
            if (GPU3D.RenderPolygonRAM[i]->Degenerate) continue;
            SetupPolygon(&PolygonList[npolys], GPU3D.RenderPolygonRAM[i]);
            if (firsttrans < 0 && GPU3D.RenderPolygonRAM[i]->Translucent)
                firsttrans = npolys;
            npolys++;
        }
        NumFinalPolys = npolys;
        NumOpaqueFinalPolys = firsttrans;

        if (npolys > 0)
        {
            bool built = BuildPolygons(&PolygonList[0], npolys);
            for (int retry = 0; !built && retry < 2; ++retry)
            {
                TexAtlas.GrowIfNeeded();
                NumVertices = 0;
                NumIndices = 0;
                built = BuildPolygons(&PolygonList[0], npolys);
            }
            if (built && NumVertices > 0 && NumIndices > 0)
            {
                glBindBuffer(GL_ARRAY_BUFFER, VertexBufferID[StreamSlot]);
                glBufferSubData(GL_ARRAY_BUFFER, 0, NumVertices * 7 * 4, VertexBuffer);
                glBindVertexArray(VertexArrayID[StreamSlot]);
                glBufferSubData(GL_ELEMENT_ARRAY_BUFFER, 0, NumIndices * 2, IndexBuffer);
            }
            else
            {
                NumVertices = 0;
                NumIndices = 0;
                npolys = 0;
            }
        }
    }
    const int64_t t3 = SteadyNowNs();
    PerfBuildNs += (t3 - t2);

    if (npolys > 0)
    {
        RenderSceneChunk();
        PerfPolys += npolys;
        PerfVerts += NumVertices;
    }

    // Discard transient depth/stencil and attr attachments so TBDR GPUs (Mali/Adreno)
    // skip writing them back to DRAM before the color PBO readback.
    static constexpr GLenum kDiscardAttachments[2] = {
        GL_DEPTH_STENCIL_ATTACHMENT,
        GL_COLOR_ATTACHMENT1
    };
    glInvalidateFramebuffer(GL_DRAW_FRAMEBUFFER, 2, kDiscardAttachments);

    const int64_t t4 = SteadyNowNs();
    PerfDrawNs += (t4 - t3) + (t2 - t1);
    PerfDrawCalls += FrameDrawCalls;

    StartReadback();
    const int64_t t5 = SteadyNowNs();
    PerfReadbackKickNs += (t5 - t4);

    MaybeLogPerfStats();
}

void GLRenderer3D::SkipRenderFrame()
{
    ReadbackValid = false;
}

void GLRenderer3D::FinishRendering()
{
    if (!HasPendingReadback || !Initialized || Failed) return;
    HasPendingReadback = false;

    const int64_t w0 = SteadyNowNs();
    const int idx = ReadbackWriteIdx;
    if (ReadbackSync[idx])
    {
        const GLenum waitRes = glClientWaitSync(ReadbackSync[idx], GL_SYNC_FLUSH_COMMANDS_BIT, 50000000ULL);
        glDeleteSync(ReadbackSync[idx]);
        ReadbackSync[idx] = nullptr;
        if (waitRes == GL_WAIT_FAILED || waitRes == GL_TIMEOUT_EXPIRED)
        {
            if (!ReadbackSyncErrorLogged)
            {
                ReadbackSyncErrorLogged = true;
                Log(LogLevel::Error, "GLES3 3D: readback sync wait returned 0x%x\n", waitRes);
            }
            return;
        }
    }
    const int64_t w1 = SteadyNowNs();
    PerfWaitNs += (w1 - w0);

    glBindBuffer(GL_PIXEL_PACK_BUFFER, ReadbackPBO[idx]);
    const auto* mapped = static_cast<const uint8_t*>(
        glMapBufferRange(GL_PIXEL_PACK_BUFFER, 0, 256 * 192 * 4, GL_MAP_READ_BIT));
    if (mapped)
    {
        ConvertRgbaToRgb6A5(mapped, ReadbackBuffer, 256 * 192);
        glUnmapBuffer(GL_PIXEL_PACK_BUFFER);
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        ReadbackValid = true;
    }
    else
    {
        glBindBuffer(GL_PIXEL_PACK_BUFFER, 0);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, MainFramebuffer);
        glReadBuffer(GL_COLOR_ATTACHMENT0);
        glReadPixels(0, 0, 256, 192, GL_RGBA, GL_UNSIGNED_BYTE, TempReadback);
        ConvertRgbaToRgb6A5(TempReadback, ReadbackBuffer, 256 * 192);
        ReadbackValid = true;
    }
    const int64_t w2 = SteadyNowNs();
    PerfConvertNs += (w2 - w1);

    ReadbackWriteIdx ^= 1;
}

u32* GLRenderer3D::GetLine(int line)
{
    if (GPU3D.AbortFrame || line < 0 || line >= 192)
    {
        memset(ScrolledLine, 0, sizeof(ScrolledLine));
        return ScrolledLine;
    }

    u32* rawline = &ReadbackBuffer[line * 256];
    const u16 xpos = GPU3D.RenderXPos;
    if (xpos == 0)
        return rawline;

    if (xpos & 0x100)
    {
        int i = 0;
        for (int j = xpos; j < 512 && i < 256; i++, j++)
            ScrolledLine[i] = 0;
        for (int j = 0; i < 256; i++, j++)
            ScrolledLine[i] = rawline[j];
    }
    else
    {
        int i = 0;
        for (int j = xpos; j < 256; i++, j++)
            ScrolledLine[i] = rawline[j];
        for (; i < 256; i++)
            ScrolledLine[i] = 0;
    }
    return ScrolledLine;
}

} // namespace melonDS

#endif // OGLRENDERER_ENABLED
