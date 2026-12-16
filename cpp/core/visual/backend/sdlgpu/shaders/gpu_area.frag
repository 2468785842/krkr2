#version 450

// Area（StretchType=1 / stFastLinear）缩放：两趟可分离，逐位复刻
// cpp/core/imageops/ImageOps_native.cpp 的 resizeArea。
//
// 软件有两条分支：
//   1) 整数倍缩小（sw % dw == 0 && sh % dh == 0）：逐块整数累加，2x2 特例
//      是 (sum + 2) >> 2，其余是 rounded(float(sum) * 1/(sx*sy))；
//   2) 其它（两个方向都缩小）：areaAxis 的变长权重，逐行做 Σx 后乘行权重
//      再 Σy，最后 rounded()。
// rounded() 是"四舍六入五取偶"（不是 round()），见下面的 roundEvenInt。
//
// 权重与源下标都由 CPU 侧用软件同一套 double/float 算式生成后上传：一张
// RGBA32F 表，R = 源下标、G = 权重，排列是 [抽头][目标列]。缺的抽头补
// (0, 0.0)：加 0 不改变求和结果，所以不需要把长度写进表里。
//
// 累加顺序必须与软件逐位一致（先按抽头顺序做 mul+add），所以累加变量用
// precise 禁止 FMA 收缩——收缩会改变最后一位，进而偶尔让取整差 1。
layout(location = 0) out vec4 oColor;

// binding 号同时是 SDL_GPU 的 texture 槽号：C++ 侧
// SDL_BindGPUFragmentSamplers 的顺序与这里一致（见 SdlGpu.cpp 的
// Device::ResampleArea）。改这里之后务必核对生成的 GpuShaders.h 里 main0
// 的签名。
layout(set = 2, binding = 0) uniform sampler2D uWeights; // RGBA32F 抽头表
layout(set = 2, binding = 1) uniform sampler2D uSrc; // 水平趟读图层，垂直趟读中间

// 槽 0：x = 抽头数，y = 1 表示垂直趟，z = 取整模式（0 浮点 / 1 整数倍 /
// 2 整数倍 2x2），w = 整数倍的 1/(sx*sy)。
// 槽 1：源矩形原点（只有水平趟用；垂直趟的源是中间纹理，行号就是抽头下标）。
// 槽序必须与 main 里的首次使用顺序一致：spirv-cross 按首次使用给 MSL 分配
// buffer 索引，而 Vulkan 按 binding 号取槽，两套编号必须重合（见
// GpuShaders.h 的 main0 签名与 SdlGpu.cpp 的 push 顺序）。
layout(set = 3, binding = 0) uniform AreaParams { vec4 params; } p;
layout(set = 3, binding = 1) uniform AreaOrigin { vec4 origin; } o;

// 软件电视 op 的 rounded()：四舍六入五取偶。
int roundEvenInt(float v) {
    float lo = floor(v);
    int base = int(lo);
    float frac = v - lo;
    if(frac > 0.5)
        return base + 1;
    if(frac < 0.5)
        return base;
    return base + (base & 1);
}

// 垂直趟的取整 + 饱和（软件 byte(clamp(v, 0, 255))）。
float finishChannel(float v, int roundMode, float scale) {
    int q;
    if(roundMode == 0)
        q = roundEvenInt(v);
    else if(roundMode == 2)
        q = (int(v) + 2) >> 2;
    else
        q = roundEvenInt(v * scale);
    return float(clamp(q, 0, 255)) / 255.0;
}

void main() {
    const ivec2 pos = ivec2(gl_FragCoord.xy);
    const int taps = int(p.params.x + 0.5);
    const bool vertical = p.params.y > 0.5;
    const int roundMode = int(p.params.z + 0.5);
    const float scale = p.params.w;

    const vec2 wsize = vec2(textureSize(uWeights, 0));
    const vec2 srcSize = vec2(textureSize(uSrc, 0));
    // 表按 [抽头][目标列] 排：u 是目标列（水平趟取 x、垂直趟取 y），v 是抽头。
    const float u =
        ((vertical ? float(pos.y) : float(pos.x)) + 0.5) / wsize.x;

    precise vec4 sum = vec4(0.0);
    for(int t = 0; t < taps; ++t) {
        const vec2 tap =
            texture(uWeights, vec2(u, (float(t) + 0.5) / wsize.y)).rg;
        const int index = int(tap.x + 0.5);
        // 水平趟：源像素 (origin + (目标列, 源行))；垂直趟：中间纹理的第
        // index 行（index 是相对源矩形原点的行号）。
        const vec2 sp = vertical
            ? vec2(float(pos.x), float(index))
            : vec2(o.origin.x + float(index), o.origin.y + float(pos.y));
        const vec4 texel = texture(uSrc, (sp + 0.5) / srcSize);
        // 水平趟的源是 RGBA8：先精确还原 0..255 的整数值再乘权重（软件乘的
        // 是 uint8 转成 float 的整数值，不是 k/255）；垂直趟的源是浮点中间
        // 纹理，值域就是 0..255，原样用。
        const vec4 value = vertical ? texel : floor(texel * 255.0 + 0.5);
        sum = sum + value * tap.y;
    }

    if(!vertical) {
        // 中间纹理是 RGBA32F，存的是 0..255 的浮点加权和，不做取整。
        oColor = sum;
        return;
    }
    oColor = vec4(finishChannel(sum.x, roundMode, scale),
                  finishChannel(sum.y, roundMode, scale),
                  finishChannel(sum.z, roundMode, scale),
                  finishChannel(sum.w, roundMode, scale));
}

