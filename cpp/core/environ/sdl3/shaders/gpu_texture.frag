#version 450

layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

// SDL_GPU 的 SPIR-V 约定：set 0/1 是顶点阶段的采样器与 uniform，片元阶段
// 对应 set 2/3（见 SDL_gpu_vulkan.c 的 descriptorSetLayouts 组装）。写错 set
// 在 Metal 上照样能跑，在 Vulkan 上则读到空描述符，所以片元采样器必须在 set 2。
layout(set = 2, binding = 0) uniform sampler2D uTexture;

void main() {
    oColor = texture(uTexture, vUV);
}
