#version 450
layout(set = 0, binding = 0) uniform sampler2D uTex;
layout(location = 0) in vec2 vUv;
layout(location = 0) out vec4 fragColor;

void main() {
    // El atlas se sube directamente en bytes BGRA8 como VK_FORMAT_R8G8B8A8_UNORM
    // (sin compute shader ni STORAGE_IMAGE_BIT), intercambiando R/B aqui como gl_renderer.
    vec4 c = texture(uTex, vUv);
    fragColor = vec4(c.b, c.g, c.r, 1.0);
}
