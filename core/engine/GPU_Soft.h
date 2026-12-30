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

    Modified by PenguinDS (2026-12-15): added main-screen presentation setting.

    Modified by PenguinDS (2026-12-15): added controlled frame skipping.
*/

#ifndef GPU_SOFT_H
#define GPU_SOFT_H

#include "GPU.h"
#include "GPU2D_Soft.h"
#include "GPU3D_Soft.h"
#ifdef OGLRENDERER_ENABLED
#include "GPU3D_OpenGL.h"
#endif

namespace melonDS
{

class SoftRenderer : public Renderer
{
public:
    explicit SoftRenderer(melonDS::NDS& nds);
    ~SoftRenderer() override;
    bool Init() override { return true; }
    void Reset() override;
    void Stop() override;

    void PreSavestate() override;
    void PostSavestate() override;

    void SetRenderSettings(RendererSettings& settings) override;
    void SetFrameSkipped(bool skipped) override;
    void SetNextFrameSkipped(bool skipped) override;
    [[nodiscard]] bool IsCurrentFrameSkipped() const { return SkipFrame; }
    [[nodiscard]] bool IsNextFrameSkipped() const override { return SkipNextFrame; }

    void DrawScanline(u32 line) override;
    void DrawSprites(u32 line) override;
    void Start3DRendering() override;
    void Finish3DRendering() override;
    void SwapBuffers() override;

    void VBlank() override {};
    void VBlankEnd() override {};

    void AllocCapture(u32 bank, u32 start, u32 len) override {};
    void SyncVRAMCapture(u32 bank, u32 start, u32 len, bool complete) override {};

    bool GetFramebuffers(void** top, void** bottom) override;
    SoftRenderer3D::TexCacheStats GetTexCacheStats() const noexcept {
        return Rend3D ? static_cast<const SoftRenderer3D*>(Rend3D.get())->GetTexCacheStats()
                      : SoftRenderer3D::TexCacheStats{};
    }

    [[nodiscard]] bool IsHardware3DActive() const noexcept { return UseGL3D; }

private:
    friend class SoftRenderer2D;
    friend class SoftRenderer3D;

    Renderer3D* ActiveRend3D() noexcept;

    u32* Framebuffer[2][2];

    bool SkipFrame = false;
    bool SkipNextFrame = false;
    bool KeepMainScreenTop = false;
    bool DisablePostProcess = false;
    bool UseGL3D = false;
    bool GL3DFailed = false;
#ifdef OGLRENDERER_ENABLED
    std::unique_ptr<GLRenderer3D> GLRend3D;
#endif
    u32* Output3D;
    alignas(8) u32 Output2D[2][256];

    void DrawScanlineA(u32 line, u32* dst);
    void DrawScanlineB(u32 line, u32* dst);

    void DoCapture(u32 line);

    void ApplyMasterBrightness(u16 regval, u32* dst);
    void ExpandColor(u32* dst);
};

}

#endif // GPU_SOFT_H
