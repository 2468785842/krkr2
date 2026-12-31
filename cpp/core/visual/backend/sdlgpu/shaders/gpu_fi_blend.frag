#version 450

// overlay 视频补帧：按相位混合相邻两帧。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uPrev;
layout(set = 2, binding = 1) uniform sampler2D uNext;

layout(set = 3, binding = 0) uniform FiBlendParams {
    vec4 params; // x = phase
} p;

void main() {
    const vec4 a = texture(uPrev, vUV);
    const vec4 b = texture(uNext, vUV);
    oColor = mix(a, b, clamp(p.params.x, 0.0, 1.0));
}
