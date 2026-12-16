#version 450

// 需要读取目标像素的混合：同时采样源与目标。
// 因为不能边采样边写同一张纹理，调用方先把目标拷贝到临时纹理（uDst）。
//
// 这里的算子逐位复刻软件实现（cpp/core/visual/blend/blend_functor_c.h，经
// cpp/core/visual/blend/blend_function.cpp 的 TVPGL_C_Init 安装），所以在整数域
// 计算、按位打包，结果直接覆写目标像素，不再依赖固定管线混合因子。软件侧
// 的 ps_alpha_blend 之类的 8bit 定点混合带跨字节进位，浮点近似会在边缘差
// 1~2，这里用同一套整数公式避免该偏差。
//
// 通道顺序沿用引擎的 0xAARRGGBB 打包：纹理第 0 字节是 B，因此采样得到的
// 分量 x 依次是 B、G、R、A。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

// binding 编号必须与 C++ 侧 SDL_BindGPUFragmentSamplers 的顺序一致（SdlGpu.cpp
// 的 Blend2Draw）：表在前、源/目标快照在后。Metal 那边 spirv-cross 按声明顺序
// 分配 texture 索引，两套编号对不上就会在 Vulkan 上读到别的纹理。
layout(set = 2, binding = 2) uniform sampler2D uSrc;
layout(set = 2, binding = 3) uniform sampler2D uDst;
// 两张常驻定点表（256x256 R8，Device::EnsureLookupTables 上传，来自 tvpgl.cpp
// 的 TVPOpacityOnOpacityTable / TVPNegativeMulTable）。表是 float 生成的，
// 用 float 现算会在少数格子上差 1（评审实测 4/65536），所以这里直接查表。
layout(set = 2, binding = 0) uniform sampler2D uOpacityOnOpacity;
layout(set = 2, binding = 1) uniform sampler2D uNegativeMul;

// op 见 SdlGpu.h 的 DstBlendOp；opa 是渲染方法的 opacity 参数（通常 255）；
// color 给 ConstColorAlphaBlend 系列（纯色目标 alpha 修正）用，也可以当作
// "源颜色乘数"（见 flags）。
// uniform 槽序同样跟 C++ 侧 push 顺序对齐：槽 0 是矩形、槽 1 是参数。
layout(set = 3, binding = 2) uniform Params {
    int op;
    int opa;
    uint color;
    // G7b 前置：Alpha*/Ps* 系列的两个可选参数（插件按 EnumParameterID 查询）。
    //   bit0   = color 当作"源颜色乘数"（RGB×color.rgb、A×color.a，逐通道 >>8）
    //   bit1   = 启用 alpha 阈值丢弃，阈值在 bits 8..15
    // 两个位都不置时（默认）下面的分支一次都不进，所以「不设参数」与旧行为
    // 逐位相同——不做 identity 乘法，避免多一次乘法引入舍入差。
    uint flags;
} u;

// 目标矩形原点与源矩形原点（像素）。单独占一个 uniform 槽：SDL_GPU 的 push
// uniform 实测只可靠送达 16 字节，塞进上一个槽会被截断（t13 踩过）。
layout(set = 3, binding = 1) uniform RectParams {
    vec4 rect; // xy = 目标矩形原点，zw = 源矩形原点
} r;
// 源矩形尺寸（像素，正数）；负数表示该轴翻转。与目标矩形尺寸不一致时按比例
// 采样（最近邻），1:1 时两个分量相等、等价于逐像素对齐。
layout(set = 3, binding = 0) uniform Rect2 {
    vec4 srcExtent; // xy = 源矩形尺寸，zw = 目标矩形尺寸
} r2;

uint byteOf(float v) { return uint(v * 255.0 + 0.5); }

// 打包成 0xAARRGGBB，与软件侧 tjs_uint32 像素一致。
// 纹理字节序是 B G R A（引擎的扫描线布局），因此采样分量 x=最低字节=B。
uint packOf(vec4 c) {
    return (byteOf(c.w) << 24) | (byteOf(c.z) << 16) | (byteOf(c.y) << 8) |
        byteOf(c.x);
}

vec4 unpackOf(uint v) {
    return vec4(float((v >> 0) & 0xffu), float((v >> 8) & 0xffu),
                float((v >> 16) & 0xffu), float((v >> 24) & 0xffu)) /
        255.0;
}

// normal_op 用源 alpha；translucent_op/translucent_nsa_op 用 (srcA*opa)>>8。
uint alphaOf(uint s, uint opa) {
    return opa == 255u ? (s >> 24) : (((s >> 24) * opa) >> 8);
}

