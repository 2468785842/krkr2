#version 450

// 按运动场把上一帧和下一帧反向/正向偏移到中间时刻后混合。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uPrev;
layout(set = 2, binding = 1) uniform sampler2D uNext;
layout(set = 2, binding = 2) uniform sampler2D uMotion;

layout(set = 3, binding = 0) uniform FiFlowParams {
    vec4 params; // x = phase
} p;

void main() {
    const float phase = clamp(p.params.x, 0.0, 1.0);
    const vec2 size = vec2(textureSize(uPrev, 0));
    const vec2 motion =
        (texture(uMotion, vUV).xy - 0.5) * 64.0;
    const vec2 uvPrev =
        clamp(vUV - motion * phase / size, vec2(0.0), vec2(1.0));
    const vec2 uvNext =
        clamp(vUV + motion * (1.0 - phase) / size, vec2(0.0), vec2(1.0));
    const vec4 a = texture(uPrev, uvPrev);
    const vec4 b = texture(uNext, uvNext);
    oColor = mix(a, b, phase);
}
