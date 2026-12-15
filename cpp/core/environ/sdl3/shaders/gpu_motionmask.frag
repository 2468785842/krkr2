#version 450

// motionplayer/emoteplayer 的遮罩 alpha 合成（对应原 CPU 的
// applyMotionAlphaMaskLike_0x6AF104）：
//   * 只改目标 alpha，RGB 原样保留；
//   * 源 alpha 取自蒙版层 src 矩形，目标 alpha 取自 dst 快照；
//   * 公式与 CPU 的整数运算逐条一致（itemFlags 1/2/5/6，threshold 模式由
//     playerStencilType==0 决定）。
//
// 槽序与其它着色器一致：main 先读 Slot0/Slot1，再按 uSrc → uDst 的顺序首次
// 使用采样器；C++ 按同序 push/bind。
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;
layout(set = 2, binding = 1) uniform sampler2D uDst;

layout(set = 3, binding = 0) uniform Slot0 {
    ivec4 p; // xy = dst 矩形绝对原点，zw = 源矩形绝对原点
} s0;
layout(set = 3, binding = 1) uniform Slot1 {
    ivec4 p; // xy = dst 快照内 dst 坐标原点，z = threshold，w = flags | (stencilType<<8)
} s1;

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

void main() {
    const ivec4 g0 = s0.p;
    const ivec4 g1 = s1.p;
    const ivec2 srcSize = textureSize(uSrc, 0);
    const ivec2 dstSize = textureSize(uDst, 0);
    const ivec2 local = ivec2(gl_FragCoord.xy) - g0.xy;
    const ivec2 srcPos = g0.zw + local;
    const ivec2 dstPos = g1.xy + local;

    const uint srcAlpha =
        byteOf(texture(uSrc, (vec2(srcPos) + 0.5) / vec2(srcSize)).a);
    const uint dstPixel =
        packOf(texture(uDst, (vec2(dstPos) + 0.5) / vec2(dstSize)));
    const uint dstAlpha = (dstPixel >> 24) & 0xffu;
    const int threshold = g1.z;
    const int flags = g1.w & 0xff;
    const bool thresholdMode = ((g1.w >> 8) & 0xff) == 0;
    uint newAlpha = dstAlpha;
    if((flags & 4) != 0) {
        // krkrsdl3 emoteplayer 的复合蒙版：蒙版 alpha < 128 丢弃该像素，否则
        // 保留原目标的 alpha（GL 后端 0.5 阈值 / SW 后端 128 阈值）。
        newAlpha = int(srcAlpha) < 128 ? 0u : dstAlpha;
    } else if(flags == 1) {
        if(thresholdMode) {
            if(int(srcAlpha) < threshold)
                newAlpha = 0u;
        } else {
            newAlpha = (dstAlpha * srcAlpha) / 255u;
        }
    } else if(flags == 2) {
        if(thresholdMode) {
            if(int(srcAlpha) >= threshold)
                newAlpha = 0u;
        } else {
            newAlpha = ((255u - srcAlpha) * dstAlpha) / 255u;
        }
    } else if(flags == 5 || flags == 6) {
        if(thresholdMode) {
            if(int(srcAlpha) >= threshold)
                newAlpha = 255u;
        } else {
            newAlpha = srcAlpha + ((255u - srcAlpha) * dstAlpha) / 255u;
        }
    }
    const uint result =
        (dstPixel & 0x00ffffffu) | ((newAlpha & 0xffu) << 24);
    oColor = unpackOf(result);
}
