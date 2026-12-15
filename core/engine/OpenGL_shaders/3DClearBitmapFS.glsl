// Modified by PenguinDS (2026-12-15): GLSL ES 3.20 compatibility for the Android renderer.
#version 140

uniform usampler2D ClearBitmapColor;
uniform usampler2D ClearBitmapDepth;

uniform vec2 uClearBitmapOffset;
uniform uint uOpaquePolyID;

smooth in vec2 fTexcoord;

out vec4 oColor;
out vec4 oAttr;

void main()
{
    vec2 pos = fTexcoord + uClearBitmapOffset;

    vec4 color = vec4(texture(ClearBitmapColor, pos)) / vec4(63.0, 63.0, 63.0, 31.0);
    uint depth = texture(ClearBitmapDepth, pos).r;
    float fdepth = float(depth & 0xFFFFFFu) / 16777216.0;

    oColor = color;
    oAttr.r = float(uOpaquePolyID) / 63.0;
    oAttr.g = 0.0;
    oAttr.b = float(depth >> 24);
    oAttr.a = 1.0;
    gl_FragDepth = fdepth;
}
