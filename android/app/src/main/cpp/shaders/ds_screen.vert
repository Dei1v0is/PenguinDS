#version 450
layout(location = 0) in vec2 aPos;
layout(location = 1) in vec2 aUv;
layout(location = 0) out vec2 vUv;

layout(push_constant) uniform PushConstants {
    uint preTransform; // 0=identity, 1=rot90, 2=rot180, 3=rot270
} pc;

void main() {
    vUv = aUv;
    vec2 p = aPos;
    if (pc.preTransform == 1u) {
        // ROTATE_90: display rotates CW 90, so pre-rotate CCW 90 in Y-down NDC.
        p = vec2(aPos.y, -aPos.x);
    } else if (pc.preTransform == 2u) {
        p = vec2(-aPos.x, -aPos.y);
    } else if (pc.preTransform == 3u) {
        // ROTATE_270: display rotates CCW 90, so pre-rotate CW 90 in Y-down NDC.
        p = vec2(-aPos.y, aPos.x);
    }
    gl_Position = vec4(p, 0.0, 1.0);
}
