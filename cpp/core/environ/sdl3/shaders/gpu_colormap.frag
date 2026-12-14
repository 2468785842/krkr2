#version 450

// 文字合成：8bit 覆盖率（Gray/R8）纹理混进图层。
//
// 对应软件实现（cpp/core/visual/blend/blend_functor_c.h，经 blend_function.cpp 的
// TVPGL_C_Init 安装）的 apply_color_map_xx_HDA_functor / apply_color_map_d_functor
// / apply_color_map_xx_a_functor / remove_opacity_xx_functor：
//   ApplyColorMap   ：RGB = d + ((color - d) * mask) >> 8，目标 alpha 不变
//   ApplyColorMap_d ：用 sopa 表混合、并改写目标 alpha
//   ApplyColorMap_a ：加算（预乘）alpha 空间
//   RemoveOpacity   ：按覆盖率削减目标 alpha，RGB 不变
// 全部按 8bit 定点逐位复刻，不做浮点近似——文字路径要求逐像素 0 差。
//
// 两张 256x256 定点表（TVPOpacityOnOpacityTable / TVPNegativeMulTable）由
// Device 原样上传成常驻 R8 纹理，这里只查表，不在 shader 里重算。
layout(location = 0) out vec4 oColor;

// binding 编号跟 C++ 侧 SDL_BindGPUFragmentSamplers 的顺序一致（SdlGpu.cpp 的
// ApplyColorMap 路径）：两张表在前、掩码与目标快照在后。
layout(set = 2, binding = 2) uniform sampler2D uMask; // R8 覆盖率
layout(set = 2, binding = 3) uniform sampler2D uDst; // 目标快照（RGBA）
layout(set = 2, binding = 0) uniform sampler2D uOpacityOnOpacity; // R8 256x256
layout(set = 2, binding = 1) uniform sampler2D uNegativeMul; // R8 256x256

// op：0 ApplyColorMap，1 ApplyColorMap_d，2 ApplyColorMap_a，3 RemoveOpacity
// uniform 槽序与 C++ 侧 push 顺序对齐：槽 0 是矩形、槽 1 是参数。
layout(set = 3, binding = 1) uniform Params { int op; int opa; uint color; } u;

// 目标矩形原点与源矩形原点（像素），单独一个槽：SDL_GPU 的 push uniform 实测
// 只可靠送达 16 字节。槽序必须与 C++ 侧 push 顺序一致（看 GpuShaders.h 签名）。
layout(set = 3, binding = 0) uniform RectParams { vec4 rect; } r;

uint byteOf(float v) { return uint(v * 255.0 + 0.5); }

vec4 unpackOf(uint v) {
    return vec4(float((v >> 0) & 0xffu), float((v >> 8) & 0xffu),
                float((v >> 16) & 0xffu), float((v >> 24) & 0xffu)) /
        255.0;
}

uint satAdd(uint d, uint s) {
    uint n = (((d & s) << 1) + ((d ^ s) & 0x00fefefeu)) & 0x01010100u;
    n = ((n >> 8) + 0x007f7f7fu) ^ 0x007f7f7fu;
    return (d + s - n) | n;
}

// premulalpha_blend_a_ca_func
uint premulBlendACA(uint dest, uint sopa, uint sopaInv, uint src) {
    uint dopa = dest >> 24;
    dopa = dopa + sopa - (dopa * sopa >> 8);
    dopa -= (dopa >> 8);
    return (dopa << 24) +
        satAdd((((dest & 0xff00ffu) * sopaInv >> 8) & 0xff00ffu) +
                   (((dest & 0xff00u) * sopaInv >> 8) & 0xff00u),
               src);
}

// 256x256 R8 查表：texel(x = 目标 alpha, y = 源覆盖率)。
uint opacityOnOpacityAt(uint a, uint b) {
    vec2 uv = (vec2(float(a), float(b)) + 0.5) / 256.0;
    return byteOf(texture(uOpacityOnOpacity, uv).r);
}