// alpha_blend_func：out = d + ((s-d)*a >> 8)，逐通道 >>8 定点（不是 /255）
uint alphaBlend(uint d, uint s, uint a) {
    uint d1 = d & 0x00ff00ffu;
    d1 = (d1 + (((s & 0x00ff00ffu) - d1) * a >> 8)) & 0x00ff00ffu;
    d &= 0x0000ff00u;
    s &= 0x0000ff00u;
    return d1 + ((d + ((s - d) * a >> 8)) & 0x0000ff00u);
}

// ps_alpha_blend_func
uint psAlpha(uint d, uint s, uint a) {
    uint d1 = d & 0x00ff00ffu;
    uint d2 = d & 0x0000ff00u;
    return ((((((s & 0x00ff00ffu) - d1) * a) >> 8) + d1) & 0x00ff00ffu) |
        ((((((s & 0x0000ff00u) - d2) * a) >> 8) + d2) & 0x0000ff00u);
}

// saturated_u8_add（add_blend_functor 的同款掩码加法）
uint satAdd(uint d, uint s) {
    uint n = (((d & s) << 1) + ((d ^ s) & 0x00fefefeu)) & 0x01010100u;
    n = ((n >> 8) + 0x007f7f7fu) ^ 0x007f7f7fu;
    return (d + s - n) | n;
}

// sub_blend_functor 的饱和减法掩码（等价于按通道 max(0, d+s-255)）
uint linearBurn(uint d, uint s) {
    uint n = ((s & d) + (((s ^ d) >> 1) & 0x7f7f7f7fu)) & 0x80808080u;
    n = (n << 1) - (n >> 7);
    return (s + d - n) & n;
}

// n = 0xff 的通道当 d < s（ps_lighten/darken/diff 共用）
uint lessMask(uint d, uint s) {
    uint n = (((~d & s) << 1) + ((~d ^ s) & 0x00fefefeu)) & 0x01010100u;
    return ((n >> 8) + 0x007f7f7fu) ^ 0x007f7f7fu;
}

// mul_blend_functor：逐通道 floor(d*s/256)，alpha 位恒为 0。
uint mulColor(uint d, uint s) {
    uint m = (d & 0xffu) * (s & 0xffu) & 0xff00u;
    m |= ((d & 0xff00u) >> 8) * (s & 0xff00u) & 0xff0000u;
    m |= ((d & 0xff0000u) >> 16) * (s & 0xff0000u) & 0xff000000u;
    return m >> 8;
}

// screen_blend_functor：先把双方取反相乘再取反（8bit 截断，非浮点公式）。
uint screenColor(uint d, uint s) {
    uint di = ~d;
    uint si = ~s;
    uint m = (di & 0xffu) * (si & 0xffu) & 0xff00u;
    m |= ((di & 0xff00u) >> 8) * (si & 0xff00u) & 0xff0000u;
    m |= ((di & 0xff0000u) >> 16) * (si & 0xff0000u) & 0xff000000u;
    m >>= 8;
    return ~m;
}

// TVPRecipTable256[x] = 65536/x（x==0 时为 65536）。
uint recipOf(uint x) { return x == 0u ? 65536u : (65536u / x); }

// color_dodge_blend_functor：逐通道 min(255, d*TVPRecipTable256[255-s]>>8)。
uint dodgeColor(uint d, uint s) {
    uint tmp2 = ~s;
    uint outB = min(255u, ((d & 0xffu) * recipOf(tmp2 & 0xffu)) >> 8);
    uint outG = min(255u, ((d & 0xff00u) >> 8) * recipOf((tmp2 & 0xff00u) >> 8) >> 8);
    uint outR = min(255u, ((d & 0xff0000u) >> 16) * recipOf((tmp2 & 0xff0000u) >> 16) >> 8);
    return outB | (outG << 8) | (outR << 16);
}

// Photoshop 查表（blend_function.cpp 的 TVPPsInitTable 同款整数公式）
// overlay 表下标为 [s][d]，即第一个参数是源通道。
uint overlayTable(uint s, uint d) {
    return (d < 128u) ? ((s * d * 2u) / 255u)
                      : (((s + d) * 2u) - ((s * d * 2u) / 255u) - 255u);
}
uint dodgeTable(uint s, uint d) {
    return ((255u - s) <= d) ? 255u : ((d * 255u) / (255u - s));
}
uint burnTable(uint s, uint d) {
    return (s <= (255u - d)) ? 0u : (255u - ((255u - d) * 255u) / s);
}
// SoftLight 表用 pow 生成，(unsigned char)(pow(...)*255) 即截断。
uint softLightTable(uint s, uint d) {
    float sd = float(s);
    float dd = float(d) / 255.0;
    float v = (sd >= 128.0) ? pow(dd, 128.0 / sd)
                            : pow(dd, (1.0 - float(s) / 255.0) / 0.5);
    return uint(v * 255.0);
}

