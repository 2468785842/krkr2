#version 450

// Copy9Patch（9-patch 拉伸）：逐位复刻原 CPU 实现的两段算法。
//   mode 0：横向单行拉伸（TVPInterpStretchCopy）——固定 16.16 步进 + TVPBlendARGB；
//           同一模式带 step=65536 / repeatRow=1 时也用于 1:1 角块与"单行重复"。
//   mode 1：纵向/二维 BilinearWeight 重采样（TVPResampleImage(stSemiFastLinear)）——
//           权重由 CPU 按原 AxisParamCalculateAxis<BilinearWeight> 生成后上传成
//           两张 1 行 RGBA32F 表：uWX 按局部 x 索引、uWY 按局部 y 索引；
//           每个 texel = (w0, w1, start, len)。先纵向累加并截断到 0..255，再
//           横向累加并截断，和 CPU 的 samplingVertical → samplingHorizontal 同序。
//
// 槽序：C++ 侧 push 槽 0/1/2 → Vulkan binding 0/1/2（set 3）；MSL 也按首次使用
// 顺序分配 buffer(0/1/2)，因此 main 开头按 s0 → s1 → s2 读取；sampler 按
// uSrc → uWX → uWY 首次使用，C++ 的 bindings[0..2] 同序。
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;
layout(set = 2, binding = 1) uniform sampler2D uWX;
layout(set = 2, binding = 2) uniform sampler2D uWY;

layout(set = 3, binding = 0) uniform Slot0 {
    ivec4 g0; // 目标区域：xy = 原点、zw = 尺寸
} s0;
layout(set = 3, binding = 1) uniform Slot1 {
    ivec4 g1; // 源原点 xy、源区域宽高 zw
} s1;
layout(set = 3, binding = 2) uniform Slot2 {
    ivec4 g2; // 模式、行步进（16.16）、重复同一源行、横向恒等（仅 mode 1）
} s2;

uint byteOf(float v) { return uint(v * 255.0 + 0.5); }

uint packOf(vec4 c) {
    return (byteOf(c.w) << 24) | (byteOf(c.z) << 16) | (byteOf(c.y) << 8) |
        byteOf(c.x);
}

vec4 unpackOf(uint v) {
    return vec4(float((v >> 0) & 0xffu), float((v >> 8) & 0xffu),
                float((v >> 16) & 0xffu), float((v >> 24) & 0xffu)) /
        255.0;
}

uint pixelAt(ivec2 p, ivec2 size) {
    return packOf(texture(uSrc, (vec2(p) + 0.5) / vec2(size)));
}

// tvpgl.h 的 TVPBlendARGB(b, a, ratio)：按 16 位分量对做无符号整数插值。
uint blendARGB(uint b, uint a, uint ratio) {
    uint b2 = b & 0x00ff00ffu;
    uint t = (b2 + (((a & 0x00ff00ffu) - b2) * ratio >> 8)) & 0x00ff00ffu;
    b2 = (b & 0xff00ff00u) >> 8;
    return t +
        (((b2 + ((((a & 0xff00ff00u) >> 8) - b2) * ratio >> 8)) << 8) &
         0xff00ff00u);
}

void main() {
    // 首次使用顺序固定：uniform s0/s1/s2，随后 sampler uSrc → uWX → uWY。
    const ivec4 g0 = s0.g0;
    const ivec4 g1 = s1.g1;
    const ivec4 g2 = s2.g2;
    const ivec2 srcSize = textureSize(uSrc, 0);
    const ivec2 wxSize = textureSize(uWX, 0);
    const ivec2 wySize = textureSize(uWY, 0);
    const ivec2 local = ivec2(gl_FragCoord.xy) - g0.xy;
    uint result = 0u;
    if(g2.x == 0) {
        // 横向单行拉伸（或 1:1 / 单行重复）。
        const int sy = g1.y + (g2.z != 0 ? 0 : local.y);
        if(g1.z <= 1) {
            result = pixelAt(ivec2(g1.x, sy), srcSize);
        } else {
            const int srcstart = local.x * g2.y;
            const int blendx = (srcstart & 0xffff) >> 8;
            const int sp = srcstart >> 16;
            const uint b = pixelAt(ivec2(g1.x + sp, sy), srcSize);
            const uint a = pixelAt(ivec2(g1.x + sp + 1, sy), srcSize);
            result = blendARGB(b, a, uint(blendx));
        }
    } else {
        // BilinearWeight 重采样：先纵向、后横向，每级截断到 0..255。
        vec4 xm = vec4(0.0, 0.0, 0.0, 0.0);
        if(g2.w == 0)
            xm = texture(uWX, (vec2(float(local.x), 0.0) + 0.5) /
                                  vec2(wxSize));
        const vec4 ym = texture(
            uWY, (vec2(float(local.y), 0.0) + 0.5) / vec2(wySize));
        const int yStart = int(ym.z);
        const int yLen = int(ym.w);
        const int xStart = int(xm.z);
        const int xLen = int(xm.w);
        const float wx[2] = float[2](xm.x, xm.y);
        const float wy[2] = float[2](ym.x, ym.y);
        float acc[4] = float[4](0.0, 0.0, 0.0, 0.0);
        const int xTaps = (g2.w != 0) ? 1 : 2;
        for(int kx = 0; kx < xTaps; ++kx) {
            if(g2.w == 0 && kx >= xLen)
                break;
            const int sourceX = (g2.w != 0) ? (g1.x + local.x)
                                            : (g1.x + xStart + kx);
            float v[4] = float[4](0.0, 0.0, 0.0, 0.0);
            for(int ky = 0; ky < 2; ++ky) {
                if(ky >= yLen)
                    break;
                const uint p =
                    pixelAt(ivec2(sourceX, yStart + ky), srcSize);
                const float w = wy[ky];
                v[0] += float(p & 0xffu) * w;
                v[1] += float((p >> 8) & 0xffu) * w;
                v[2] += float((p >> 16) & 0xffu) * w;
                v[3] += float((p >> 24) & 0xffu) * w;
            }
            // samplingVertical 的截断（C 的 uint 强转等价于对非负值取整）。
            int work[4] = int[4](
                int(clamp(v[0], 0.0, 255.0)), int(clamp(v[1], 0.0, 255.0)),
                int(clamp(v[2], 0.0, 255.0)), int(clamp(v[3], 0.0, 255.0)));
            const float w = (g2.w != 0) ? 1.0 : wx[kx];
            for(int c = 0; c < 4; ++c)
                acc[c] += float(work[c]) * w;
        }
        const uint b = uint(int(clamp(acc[0], 0.0, 255.0)));
        const uint gg = uint(int(clamp(acc[1], 0.0, 255.0)));
        const uint r = uint(int(clamp(acc[2], 0.0, 255.0)));
        const uint a = uint(int(clamp(acc[3], 0.0, 255.0)));
        result = b | (gg << 8) | (r << 16) | (a << 24);
    }
    oColor = unpackOf(result);
}
