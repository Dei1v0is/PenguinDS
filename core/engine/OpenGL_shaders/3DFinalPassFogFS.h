/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    Modified by PenguinDS (2026-12-29): ported to GLSL ES 3.00 with clamped fog index.
*/
#pragma once

static const char* k3DFinalPassFogFS = R"(#version 300 es
precision highp float;
precision highp int;
precision highp sampler2D;

uniform sampler2D DepthBuffer;
uniform sampler2D AttrBuffer;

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

layout(location = 0) out vec4 oColor;

vec4 CalculateFog(float depth)
{
    int idepth = int(depth * 16777216.0);
    int densityid, densityfrac;

    if (idepth < uFogOffset)
    {
        densityid = 0;
        densityfrac = 0;
    }
    else
    {
        uint udepth = uint(idepth);
        udepth -= uint(uFogOffset);
        udepth = (udepth >> 2u) << uint(uFogShift);

        densityid = int(udepth >> 17u);
        if (densityid >= 32)
        {
            densityid = 32;
            densityfrac = 0;
        }
        else
        {
            densityfrac = int(udepth & 0x1FFFFu);
        }
    }

    densityid = clamp(densityid, 0, 32);
    float density = mix(uFogDensity[densityid], uFogDensity[densityid + 1], float(densityfrac) / 131072.0);

    return vec4(density, density, density, density);
}

void main()
{
    ivec2 maxCoord = ivec2(uScreenSize) - ivec2(1, 1);
    ivec2 coord = clamp(ivec2(gl_FragCoord.xy), ivec2(0, 0), maxCoord);

    vec4 ret = vec4(0.0, 0.0, 0.0, 0.0);
    vec4 depth = texelFetch(DepthBuffer, coord, 0);
    vec4 attr = texelFetch(AttrBuffer, coord, 0);

    if (attr.b != 0.0) ret = CalculateFog(depth.r);

    oColor = ret;
}
)";