// TVPPS_FADESRC：((s*a)>>8) 逐通道
uint fadeSrc(uint s, uint a) {
    return ((((s & 0x00ff00ffu) * a) >> 8) & 0x00ff00ffu) |
        ((((s & 0x0000ff00u) * a) >> 8) & 0x0000ff00u);
}

// sub_blend_func / mul_blend_func / color_dodge_blend_func 的透明度变体：
// 先把取反后的 src 按 a 淡出（等价于 src 向白靠拢）。
uint fadeInverse(uint s, uint a) {
    uint t = ~s;
    return ~((((t & 0x00ff00u) * a >> 8) & 0x00ff00u) +
             (((t & 0xff00ffu) * a >> 8) & 0xff00ffu));
}

// 采样坐标按片元在目标里的实际位置算，这样调用方可以用 viewport/scissor
// 只画目标的一个矩形（例如 ConstColorAlphaBlend 的局部淡入），其余地方仍
// 是整张绘制。src 与 dst 尺寸相同，所以两边共用同一套坐标。

// 查常驻表：下标 = b*256 + a（a 在低字节，b 在高字节），与 tvpgl.cpp 的
// TVPCreateTable 一致。R8 UNORM 纹理的采样值就是表里的字节。
uint tableAt(sampler2D table, uint a, uint b) {
    vec2 uv = (vec2(float(a), float(b)) + 0.5) / 256.0;
    return byteOf(texture(table, uv).r);
}

// TVPOpacityOnOpacityTable[b*256 + a]：a = 目标 alpha，b = 源不透明度。
uint opacityOnOpacity(uint a, uint b) {
    return tableAt(uOpacityOnOpacity, a, b);
}

// TVPNegativeMulTable[b*256 + a] = 255 - (255-a)(255-b)/255
uint negativeMul(uint a, uint b) {
    return tableAt(uNegativeMul, a, b);
}

// add_blend_func(d, s, a)：先把 src 按 a 淡出（>>8，逐通道掩码），再做饱和加；
// 外层的 hda_translucent_nsa_op 保留目标 alpha。
uint addBlendOpa(uint d, uint s, uint a) {
    uint sp = (((s & 0x0000ff00u) * a >> 8) & 0x0000ff00u) +
        (((s & 0x00ff00ffu) * a >> 8) & 0x00ff00ffu);
    return satAdd(d, sp);
}

// darken_blend_func(d, s, a)：先算逐通道 min，再按 a 从 d 插值到 min。
uint darkenBlendOpa(uint d, uint s, uint a) {
    uint mSrc = ~s;
    uint tmp =
        ((mSrc & d) + (((mSrc ^ d) >> 1) & 0x7f7f7f7fu)) & 0x80808080u;
    tmp = (tmp << 1) - (tmp >> 7);
    tmp = d ^ ((d ^ s) & tmp);
    uint d1 = d & 0x00ff00ffu;
    d1 = (d1 + (((tmp & 0x00ff00ffu) - d1) * a >> 8)) & 0x00ff00ffu;
    mSrc = d & 0x0000ff00u;
    tmp &= 0x0000ff00u;
    return d1 + ((mSrc + ((tmp - mSrc) * a >> 8)) & 0x0000ff00u);
}

// lighten_blend_func(d, s, a)：逐通道 max，再按 a 插值。
uint lightenBlendOpa(uint d, uint s, uint a) {
    uint mDest = ~d;
    uint tmp =
        ((s & mDest) + (((s ^ mDest) >> 1) & 0x7f7f7f7fu)) & 0x80808080u;
    tmp = (tmp << 1) - (tmp >> 7);
    tmp = d ^ ((d ^ s) & tmp);
    uint d1 = d & 0x00ff00ffu;
    d1 = (d1 + (((tmp & 0x00ff00ffu) - d1) * a >> 8)) & 0x00ff00ffu;
    mDest = d & 0x0000ff00u;
    tmp &= 0x0000ff00u;
    return d1 + ((mDest + ((tmp - mDest) * a >> 8)) & 0x0000ff00u);
}

// const_alpha_blend_functor：逐通道（含 alpha）d + ((s-d)*a >> 8)。
// 软件按 0xff00ff / 0xff00 两组掩码算，这里照抄，避免跨字节进位差异。
uint constAlphaBlend(uint d, uint s, uint a) {
    uint d1 = d & 0x00ff00ffu;
    d1 = (d1 + (((s & 0x00ff00ffu) - d1) * a >> 8)) & 0x00ff00ffu;
    uint d2 = d & 0x0000ff00u;
    d2 = (d2 + (((s & 0x0000ff00u) - d2) * a >> 8)) & 0x0000ff00u;
    return d1 | d2;
}

