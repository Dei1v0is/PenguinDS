/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    Modified by PenguinDS (2026-12-29): ported to GLSL ES 3.00 with texel-space
    coordinates for single-atlas texelFetch sampling and per-polygon wrap/mirror.
*/
#pragma once

static const char* k3DRenderVS = R"(#version 300 es
precision highp float;
precision highp int;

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

layout(location = 0) in uvec4 vPosition;
layout(location = 1) in uvec4 vColor;
layout(location = 2) in ivec2 vTexcoord;
layout(location = 3) in ivec3 vPolygonAttr;

smooth out vec4 fColor;
smooth out vec2 fTexcoord;
flat out ivec3 fPolygonAttr;

#ifdef WBuffer
smooth out float fZ;
#endif

void main()
{
    int attr = vPolygonAttr.x;
    int zshift = (attr >> 16) & 0x1F;

    vec4 fpos;
    fpos.xy = ((vec2(vPosition.xy) * 2.0) / uScreenSize) - 1.0;
#ifdef WBuffer
    fZ = float(vPosition.z << uint(zshift)) / 16777216.0;
    fpos.z = 0.0;
#else
    fpos.z = (float(vPosition.z << uint(zshift)) / 8388608.0) - 1.0;
#endif
    fpos.w = float(vPosition.w) / 65536.0;
    fpos.xyz *= fpos.w;

    fColor = vec4(vColor) / vec4(255.0, 255.0, 255.0, 31.0);
    fTexcoord = vec2(vTexcoord) * 0.0625;
    fPolygonAttr = vPolygonAttr;

    gl_Position = fpos;
}
)";
