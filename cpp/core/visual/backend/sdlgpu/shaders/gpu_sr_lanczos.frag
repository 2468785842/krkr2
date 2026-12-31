#version 450

// 可分离 Lanczos2 超分：第一趟水平放大到目标宽度，第二趟垂直放大到目标
// 高度。每趟 4 个抽头，权值实时计算，不依赖额外权重纹理。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;

layout(set = 3, binding = 0) uniform LanczosSize {
    vec4 size; // xy = input size, zw = output size
} p;

layout(set = 3, binding = 1) uniform LanczosDirection {
    vec4 dir; // x = 0 horizontal, 1 vertical
} d;

float lanczos2(float x) {
    const float a = 2.0;
    const float ax = abs(x);
    if(ax < 1e-5)
        return 1.0;
    if(ax >= a)
        return 0.0;
    const float pix = 3.14159265358979323846 * ax;
    return (sin(pix) / pix) * (sin(pix / a) / (pix / a));
}

void main() {
    const vec2 srcSize = p.size.xy;
    const vec2 dstSize = p.size.zw;
    const bool vertical = d.dir.x > 0.5;
    const vec2 coord = (gl_FragCoord.xy / dstSize) * srcSize - 0.5;
    const float center = vertical ? coord.y : coord.x;
    const int base = int(floor(center));
    vec4 sum = vec4(0.0);
    float weightSum = 0.0;
    for(int k = -1; k <= 2; ++k) {
        const int tap = base + k;
        const float w = lanczos2(center - float(tap));
        const vec2 pos = vertical
            ? vec2(gl_FragCoord.x, float(tap) + 0.5)
            : vec2(float(tap) + 0.5, gl_FragCoord.y);
        const vec2 clamped =
            clamp(pos, vec2(0.5), srcSize - vec2(0.5));
        // The vertical pass reads only the populated rows of a taller target.
        sum += texelFetch(uSrc, ivec2(clamped), 0) * w;
        weightSum += w;
    }
    oColor = clamp(sum / max(weightSum, 1e-6), vec4(0.0), vec4(1.0));
}