// mul_color：按 fac 缩放着色通道（不碰 alpha）
uint mulColorFac(uint color, uint fac) {
    return (((((color & 0x00ff00u) * fac) & 0x00ff0000u) +
             (((color & 0xff00ffu) * fac) & 0xff00ff00u)) >> 8);
}

// 源像素 × color（逐通道 >>8 截断，与 tvpgl.h 的 mul_color 同口径）。
// 每通道乘积 ≤ 255*255 = 65025 < 2^16，所以打包乘法不会跨通道进位。
uint mulColorSource(uint s, uint c) {
    uint rgb = ((((s & 0x00ff00u) * (c & 0x00ff00u)) & 0x00ff0000u) +
                (((s & 0xff00ffu) * (c & 0xff00ffu)) & 0xff00ff00u)) >>
        8;
    uint alpha = (((s >> 24) * (c >> 24)) >> 8) << 24;
    return rgb | alpha;
}

// premulalpha_blend_a_a_func：alpha 乘算済みカラー同士の合成
uint premulBlendAA(uint d, uint s) {
    uint da = d >> 24;
    uint sa = s >> 24;
    da = da + sa - (da * sa >> 8);
    da -= (da >> 8);
    sa ^= 0xff;
    s &= 0xffffffu;
    return (da << 24) + satAdd((((d & 0xff00ffu) * sa >> 8) & 0xff00ffu) +
                                   (((d & 0xff00u) * sa >> 8) & 0xff00u),
                               s);
}

// premulalpha_blend_a_ca_func：常量色版本（ConstColorAlphaBlend_a）
uint premulBlendACA(uint dest, uint sopa, uint sopaInv, uint src) {
    uint dopa = dest >> 24;
    dopa = dopa + sopa - (dopa * sopa >> 8);
    dopa -= (dopa >> 8);
    return (dopa << 24) +
        satAdd((((dest & 0xff00ffu) * sopaInv >> 8) & 0xff00ffu) +
                   (((dest & 0xff00u) * sopaInv >> 8) & 0xff00u),
               src);
}

// blend_argb(b, a, ratio) = b + (a - b) * ratio / 256，四个通道都算
uint blendARGB(uint b, uint a, uint ratio) {
    uint b2 = b & 0x00ff00ffu;
    uint t = (b2 + (((a & 0x00ff00ffu) - b2) * ratio >> 8)) & 0x00ff00ffu;
    b2 = (b & 0xff00ff00u) >> 8;
    return t +
        (((b2 + ((((a & 0xff00ff00u) >> 8) - b2) * ratio >> 8)) << 8) &
            0xff00ff00u);
}

// 采样坐标按片元在目标里的实际位置算，调用方用 viewport/scissor 只画目标的
// 一个矩形（局部 blit、ConstColorAlphaBlend 的局部淡入）。源纹理可以与目标
// 不同尺寸，所以两边各用各的尺寸换算：
//   源像素 = 目标像素 - 目标矩形原点 + 源矩形原点
// 源采样步长要按"本次绘制的目标矩形尺寸"换算，这个尺寸由 r2.srcExtent.zw
// 传进来，不能拿 textureSize(uDst) 顶替：目标快照纹理是"只增不减"复用的，
// 画 446x244 的矩形时它可能是 1280x720，步长被算成 446/1280，源就会采到
// 左上角的一小块（标题页的按钮高光就是这样画错的）。
// main 里刻意先取 uSrc 的尺寸：spirv-cross 按首次使用顺序给 MSL 分配 texture
// 索引，必须与 C++ 侧 bindings[0]=源、bindings[1]=目标快照的顺序一致。
vec2 uvSrcOf(vec2 sizeSrc, vec2 dstExt) {
    vec2 ext = r2.srcExtent.xy;
    // 未填源尺寸（region.w/h == 0 的"整张"调用）按 1:1 处理。
    if(abs(ext.x) < 0.5 && abs(ext.y) < 0.5)
        ext = dstExt;
    vec2 signExt = sign(ext);
    vec2 scale = abs(ext) / dstExt;
    // 翻转时从矩形右/下边界反向步进：起点换成 origin+尺寸。
    vec2 base = r.rect.zw + max(-ext, vec2(0.0));
    vec2 pos = base + (gl_FragCoord.xy - r.rect.xy) * scale * signExt;
    return pos / sizeSrc;
}
// 目标快照只覆盖绘制矩形（MakeSnapshot 按 region 裁剪），所以目标 UV 要减掉
// 矩形原点；越界由采样器的 CLAMP_TO_EDGE 夹到快照边缘，不会回落到整层。
// 除数是快照纹理本身的尺寸（复用时它可能大于绘制矩形），不是矩形尺寸。
vec2 uvDstOf(vec2 sizeDst) {
    return (gl_FragCoord.xy - r.rect.xy) / sizeDst;
}

