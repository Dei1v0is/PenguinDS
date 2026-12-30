/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    Modified by PenguinDS (2026-12-29): ported to GLSL ES 3.00 with single-atlas
    texelFetch sampling and exact per-polygon DS wrap/mirror/clamp (zero texture
    binds or wrap-mode batch breaks per frame).
*/
#pragma once

static const char* k3DRenderFS = R"(#version 300 es
precision highp float;
precision highp int;
precision highp usampler2D;

uniform usampler2D CurTexture;

layout(std140) uniform uConfig
{
    vec2 uScreenSize;
    int uDispCnt;
    int uAlphaRef;
    vec4 uToonColors[32];
    vec4 uEdgeColors[8];
    vec4 uFogColor;
    float uFogDensity[34];
    int uFogOffset;
    int uFogShift;
};

uniform int uRenderMode; // 0=opaque 1=translucent 2=shadowmask

smooth in vec4 fColor;
smooth in vec2 fTexcoord;
flat in ivec3 fPolygonAttr;

#ifdef WBuffer
smooth in float fZ;
#endif

layout(location = 0) out vec4 oColor;
layout(location = 1) out vec4 oAttr;

int WrapCoord(int c, int size, bool repeat, bool flip)
{
    if (!repeat)
        return clamp(c, 0, size - 1);
    if (!flip)
        return int(uint(c) & uint(size - 1));
    int dbl = size << 1;
    int m = int(uint(c) & uint(dbl - 1));
    return (m >= size) ? (dbl - 1 - m) : m;
}

mediump vec4 FinalColor()
{
    mediump vec4 col;
    mediump vec4 vcol = fColor;
    int blendmode = (fPolygonAttr.x >> 4) & 0x3;

    if (blendmode == 2)
    {
        if ((uDispCnt & (1 << 1)) == 0)
        {
            int tidx = clamp(int(vcol.r * 31.0), 0, 31);
            vcol.rgb = uToonColors[tidx].rgb;
        }
        else
        {
            vcol.rgb = vcol.rrr;
        }
    }

    if (fPolygonAttr.y < 0)
    {
        col = vcol;
    }
    else
    {
        int w = fPolygonAttr.z & 0xFFFF;
        int h = (fPolygonAttr.z >> 16) & 0xFFFF;
        int rep = fPolygonAttr.x;
        int tx = WrapCoord(int(floor(fTexcoord.x + 1e-5)), w, (rep & 1) != 0, (rep & 4) != 0);
        int ty = WrapCoord(int(floor(fTexcoord.y + 1e-5)), h, (rep & 2) != 0, (rep & 8) != 0);
        ivec2 origin = ivec2(fPolygonAttr.y & 0xFFFF, (fPolygonAttr.y >> 16) & 0xFFFF);
        mediump vec4 tcol = vec4(texelFetch(CurTexture, origin + ivec2(tx, ty), 0)) / vec4(63.0, 63.0, 63.0, 31.0);

        if ((blendmode & 1) != 0)
        {
            col.rgb = (tcol.rgb * tcol.a) + (vcol.rgb * (1.0 - tcol.a));
            col.a = vcol.a;
        }
        else
        {
            col = vcol * tcol;
        }
    }

    if (blendmode == 2)
    {
        if ((uDispCnt & (1 << 1)) != 0)
        {
            int tidx = clamp(int(vcol.r * 31.0), 0, 31);
            mediump vec3 tooncolor = uToonColors[tidx].rgb;
            col.rgb = min(col.rgb + tooncolor, vec3(1.0));
        }
    }

    return col;
}

void main()
{
    if (uRenderMode == 2)
    {
        oColor = vec4(0.0, 0.0, 0.0, 1.0);
        oAttr = vec4(0.0, 0.0, 0.0, 1.0);
    }
    else
    {
        mediump vec4 col = FinalColor();
        mediump float alphaDiscard = (float(uAlphaRef) + 0.5) / 31.0;
        if (uRenderMode == 0)
        {
            if (col.a < max(30.5 / 31.0, alphaDiscard)) discard;

            oAttr.r = float((fPolygonAttr.x >> 24) & 0x3F) / 63.0;
            oAttr.g = 0.0;
            oAttr.b = float((fPolygonAttr.x >> 15) & 0x1);
            oAttr.a = 1.0;
        }
        else
        {
            if (col.a < alphaDiscard) discard;
            if (col.a >= 30.5 / 31.0) discard;

            oAttr = vec4(0.0, 0.0, 0.0, 1.0);
        }

        oColor = col;
    }

#ifdef WBuffer
    gl_FragDepth = fZ;
#endif
}
)";
