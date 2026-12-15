// Modified by PenguinDS (2026-12-15): GLSL ES 3.20 compatibility for the Android renderer.
#version 140

in vec2 vPosition;

smooth out vec2 fTexcoord;

void main()
{
    gl_Position = vec4((vPosition * 2.0) - 1.0, 0.0, 1.0);
    fTexcoord = vPosition;
}
