#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

// SDL_GPU 的 SPIR-V 约定：采样器在 set 0。
layout(set = 0, binding = 0) uniform sampler2D uTexture;

void main() {
    oColor = texture(uTexture, vUV);
}
