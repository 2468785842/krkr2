#version 450

// 通用转场（UnivTransBlend 的 lerp 路径）在 GPU 上复刻 tvpgl 的
// TVPUnivTransBlend_c（cpp/core/visual/tvpgl.cpp:4612 起）：
//
//   opa = table[rule];                 // 0..255，软件用 TVPInitUnivTransBlendTable 算
//   a = s1 & 0xff00ff;                 // R/B（位段 0 与 2）
//   a = (a + (((s2 & 0xff00ff) - a) * opa >> 8)) & 0xff00ff;
//   g0 = s1 & 0xff00;                  // G（位段 1）
//   g = (g0 + (((s2 & 0xff00) - g0) * opa >> 8)) & 0xff00;
//   out = a | g;                       // alpha 位按掩码丢掉（软件也是这样）
//
// 全部是 uint32 运算：减法/乘法的回绕与逻辑右移必须与 C++ 的无符号算术逐位
// 一致，所以这里一律用 uint，在打包像素上算完再拆回通道。注意这不是"逐通道
// 独立插值"——软件的位段之间会互相借位，逐通道实现会算错（见 TVPUnivTransBlend_c）。
//
// BlendTable 由 CPU 侧原样上传成 R8 256x1：它是软件方法类里那张表的拷贝
// （软件只在写 phase 时用 TVPInitUnivTransBlendTable 生成，写 vague 不重算）。
// 这里只查表、不在着色器里重算：重算会在"写完 phase 又改 vague"的帧上取到
// 另一张表，首版实现实测差 236 级就是栽在这里。
layout(location = 0) out vec4 oColor;

// binding 号同时是 SDL_GPU 的 texture 槽号：C++ 侧
// SDL_BindGPUFragmentSamplers 的顺序与这里一致（见 SdlGpu.cpp 的
// Device::UnivTransBlend）。改这里之后务必核对生成的 GpuShaders.h 里 main0
// 的签名。
layout(set = 2, binding = 0) uniform sampler2D uSrc1; // RGBA，源 1
layout(set = 2, binding = 1) uniform sampler2D uSrc2; // RGBA，源 2（只读）
layout(set = 2, binding = 2) uniform sampler2D uRule; // R8，8bit 规则掩码
layout(set = 2, binding = 3) uniform sampler2D uTable; // R8 256x1，BlendTable
// _d 变体要的两张软件表（与 gpu_colormap.frag 同一张纹理、同一索引口径）：
// TVPOpacityOnOpacityTable（混合强度）与 TVPNegativeMulTable（switch 过渡带里
// 的 alpha 位）。
layout(set = 2, binding = 4) uniform sampler2D uOpacityOnOpacity; // R8 256x256
layout(set = 2, binding = 5) uniform sampler2D uNegativeMul; // R8 256x256

// 每个 uniform 槽 ≤ 16 字节（SDL_GPU 的 push 只可靠送达 16 字节）：
//   槽 0：目标原点 (xy)、src1 原点 (zw)
//   槽 1：src2 原点 (xy)、规则掩码原点 (zw)
// 四个矩形同尺寸（软件侧有 assert），宽高由视口与剪裁给出。
layout(set = 3, binding = 0) uniform RectA { vec4 dstSrc1; } ra;
layout(set = 3, binding = 1) uniform RectB { vec4 src2Rule; } rb;
// 槽 2：x = 变体（0 = _c、1 = _d、2 = _a），y = 1 表示走 vague<512 的 switch
// 阈值分支，z/w = src1lv/src2lv（switch 分支用；软件是 phase 与 phase-vague）。
layout(set = 3, binding = 2) uniform Params { ivec4 params; } p;

uint byteOf(float v) { return uint(v * 255.0 + 0.5); }

// 纹理的 .x/.y/.z/.w 依次是打包像素的位段 0..3（与 SdlGpu.cpp 的 packOf /
// unpackOf 同一口径）。软件按位段掩码运算，所以只要位置一致就逐位一致。
uint packPix(vec4 c) {
    return byteOf(c.x) | (byteOf(c.y) << 8) | (byteOf(c.z) << 16) |
        (byteOf(c.w) << 24);
}

vec4 unpackPix(uint v) {
    return vec4(float((v >> 0) & 0xffu), float((v >> 8) & 0xffu),
                float((v >> 16) & 0xffu), float((v >> 24) & 0xffu)) /
        255.0;
}

