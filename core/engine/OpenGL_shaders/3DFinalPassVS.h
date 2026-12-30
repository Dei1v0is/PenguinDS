/*
    Copyright 2016-2026 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    Modified by PenguinDS (2026-12-29): ported to GLSL ES 3.00.
*/
#pragma once

static const char* k3DFinalPassVS = R"(#version 300 es
precision highp float;

layout(location = 0) in vec2 vPosition;

void main()
{
    gl_Position = vec4(vPosition, 0.0, 1.0);
}
)";