void main() {
    // 先读 u（op/opa）：spirv-cross 按首次使用顺序给 MSL 分配 uniform buffer
    // 索引，辅助函数写在 main 之前、已经用到 r.rect，所以 MSL 侧是
    // RectParams=buffer(0)、Params=buffer(1)；C++ 的 push 槽序按同一顺序。
    // 两处对不上就会像 t13 那样矩形参数全变 0。
    const int opCode = u.op;
    const uint opa = uint(u.opa);
    // 采样顺序决定 spirv-cross 给 MSL 分配的 texture 索引，必须与
    // SdlGpu.cpp 里 bindings[0]=源、bindings[1]=目标快照的顺序一致，
    // 因此先取 uSrc 再取 uDst。
    vec2 sizeSrc = vec2(textureSize(uSrc, 0));
    vec2 sizeDst = vec2(textureSize(uDst, 0));
    // zw 是本次绘制的目标矩形尺寸；没填时退回快照纹理尺寸（兼容直接构造
    // BlendRegion 的调用方）。
    vec2 dstExt = r2.srcExtent.zw;
    if(dstExt.x < 0.5 || dstExt.y < 0.5)
        dstExt = sizeDst;
    vec2 uvS = uvSrcOf(sizeSrc, dstExt);
    vec2 uvD = uvDstOf(sizeDst);
    uint s = packOf(texture(uSrc, uvS));
    uint d = packOf(texture(uDst, uvD));
    // G7b 前置：Alpha*/Ps* 系列的可选 color / alpha_threshold。两个分支都只在
    // flags 位置位时才进（默认不置），所以不设参数的绘制与旧行为逐位相同。
    if((u.flags & 1u) != 0u)
        s = mulColorSource(s, u.color);
    if((u.flags & 2u) != 0u && (s >> 24) <= ((u.flags >> 8) & 0xffu))
        discard; // 源 alpha ≤ 阈值：整像素丢弃（目标保持原值）
    uint a = alphaOf(s, opa);
    uint keepAlpha = d & 0xff000000u;
    uint r;

    switch(opCode) {
        // ---- 基础混合（translucent_nsa：opa==255 不淡出源）----
        case 0: // ScreenBlend
            {
                uint sf = (opa == 255u) ? s : fadeSrc(s, opa);
                r = screenColor(d, sf);
                // screen_blend_HDA_o_func 用 ^ 而不是 | 来回填目标 alpha
                r = (opa == 255u) ? (r & 0x00ffffffu) | keepAlpha
                                  : r ^ ((~d) & 0xff000000u);
            }
            break;
        case 1: // MulBlend：alpha 位一并清零（软件 mul_blend_functor 结果）
            {
                uint sf = (opa == 255u) ? s : fadeInverse(s, opa);
                r = mulColor(d, sf);
            }
            break;
        case 2: // MulBlend_HDA
            {
                uint sf = (opa == 255u) ? s : fadeInverse(s, opa);
                r = mulColor(d, sf) | keepAlpha;
            }
            break;
        case 19: // SubBlend_HDA（线性减淡，dst alpha 保护）
            {
                uint sf = (opa == 255u) ? s : fadeInverse(s, opa);
                r = linearBurn(d, sf) | keepAlpha;
            }
            break;
        case 20: // ColorDodgeBlend
            {
                uint sf = (opa == 255u) ? s : fadeSrc(s, opa);
                r = dodgeColor(d, sf) | keepAlpha;
            }
            break;
        // ---- Ps 家族：先算混合色，再经 ps_alpha_blend 按源 alpha 合成 ----
        case 3: // PsAlphaBlend
            r = psAlpha(d, s, a) | keepAlpha;
            break;
        case 4: // PsAddBlend
            r = psAlpha(d, satAdd(d, s), a) | keepAlpha;
            break;
        case 5: // PsSubBlend
            {
                uint t = ~s;
                uint n = (((~d & t) << 1) + ((~d ^ t) & 0x00fefefeu)) & 0x01010100u;
                n = ((n >> 8) + 0x007f7f7fu) ^ 0x007f7f7fu;
                r = psAlpha(d, (d | n) - (t | n), a) | keepAlpha;
            }
            break;
        case 6: // PsMulBlend
            {
                uint m = (((((d >> 16) & 0xffu) * (s & 0x00ff0000u)) & 0xff000000u) |
                          ((((d >> 8) & 0xffu) * (s & 0x0000ff00u)) & 0x00ff0000u) |
                          ((((d >> 0) & 0xffu) * (s & 0x000000ffu)))) >> 8;
                r = psAlpha(d, m, a) | keepAlpha;
            }
            break;
        case 7: // PsScreenBlend
            {
                uint sd1 = (((((d >> 16) & 0xffu) * (s & 0x00ff0000u)) & 0xff000000u) |
                            ((((d >> 0) & 0xffu) * (s & 0x000000ffu)))) >> 8;
                uint sd2 = (((((d >> 8) & 0xffu) * (s & 0x0000ff00u)) & 0x00ff8000u)) >> 8;
                r = ((((((s & 0x00ff00ffu) - sd1) * a) >> 8) + (d & 0x00ff00ffu)) &
                     0x00ff00ffu) |
                    ((((((s & 0x0000ff00u) - sd2) * a) >> 8) + (d & 0x0000ff00u)) &
                     0x0000ff00u) | keepAlpha;
            }
            break;
        case 8: // PsLightenBlend
            {
                uint n = lessMask(d, s);
                r = psAlpha(d, (s & n) | (d & ~n), a) | keepAlpha;
            }
            break;
        case 9: // PsDarkenBlend
            {
                uint n = lessMask(d, s);
                r = psAlpha(d, (d & n) | (s & ~n), a) | keepAlpha;
            }
            break;
        case 10: // PsDiffBlend
            {
                uint n = lessMask(d, s);
                r = psAlpha(d, ((s & n) - (d & n)) | ((d & ~n) - (s & ~n)), a) |
                    keepAlpha;
            }
            break;
        case 11: // PsSoftLightBlend
            {
                uint m = (softLightTable((s >> 16) & 0xffu, (d >> 16) & 0xffu) << 16) |
                    (softLightTable((s >> 8) & 0xffu, (d >> 8) & 0xffu) << 8) |
                    softLightTable(s & 0xffu, d & 0xffu);
                r = psAlpha(d, m, a) | keepAlpha;
            }
            break;
        case 12: // PsColorDodgeBlend
            {
                uint m = (dodgeTable((s >> 16) & 0xffu, (d >> 16) & 0xffu) << 16) |
                    (dodgeTable((s >> 8) & 0xffu, (d >> 8) & 0xffu) << 8) |
                    dodgeTable(s & 0xffu, d & 0xffu);
                r = psAlpha(d, m, a) | keepAlpha;
            }
            break;
        case 13: // PsColorBurnBlend
            {
                uint m = (burnTable((s >> 16) & 0xffu, (d >> 16) & 0xffu) << 16) |
                    (burnTable((s >> 8) & 0xffu, (d >> 8) & 0xffu) << 8) |
                    burnTable(s & 0xffu, d & 0xffu);
                r = psAlpha(d, m, a) | keepAlpha;
            }
            break;
        case 14: // PsOverlayBlend：表下标 [s][d]
            {
                uint m = (overlayTable((s >> 16) & 0xffu, (d >> 16) & 0xffu) << 16) |
                    (overlayTable((s >> 8) & 0xffu, (d >> 8) & 0xffu) << 8) |
                    overlayTable(s & 0xffu, d & 0xffu);
                r = psAlpha(d, m, a) | keepAlpha;
            }
            break;
        case 15: // PsHardLightBlend：表下标 [d][s]
            {
                uint m = (overlayTable((d >> 16) & 0xffu, (s >> 16) & 0xffu) << 16) |
                    (overlayTable((d >> 8) & 0xffu, (s >> 8) & 0xffu) << 8) |
                    overlayTable(d & 0xffu, s & 0xffu);
                r = psAlpha(d, m, a) | keepAlpha;
            }
            break;
        case 16: // PsColorDodge5Blend：先把源淡出再查表，直接覆写
            {
                uint f = fadeSrc(s, a);
                uint m = (dodgeTable((f >> 16) & 0xffu, (d >> 16) & 0xffu) << 16) |
                    (dodgeTable((f >> 8) & 0xffu, (d >> 8) & 0xffu) << 8) |
                    dodgeTable(f & 0xffu, d & 0xffu);
                r = m | keepAlpha;
            }
            break;
        case 17: // PsDiff5Blend：先把源淡出再做差
            {
                uint f = fadeSrc(s, a);
                uint n = lessMask(d, f);
                r = (((f & n) - (d & n)) | ((d & ~n) - (f & ~n))) | keepAlpha;
            }
            break;
        case 18: // PsExclusionBlend
            {
                uint sd1 = (((((d >> 16) & 0xffu) * ((s & 0x00ff0000u) >> 7)) &
                              0x01ff0000u) |
                            ((((d >> 0) & 0xffu) * (s & 0x000000ffu)) >> 7));
                uint sd2 = (((((d >> 8) & 0xffu) * (s & 0x0000ff00u)) &
                              0x00ff8000u)) >>
                    7;
                r = ((((((s & 0x00ff00ffu) - sd1) * a) >> 8) + (d & 0x00ff00ffu)) &
                     0x00ff00ffu) |
                    ((((((s & 0x0000ff00u) - sd2) * a) >> 8) + (d & 0x0000ff00u)) &
                     0x0000ff00u) | keepAlpha;
            }
            break;
        // ---- 直接搬运类 ----
        case 21: // CopyOpaqueImage：color_opaque_functor，dst = 0xff000000 | src
            r = 0xff000000u | (s & 0x00ffffffu);
            break;
        case 22: // CopyMask：alpha_copy_functor，只写 alpha
            r = (d & 0x00ffffffu) | (s & 0xff000000u);
            break;
        // ---- 目标 alpha 修正类：ConstAlphaBlend_d/_a/_SD、AlphaBlend_SD ----
        case 25: // ConstAlphaBlend_d：sopa 查表 + 目标 alpha 用 negativeMul 更新
            {
                uint alpha = opacityOnOpacity(d >> 24, opa);
                uint d1 = d & 0x00ff00ffu;
                d1 = ((d1 + (((s & 0x00ff00ffu) - d1) * alpha >> 8)) &
                      0x00ff00ffu) |
                    (negativeMul(d >> 24, opa) << 24);
                uint dm = d & 0x0000ff00u;
                uint sm = s & 0x0000ff00u;
                r = d1 | ((dm + ((sm - dm) * alpha >> 8)) & 0x0000ff00u);
            }
            break;
        case 26: // ConstAlphaBlend_a：常量 alpha 换掉源 alpha 后按预乘混合
            r = premulBlendAA(d, (s & 0x00ffffffu) | (opa << 24));
            break;
        case 27: // ConstAlphaBlend_SD：从源向目标插值（alpha 位按软件丢弃）
            {
                uint s1_ = s & 0x00ff00ffu;
                s1_ = (s1_ + (((d & 0x00ff00ffu) - s1_) * opa >> 8)) &
                    0x00ff00ffu;
                uint sm = s & 0x0000ff00u;
                uint dm = d & 0x0000ff00u;
                r = s1_ | ((sm + ((dm - sm) * opa >> 8)) & 0x0000ff00u);
            }
            break;
        case 28: // ConstAlphaBlend_SD_a：四通道一起插值
            r = blendARGB(s, d, opa);
            break;
        case 29: // ConstAlphaBlend_SD_d：sopa 表 + 目标 alpha 也插值
            {
                uint o = opa > 127u ? opa + 1u : opa;
                uint iopa = 256u - o;
                uint a1 = s >> 24;
                uint a2 = d >> 24;
                uint addr = (a2 * o & 0xff00u) + (a1 * iopa >> 8);
                uint alpha = opacityOnOpacity(addr & 0xffu, (addr >> 8) & 0xffu);
                uint s1_ = s & 0x00ff00ffu;
                s1_ = ((s1_ + (((d & 0x00ff00ffu) - s1_) * alpha >> 8)) &
                       0x00ff00ffu);
                uint sm = s & 0x0000ff00u;
                uint dm = d & 0x0000ff00u;
                s1_ |= (a1 + ((a2 - a1) * o >> 8)) << 24;
                r = s1_ | ((sm + ((dm - sm) * alpha >> 8)) & 0x0000ff00u);
            }
            break;
        case 30: // AlphaBlend_SD：从目标向源插值（同一张纹理的交叉淡入）
            {
                uint s1_ = d & 0x00ff00ffu;
                s1_ = (s1_ + (((s & 0x00ff00ffu) - s1_) * opa >> 8)) &
                    0x00ff00ffu;
                uint dm = d & 0x0000ff00u;
                uint sm = s & 0x0000ff00u;
                r = s1_ | ((dm + ((sm - dm) * opa >> 8)) & 0x0000ff00u);
            }
            break;
        // ---- 预乘 alpha 空间的两支 ----
        case 31: // AlphaBlend_a / PerspectiveAlphaBlend_a
            {
                uint s2 = (opa == 255u)
                    ? s
                    : (s & 0x00ffffffu) + ((((s >> 24) * opa) >> 8) << 24);
                // alpha_to_premulalpha：把颜色乘上 alpha
                r = premulBlendAA(d, mulColorFac(s2, s2 >> 24) |
                                         (s2 & 0xff000000u));
            }
            break;
        case 32: // AdditiveAlphaBlend_a
            {
                uint s2 = s;
                if(opa != 255u)
                    s2 = (((s & 0x00ff00ffu) * opa >> 8) & 0x00ff00ffu) +
                        (((s >> 8) & 0x00ff00ffu) * opa & 0xff00ff00u);
                r = premulBlendAA(d, s2);
            }
            break;
        // ---- 纯色目标 alpha 修正（ConstColorAlphaBlend 系列）----
        case 33: // ConstColorAlphaBlend：保目标 alpha 的常量色淡入
            {
                uint c = u.color;
                uint s1 = (c & 0xff00ffu) * opa;
                uint cm = (c & 0xff00u) * opa;
                uint iopa = 255u - opa;
                r = (d & 0xff000000u) +
                    ((((d & 0xff00ffu) * iopa + s1) >> 8) & 0x00ff00ffu) +
                    ((((d & 0xff00u) * iopa + cm) >> 8) & 0x0000ff00u);
            }
            break;
        case 34: // ConstColorAlphaBlend_d：目标 alpha 也参与
            {
                uint c = u.color;
                uint dopa = d >> 24;
                uint alpha = opacityOnOpacity(dopa, opa);
                uint d1 = d & 0x00ff00ffu;
                d1 = ((d1 + (((c & 0x00ff00ffu) - d1) * alpha >> 8)) &
                      0x00ff00ffu) |
                    ((255u - ((255u - dopa) * (255u - opa) >> 8)) << 24);
                uint dm = d & 0x0000ff00u;
                uint cm = c & 0x0000ff00u;
                r = d1 | ((dm + ((cm - dm) * alpha >> 8)) & 0x0000ff00u);
            }
            break;
        case 35: // ConstColorAlphaBlend_a：预乘空间的常量色
            r = premulBlendACA(d, opa, opa ^ 0xffu,
                               mulColorFac(u.color & 0x00ffffffu, opa));
            break;
        // ---- 普通 alpha 混合的透明度变体（opa<255 才走这里）----
        case 36: // AlphaBlend：软件 hda_translucent_op<alpha_blend_func>
            {
                uint a = alphaOf(s, opa);
                r = (alphaBlend(d, s, a) & 0x00ffffffu) | keepAlpha;
            }
            break;
        case 37: // AdditiveAlphaBlend：软件 premulalpha_blend_HDA_o_functor
            {
                uint s2 = s;
                if(opa != 255u)
                    s2 = (((s & 0x00ff00ffu) * opa >> 8) & 0x00ff00ffu) +
                        (((s >> 8) & 0x00ff00ffu) * opa & 0xff00ff00u);
                uint sopa = (~s2) >> 24;
                uint acc = (((d & 0x00ff00ffu) * sopa >> 8) & 0x00ff00ffu) +
                    (((d & 0x0000ff00u) * sopa >> 8) & 0x0000ff00u);
                r = (satAdd(acc, s2) & 0x00ffffffu) | keepAlpha;
            }
            break;
        // ---- AlphaBlend_d：单趟算完 RGB 与新的目标 alpha ----
        case 23:
            {
                // opa==255 走软件 TVPAlphaBlend_d：源全透明/源不透明/目标全透明
                // 三个早退分支与 tvpgl.cpp 逐条一致（不透明源必须是精确的 s，
                // 不能按 >>8 的 alphaBlend 差 1）。opa<255 走 TVPAlphaBlend_do，
                // 没有早退，统一按 sopa 表公式算。
                //   bt = (srcA*opa)>>8（opa==255 时就是 srcA），at = dstA
                //   sopa = 255*bt/(at+bt-at*bt)，新 dstA = 255-(255-at)(255-bt)/255
                if(opa == 255u && (s >> 24) == 0u) {
                    r = d;
                } else if(opa == 255u && (s >> 24) == 255u) {
                    r = s;
                } else if(opa == 255u && (d >> 24) == 0u) {
                    r = s;
                } else {
                    uint bt = alphaOf(s, opa);
                    uint at = d >> 24;
                    uint sopa = opacityOnOpacity(at, bt);
                    uint newAlpha = negativeMul(at, bt);
                    r = (alphaBlend(d, s, sopa) & 0x00ffffffu) |
                        (newAlpha << 24);
                }
            }
            break;
        case 40: // AddBlend（opa<255）：add_blend_func + HDA
            r = addBlendOpa(d, s, opa) | keepAlpha;
            break;
        case 41: // DarkenBlend（opa<255）：darken_blend_func + HDA
            r = darkenBlendOpa(d, s, opa) | keepAlpha;
            break;
        case 42: // LightenBlend（opa<255）：lighten_blend_func + HDA
            r = lightenBlendOpa(d, s, opa) | keepAlpha;
            break;
        case 43: // ConstAlphaBlend（bmCopy + opa<255）
            r = constAlphaBlend(d, s, opa);
            break;
        default:
            r = d;
            break;
    }

    oColor = unpackOf(r);
}
