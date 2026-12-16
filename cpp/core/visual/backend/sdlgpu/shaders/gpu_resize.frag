#version 450

// 权重重采样：把源纹理的 (sx0,sy0,sw,sh) 重采样成 dw×dh。
//
// 逐位复刻软件 krkr::imageops::Resize 的 Linear / Cubic 实现：权重由 CPU 侧用
// 与软件同一份生成代码算成 Q11（2048）定点系数后上传，这里只做加权求和，
// 所以两边结果逐通道 ≤1（多数像素完全相同）。本趟只重采样、不混合；调用方
// 把结果当作 1:1 的源交给既有混合算子，与软件"先 Resize 再 DoRender"的顺序
// 一致。
//
// 权重纹理是一张 RGBA32F、高 4 行的常驻纹理（宽 max(dw,dh)，只增不减复用）：
//   第 0 行 = X 权重、第 1 行 = X 偏移、第 2 行 = Y 权重、第 3 行 = Y 偏移。
// 偏移已在 CPU 侧按源矩形尺寸钳制过，系数是精确整数，浮点只是搬运格式。
layout(location = 0) out vec4 oColor;

// binding 编号必须与 C++ 侧 SDL_BindGPUFragmentSamplers 的顺序一致：权重表在
// 前、源纹理在后（spirv-cross 按首次使用顺序分配 MSL 的 texture 索引）。
layout(set = 2, binding = 0) uniform sampler2D uWeights;
layout(set = 2, binding = 1) uniform sampler2D uSrc;

// SDL_GPU 的 push uniform 单槽只可靠送达 16 字节，所以拆成两个槽；槽序与
// 着色器里首次使用的顺序一致（SdlGpu.cpp 的 ResampleWeighted 按同一顺序压）。
layout(set = 3, binding = 0) uniform ResizeParams {
    vec4 geom; // xy = 目标像素数 (dw,dh)，zw = 源矩形原点 (sx0,sy0)
} p;

layout(set = 3, binding = 1) uniform ResizeExtent {
    vec4 ext; // xy = 源矩形尺寸 (sw,sh)，z = 1 表示 cubic
} e;

// 软件 ResizeFiltered 的 Linear 垂直合成：水平成绩先 >>4 存成 16 位，再逐行
// >>16 相加、+2 后 >>2 饱和。全为非负整数，逐位等价。
int linearChannel(int h0, int h1, int b0, int b1) {
    int sum = ((h0 >> 4) * b0 >> 16) + ((h1 >> 4) * b1 >> 16);
    return clamp((sum + 2) >> 2, 0, 255);
}

// 软件 rounded()：四舍六入五取偶（与 C 标准库的 nearbyint 不同，不能直接用
// round()）。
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

// 软件 ResizeFiltered 的 Cubic 垂直合成。前一种（浮点）用于行内字节下标
// < 8*(dw*4/8) 的前缀，后一种（整数）用于尾部——软件就是按行内字节下标分界，
// 两个公式并不等价，必须逐分支复刻。
int cubicChannel(int h0, int h1, int h2, int h3, vec4 w, bool tail) {
    if(tail) {
        int sum = h0 * int(w.x) + h1 * int(w.y) + h2 * int(w.z) +
            h3 * int(w.w);
        return clamp((sum + (1 << 21)) >> 22, 0, 255);
    }
    float scale = 1.0 / (2048.0 * 2048.0);
    // 加法顺序必须与软件一致：从第 3 个抽头开始往回累加。
    float sum = float(h3) * (w.w * scale);
    sum = float(h2) * (w.z * scale) + sum;
    sum = float(h1) * (w.y * scale) + sum;
    sum = float(h0) * (w.x * scale) + sum;
    return clamp(roundEvenInt(sum), 0, 255);
}

void main() {
    // 先读 p.geom 再读 e.ext：spirv-cross 按首次使用顺序给 MSL 分配 uniform
    // buffer 索引，C++ 的 push 槽序与此一致。
    const int dw = int(p.geom.x + 0.5);
    const int sx0 = int(p.geom.z + 0.5);
    const int sy0 = int(p.geom.w + 0.5);
    const bool cubic = e.ext.z > 0.5;
    const int taps = cubic ? 4 : 2;
    const ivec2 pos = ivec2(gl_FragCoord.xy);
    // 采样顺序决定 MSL 的 texture 索引，必须先权重表后源纹理（与 C++ 的
    // bindings 顺序一致）。
    const ivec2 wsize = textureSize(uWeights, 0);
    const vec2 srcSize = vec2(textureSize(uSrc, 0));
    const float ux = (float(pos.x) + 0.5) / float(wsize.x);
    const float uy = (float(pos.y) + 0.5) / float(wsize.x);
    const vec4 wx = texture(uWeights, vec2(ux, 0.5 / float(wsize.y)));
    const vec4 ox = texture(uWeights, vec2(ux, 1.5 / float(wsize.y)));
    const vec4 wy = texture(uWeights, vec2(uy, 2.5 / float(wsize.y)));
    const vec4 oy = texture(uWeights, vec2(uy, 3.5 / float(wsize.y)));

    const int xs[4] = int[4](sx0 + int(ox.x), sx0 + int(ox.y),
                             sx0 + int(ox.z), sx0 + int(ox.w));
    const int ys[4] = int[4](sy0 + int(oy.x), sy0 + int(oy.y),
                             sy0 + int(oy.z), sy0 + int(oy.w));
    const int weightX[4] = int[4](int(wx.x), int(wx.y), int(wx.z), int(wx.w));
    const int knot = (dw * 4) / 8 * 8; // 软件里浮点/整数两种 cubic 公式的分界

    vec4 result = vec4(0.0);
    for(int c = 0; c < 4; ++c) {
        // 每个垂直抽头先做完水平方向的整数加权和（软件先算水平再算垂直）。
        int h[4] = int[4](0, 0, 0, 0);
        for(int j = 0; j < taps; ++j) {
            int sum = 0;
            for(int k = 0; k < taps; ++k) {
                vec4 texel = texture(
                    uSrc, (vec2(float(xs[k]), float(ys[j])) + 0.5) / srcSize);
                int value = int(texel[c] * 255.0 + 0.5);
                sum += value * weightX[k];
            }
            h[j] = sum;
        }
        int value;
        if(cubic)
            value = cubicChannel(h[0], h[1], h[2], h[3], wy,
                                 (pos.x * 4 + c) >= knot);
        else
            value = linearChannel(h[0], h[1], int(wy.x), int(wy.y));
        result[c] = float(value) / 255.0;
    }
    oColor = result;
}
