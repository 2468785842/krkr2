#version 450

// Layer.gaussianBlur(radius, sigma) 的可分离两趟卷积：第一趟沿 x，第二趟沿 y。
// 复刻原 CPU 实现（LayerIntf.cpp 的 ApplyGaussianBlur）：
//   * 边界按 clamp 到 [0,w-1] / [0,h-1]；
//   * 每通道 float 累加（k 从 -radius 到 +radius 同序），水平趟后截断/钳制到
//     0..255 写进中间 RGBA8 纹理，垂直趟再累加并截断/钳制写回目标；
//   * 权重由 CPU 生成归一化一维高斯核后上传成 1 行 RGBA32F 表（r=权重）。
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;
layout(set = 2, binding = 1) uniform sampler2D uWeights;

// 槽 0：radius、vertical（0=水平 1=垂直）、宽、高。
layout(set = 3, binding = 0) uniform Params { ivec4 p; } u;

uint byteOf(float v) { return uint(v * 255.0 + 0.5); }

vec4 unpackOf(uint v) {
    return vec4(float((v >> 0) & 0xffu), float((v >> 8) & 0xffu),
                float((v >> 16) & 0xffu), float((v >> 24) & 0xffu)) / 255.0;
}

void main() {
    const ivec4 p = u.p;
    const ivec2 pos = ivec2(gl_FragCoord.xy);
    const int radius = p.x;
    const int vertical = p.y;
    const int width = p.z;
    const int height = p.w;
    const int count = 2 * radius + 1;
    const vec2 srcSize = vec2(float(width), float(height));
    // 与 CPU 一致，乘法和加法分别舍入。FMA 的末位差异会使每趟截断相差 1。
    precise vec4 sum = vec4(0.0);
    for(int k = -radius; k <= radius; ++k) {
        ivec2 sp = pos;
        if(vertical == 0)
            sp.x = clamp(pos.x + k, 0, width - 1);
        else
            sp.y = clamp(pos.y + k, 0, height - 1);
        const vec4 c = texture(uSrc, (vec2(sp) + 0.5) / srcSize);
        const float weight = texture(
            uWeights, vec2((float(k + radius) + 0.5) / float(count), 0.5)).r;
        sum[0] += float(byteOf(c.x)) * weight;
        sum[1] += float(byteOf(c.y)) * weight;
        sum[2] += float(byteOf(c.z)) * weight;
        sum[3] += float(byteOf(c.w)) * weight;
    }
    const uint b = uint(int(clamp(sum[0], 0.0, 255.0)));
    const uint g = uint(int(clamp(sum[1], 0.0, 255.0)));
    const uint r = uint(int(clamp(sum[2], 0.0, 255.0)));
    const uint a = uint(int(clamp(sum[3], 0.0, 255.0)));
    oColor = unpackOf(b | (g << 8) | (r << 16) | (a << 24));
}