// TVPOpacityOnOpacityTable[addr] / TVPNegativeMulTable[addr]：软件把 addr 当成
// (row << 8) | col，这里换成 (x = col, y = row) 的纹素。
uint opacityOnOpacityAt(uint addr) {
    vec2 uv = (vec2(float(addr & 0xffu), float((addr >> 8) & 0xffu)) + 0.5) /
        256.0;
    return byteOf(texture(uOpacityOnOpacity, uv).r);
}

uint negativeMulAt(uint addr) {
    vec2 uv = (vec2(float(addr & 0xffu), float((addr >> 8) & 0xffu)) + 0.5) /
        256.0;
    return byteOf(texture(uNegativeMul, uv).r);
}

void main() {
    // 与 gpu_colormap.frag 同一写法：用纹理尺寸与"目标内的偏移"求源坐标，
    // gl_FragCoord 在像素中心，所以 UV 正好落在源像素中心（最近邻 0 误差）。
    vec2 uv1 = (gl_FragCoord.xy - ra.dstSrc1.xy + ra.dstSrc1.zw) /
        vec2(textureSize(uSrc1, 0));
    vec2 uv2 = (gl_FragCoord.xy - ra.dstSrc1.xy + rb.src2Rule.xy) /
        vec2(textureSize(uSrc2, 0));
    vec2 uvRule = (gl_FragCoord.xy - ra.dstSrc1.xy + rb.src2Rule.zw) /
        vec2(textureSize(uRule, 0));

    uint rule = byteOf(texture(uRule, uvRule).r);
    uint s1 = packPix(texture(uSrc1, uv1));
    uint s2 = packPix(texture(uSrc2, uv2));

    // vague < 512 的 switch 阈值分支：规则值直接与 src1lv/src2lv 比较，落在
    // 两侧就直接取对应源像素（alpha 一起走），只有过渡带里才查表混合。
    if(p.params.y != 0) {
        if(int(rule) >= p.params.z) {
            oColor = unpackPix(s1);
            return;
        }
        if(int(rule) < p.params.w) {
            oColor = unpackPix(s2);
            return;
        }
    }
    // 表是 256x1 R8：第 rule 个 texel 就是 opa。
    uint opa = byteOf(texture(uTable, vec2((float(rule) + 0.5) / 256.0, 0.5)).r);

    const int variant = p.params.x;
    if(variant == 2) {
        // _a：软件是 TVPBlendARGB(src1, src2, opa)，掩码 0x00ff00ff 与
        // 0xff00ff00（右移 8 位后按 uint32 回绕），四通道一起 lerp。
        uint b2 = s1 & 0x00ff00ffu;
        uint lo = (b2 + (((s2 & 0x00ff00ffu) - b2) * opa >> 8)) & 0x00ff00ffu;
        uint hi = (s1 & 0xff00ff00u) >> 8;
        uint up = ((hi + ((((s2 & 0xff00ff00u) >> 8) - hi) * opa >> 8)) << 8) &
            0xff00ff00u;
        oColor = unpackPix(lo + up);
        return;
    }
    if(variant == 1) {
        // _d：混合强度用 sopa 表；alpha 位单独插值；switch 过渡带里 alpha 位
        // 改用 negMul 表（软件 switch_d 的写法与纯 _d 不同，必须分开）。
        uint a1 = s1 >> 24u;
        uint a2 = s2 >> 24u;
        uint addr = (a2 * opa & 0xff00u) + (a1 * (256u - opa) >> 8);
        uint alpha = opacityOnOpacityAt(addr);
        uint r = s1 & 0xff00ffu;
        r = (r + (((s2 & 0xff00ffu) - r) * alpha >> 8)) & 0xff00ffu;
        uint g = s1 & 0xff00u;
        g = (g + (((s2 & 0xff00u) - g) * alpha >> 8)) & 0xff00u;
        uint outAlpha = p.params.y != 0
            ? (negativeMulAt(addr) << 24)
            : ((a1 + ((a2 - a1) * opa >> 8)) << 24);
        oColor = unpackPix(r | g | outAlpha);
        return;
    }

    // 与 TVPUnivTransBlend_c 逐位相同（含位段间的借位与 uint32 回绕）。
    uint a = s1 & 0xff00ffu;
    a = (a + (((s2 & 0xff00ffu) - a) * opa >> 8)) & 0xff00ffu;
    uint g = s1 & 0xff00u;
    g = (g + (((s2 & 0xff00u) - g) * opa >> 8)) & 0xff00u;

    oColor = unpackPix(a | g);
}
