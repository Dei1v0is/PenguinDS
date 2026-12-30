/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    Modified by PenguinDS (2026-12-29): ported to GLSL ES 3.00 with clamped neighbor fetches.
*/
#pragma once

static const char* k3DFinalPassEdgeFS = R"(#version 300 es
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

bool isless(float a, float b)
{
    return a < b;
}

bool isgood(vec4 attr, float depth, int refPolyID, float refDepth)
{
    int polyid = int(attr.r * 63.0 + 0.5);
    return (polyid != refPolyID && isless(refDepth, depth));
}

void main()
{
    ivec2 maxCoord = ivec2(uScreenSize) - ivec2(1, 1);
    ivec2 coord = clamp(ivec2(gl_FragCoord.xy), ivec2(0, 0), maxCoord);
    int scale = 1;

    vec4 ret = vec4(0.0, 0.0, 0.0, 0.0);
    vec4 depth = texelFetch(DepthBuffer, coord, 0);
    vec4 attr = texelFetch(AttrBuffer, coord, 0);

    int polyid = clamp(int(attr.r * 63.0 + 0.5), 0, 63);

    if (attr.g != 0.0)
    {
        ivec2 cU = clamp(coord + ivec2(0, -scale), ivec2(0, 0), maxCoord);
        ivec2 cD = clamp(coord + ivec2(0, scale), ivec2(0, 0), maxCoord);
        ivec2 cL = clamp(coord + ivec2(-scale, 0), ivec2(0, 0), maxCoord);
        ivec2 cR = clamp(coord + ivec2(scale, 0), ivec2(0, 0), maxCoord);

        vec4 depthU = texelFetch(DepthBuffer, cU, 0);
        vec4 attrU = texelFetch(AttrBuffer, cU, 0);
        vec4 depthD = texelFetch(DepthBuffer, cD, 0);
        vec4 attrD = texelFetch(AttrBuffer, cD, 0);
        vec4 depthL = texelFetch(DepthBuffer, cL, 0);
        vec4 attrL = texelFetch(AttrBuffer, cL, 0);
        vec4 depthR = texelFetch(DepthBuffer, cR, 0);
        vec4 attrR = texelFetch(AttrBuffer, cR, 0);

        if (isgood(attrU, depthU.r, polyid, depth.r) ||
            isgood(attrD, depthD.r, polyid, depth.r) ||
            isgood(attrL, depthL.r, polyid, depth.r) ||
            isgood(attrR, depthR.r, polyid, depth.r))
        {
            ret.rgb = uEdgeColors[polyid >> 3].rgb;
            if ((uDispCnt & (1 << 4)) != 0)
                ret.a = 0.5;
            else
                ret.a = 1.0;
        }
    }

    oColor = ret;
}
)";