uint negativeMulAt(uint a, uint b) {
    vec2 uv = (vec2(float(a), float(b)) + 0.5) / 256.0;
    return byteOf(texture(uNegativeMul, uv).r);
}

void main() {
    // 先取 uMask 与 uDst：spirv-cross 按入口函数首次使用顺序给 MSL 分配
    // texture/sampler 索引，必须与 C++ 侧 bindings[0..3] 的顺序一致。
    vec2 sizeMask = vec2(textureSize(uMask, 0));
    vec2 uvMask = (gl_FragCoord.xy - r.rect.xy + r.rect.zw) / sizeMask;
    uint mask = byteOf(texture(uMask, uvMask).r);

    // 目标快照只覆盖绘制矩形（MakeSnapshot 按 region 裁剪）：UV 要减掉矩形
    // 原点，越界由 CLAMP_TO_EDGE 夹到快照边缘。
    vec2 sizeDst = vec2(textureSize(uDst, 0));
    vec2 uvDst = (gl_FragCoord.xy - r.rect.xy) / sizeDst;
    vec4 dstSample = texture(uDst, uvDst);
    uint d = (byteOf(dstSample.w) << 24) | (byteOf(dstSample.z) << 16) |
        (byteOf(dstSample.y) << 8) | byteOf(dstSample.x);

    const int opCode = u.op;
    const uint opa = uint(u.opa);
    const uint color = u.color;
    const uint c1 = color & 0x00ff00ffu;  // B、R
    const uint c2 = color & 0x0000ff00u;  // G
    uint d1 = d & 0x00ff00ffu;
    uint d2 = d & 0x0000ff00u;
    // 软件 ApplyColorMap 族的 _o 变体：先把覆盖率乘上方法 opacity；
    // RemoveOpacity 不走这条（它自己把 opa 算进 alpha 公式里，用原始覆盖率）。
    uint scaledMask = mask;
    if(opa != 255u)
        scaledMask = (mask * opa) >> 8;
    uint r2;

    switch(opCode) {
        case 0: // ApplyColorMap（HDA：只改 RGB，保目标 alpha）
            d1 = ((d1 + ((c1 - d1) * scaledMask >> 8)) & 0x00ff00ffu) +
                (d & 0xff000000u);
            r2 = d1 | ((d2 + ((c2 - d2) * scaledMask >> 8)) & 0x0000ff00u);
            break;
        case 1: // ApplyColorMap_d（sopa 表 + 改写目标 alpha）
            {
                uint dopa = d >> 24;
                uint sopa = opacityOnOpacityAt(dopa, scaledMask);
                uint destAlpha = negativeMulAt(dopa, scaledMask);
                d1 = (d1 + ((c1 - d1) * sopa >> 8)) & 0x00ff00ffu;
                r2 = d1 + ((d2 + ((c2 - d2) * sopa >> 8)) & 0x0000ff00u) +
                    (destAlpha << 24);
            }
            break;
        case 2: // ApplyColorMap_a（加算/预乘 alpha 空间）
            {
                uint tmp =
                    ((scaledMask * (c1 & 0x00ff00ffu) >> 8) & 0x00ff00ffu) +
                    ((scaledMask * (c2 & 0x0000ff00u) >> 8) & 0x0000ff00u);
                r2 = premulBlendACA(d, scaledMask, scaledMask ^ 0xffu, tmp);
            }
            break;
        default: // 3 RemoveOpacity
            {
                uint alpha;
                if(opa == 255u) {
                    // remove_opacity_functor<255,16>：(a*(255-m)) << 16
                    alpha = (((d >> 24) * (255u - mask)) << 16) & 0xff000000u;
                } else {
                    // remove_opacity_o_functor<65535,8>，opa 先按软件规则调整
                    uint o = (opa > 127u) ? opa + 1u : opa;
                    alpha = (((d >> 24) * (65535u - mask * o)) << 8) &
                        0xff000000u;
                }
                r2 = (d & 0x00ffffffu) | alpha;
            }
            break;
    }

    oColor = unpackOf(r2);
}
