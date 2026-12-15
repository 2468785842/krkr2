#version 450

// 单纹理"读目标 + 整数运算"算子。逐位复刻软件实现，不做浮点近似：
//   cpp/core/visual/tvpgl.cpp        TVPDoGrayScale_c / TVPAdjustGamma_c /
//                                    TVPAdjustGamma_a_c /
//                                    TVPConvertAdditiveAlphaToAlpha_c /
//                                    TVPConvertAlphaToAdditiveAlpha_c /
//                                    TVPRemoveConstOpacity_c
//   cpp/core/imageops/ImageOps_native.cpp  boxBlur<4, uint32>（可分离两趟）
// 定点表（TVPDivTable 256x256、TVPRecipTable256_16、gamma 的 R/G/B 各 256）
// 由 Device 原样上传成 R8 纹理，这里只查表，不在 shader 里重算。
//
// 槽序契约（改着色器后务必核对生成的 GpuShaders.h 的 main0 签名）：
// spirv-cross 按 SPIR-V 里首次使用的顺序给 MSL 分配 buffer(N)/texture(N)，
// 而查表助手函数写在 main 之前，所以生成的 MSL 顺序是
//   uniform ：b(0) u(1) r(2) s(3)        —— 4 个槽（Vulkan 每阶段至少保证 4 个
//            uniform buffer；第 5、6 个槽在部分驱动上静默读 0，实测 r/s 读不到）
//   sampler ：uDivTable(0) uRecipTable(1) uAux(2) uDst(3) uSrc(4)
// Vulkan 按 layout(binding) 取槽。两套编号必须一致，C++ 侧（SdlGpu.cpp 的
// Filter/BoxBlur）按同一顺序 push 与绑定。
// uAux 是一张 R8 辅助表：AdjustGamma* 时是 256x3 的 gamma 表（行 R/G/B），
// BoxBlur 垂直趟时是 256x1 的平局取向表（见 evenBit）。两者不会同时使用。

layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 4) uniform sampler2D uSrc; // 源 / 水平趟结果
layout(set = 2, binding = 3) uniform sampler2D uDst; // 目标快照
layout(set = 2, binding = 0) uniform sampler2D uDivTable; // R8 256x256
layout(set = 2, binding = 1) uniform sampler2D uRecipTable; // R8 256x2
layout(set = 2, binding = 2) uniform sampler2D uAux; // R8：gamma 表 / 平局表

// 槽 0：op 与三个标量（每个槽 ≤16 字节）。
//   op：0 DoGrayScale，1 AdjustGamma，2 AdjustGamma_a，3 AlphaToAdditiveAlpha，
//       4 AdditiveAlphaToAlpha，5 RemoveConstOpacity，6 BoxBlur 水平趟，
//       7 BoxBlur 垂直趟
//   p0：RemoveConstOpacity 的 strength（= 255 - opa）；BoxBlur 的 divScale
//   p1：BoxBlur 的 divDelta
//   kernel：BoxBlur 该趟的核长度（水平 kw / 垂直 kh）
layout(set = 3, binding = 1) uniform Params {
    int op;
    int p0;
    int p1;
    int kernel;
} u;

// 槽 1：绘制矩形（目标原点 xy、宽高 zw = 源矩形宽高，1:1）。
layout(set = 3, binding = 2) uniform RectParams { vec4 rect; } r;
// 槽 3：源矩形原点（像素）与源纹理尺寸（Filter 路径下即目标快照的尺寸）。
// 尺寸显式传入而不用 textureSize：
// 水平趟的源是图层纹理（矩形只是其中一块），垂直趟的源是"只增不减"复用的
// RGBA32F 暂存纹理，都可能比本次矩形大。
layout(set = 3, binding = 3) uniform SrcParams { vec4 src; } s;
// 槽 3：BoxBlur 的核面积与钳制边界（area = kw*kh；clampBytes = width*4/16*16）。
layout(set = 3, binding = 0) uniform BlurParams {
    int area;
    int clampBytes;
    int pad0;
    int pad1;
} b;

uint byteOf(float v) { return uint(v * 255.0 + 0.5); }

vec4 unpackOf(uint v) {
    return vec4(float((v >> 0) & 0xffu), float((v >> 8) & 0xffu),
                float((v >> 16) & 0xffu), float((v >> 24) & 0xffu)) /
        255.0;
}

uint packOf(vec4 s) {
    return (byteOf(s.w) << 24) | (byteOf(s.z) << 16) | (byteOf(s.y) << 8) |
        byteOf(s.x);
}

// TVPDivTable[(a << 8) | b]：软件写成 t = ((x >> 16) & 0xff00) + TVPDivTable，
// t[(x >> 16) & 0xff]，即行 = alpha、列 = 通道值。
uint divTableAt(uint row, uint col) {
    vec2 uv = (vec2(float(col), float(row)) + 0.5) / 256.0;
    return byteOf(texture(uDivTable, uv).r);
}

// TVPRecipTable256_16[alpha] 是 16 位：高字节放第 1 行、低字节放第 0 行。
uint recipAt(uint alpha) {
    vec2 uvH = (vec2(float(alpha), 1.0) + 0.5) / vec2(256.0, 2.0);
    vec2 uvL = (vec2(float(alpha), 0.0) + 0.5) / vec2(256.0, 2.0);
    return (byteOf(texture(uRecipTable, uvH).r) << 8) |
        byteOf(texture(uRecipTable, uvL).r);
}

// gamma 表（uAux，宽 256、高 3）：行 0 = temp->R、1 = temp->G、2 = temp->B。
uint gammaAt(int channel, uint v) {
    vec2 uv = (vec2(float(v), float(channel)) + 0.5) / vec2(256.0, 3.0);
    return byteOf(texture(uAux, uv).r);
}

// 软件 reflect()：对称反射，周期 2*(n-1)，n == 1 时恒 0。
// GLSL 的 % 对负操作数结果未定义（不同驱动可能不同），所以先取绝对值再
// 用"周期减余数"还原负数，保证与 C 的截断取余一致。
int reflect(int i, int n) {
    if(n == 1)
        return 0;
    int period = 2 * (n - 1);
    bool negative = i < 0;
    int a = negative ? -i : i;
    int r = a % period;
    if(negative)
        r = (period - r) % period;
    return r < n ? r : period - r;
}

// TVPDoGrayScale_c
uint doGrayScale(uint d) {
    uint v = ((d & 0xffu) * 19u) + (((d >> 8) & 0xffu) * 183u) +
        (((d >> 16) & 0xffu) * 54u);
    return ((v >> 8) * 0x10101u) + (d & 0xff000000u);
}

// TVPAdjustGamma_c：只处理 d > 0x00ffffff 的像素。
uint adjustGamma(uint d) {
    if(d <= 0x00ffffffu)
        return d;
    uint t = gammaAt(0, d & 0xffu);
    d >>= 8;
    t += gammaAt(1, d & 0xffu) << 8;
    d >>= 8;
    t += gammaAt(2, d & 0xffu) << 16;
    t += (d & 0xff00u) << 16;
    return t;
}

// TVPAdjustGamma_a_c
uint adjustGammaA(uint d) {
    uint d_tmp;
    if(d >= 0xff000000u) {
        d_tmp = gammaAt(0, d & 0xffu);
        d_tmp |= gammaAt(1, (d >> 8) & 0xffu) << 8;
        d_tmp |= gammaAt(2, (d >> 16) & 0xffu) << 16;
        d_tmp |= 0xff000000u;
        return d_tmp;
    }
    if(d == 0u)
        return d;
    uint alpha = d >> 24;
    uint alpha_adj = alpha + (alpha >> 7);
    uint recip = recipAt(alpha);
    uint t;
    // 通道顺序照抄软件（低位用 R 表、中位 G 表、高位 B 表），不调换。
    t = d & 0xffu;
    if(t > alpha)
        d_tmp = ((gammaAt(0, 255u) * alpha_adj) >> 8) + t - alpha;
    else
        d_tmp = (gammaAt(0, (recip * t) >> 8) * alpha_adj) >> 8;
    t = (d >> 8) & 0xffu;
    if(t > alpha)
        d_tmp |= ((gammaAt(1, 255u) * alpha_adj >> 8) + t - alpha) << 8;
    else
        d_tmp |= (gammaAt(1, (recip * t) >> 8) * alpha_adj >> 8) << 8;
    t = (d >> 16) & 0xffu;
    if(t > alpha)
        d_tmp |= ((gammaAt(2, 255u) * alpha_adj >> 8) + t - alpha) << 16;
    else
        d_tmp |= (gammaAt(2, (recip * t) >> 8) * alpha_adj >> 8) << 16;
    d_tmp |= d & 0xff000000u;
    return d_tmp;
}

// TVPConvertAdditiveAlphaToAlpha_c（MAY LOSE ADDITIVE STUFF）
uint additiveToAlpha(uint d) {
    uint a = d >> 24;
    return (d & 0xff000000u) + (divTableAt(a, (d >> 16) & 0xffu) << 16) +
        (divTableAt(a, (d >> 8) & 0xffu) << 8) + divTableAt(a, d & 0xffu);
}

// TVPMulColor(color, fac)
uint mulColor(uint color, uint fac) {
    return (((((color & 0x00ff00u) * fac) & 0x00ff0000u) +
             (((color & 0xff00ffu) * fac) & 0xff00ff00u)) >> 8);
}

// TVPConvertAlphaToAdditiveAlpha_c = TVPAlphaToAdditiveAlpha(d)
uint alphaToAdditive(uint d) {
    return mulColor(d, d >> 24) + (d & 0xff000000u);
}

// TVPRemoveConstOpacity_c（strength = 255 - opa）
uint removeConstOpacity(uint d, uint strength) {
    return (d & 0xffffffu) + ((((d >> 24) * strength) << 16) & 0xff000000u);
}

// 平局取向表（uAux，256x1）：bit k 已由 CPU 按软件 double 运算展开成字节
// （1 = 取 k+1，0 = 取 k）。
uint evenBit(int k) {
    vec2 uv = (vec2(float(k)) + 0.5) / vec2(256.0, 1.0);
    return byteOf(texture(uAux, uv).r);
}

// 软件 rounded()：四舍六入五取偶，平局点查 CPU 预先算好的位。
//   软件：v = sum * (1.0/area)（double）；lo = floor(v)；frac = v - lo；
//         lo + (frac > .5 || (frac == .5 && (lo & 1)))
// 平局（frac == .5）只可能在 sum = (2k+1)*area/2 处出现，此时 lo = k。
int roundedDiv(uint sum, int area) {
    int lo = int(sum) / area;
    int rem = int(sum) - lo * area;
    int twice = 2 * rem;
    if(twice > area)
        return lo + 1;
    if(twice < area)
        return lo;
    return lo + int(evenBit(lo));
}

// 软件 boxBlur 的逐字节除法（area = kw*kh）：
//   area == 1   ：原样输出
//   area <= 256 ：(sum + divDelta) * divScale >> 23；行内字节下标
//                 < width/16*16 的前缀再 min(value, 255)
//   否则        ：byte(rounded(sum * (1.0/area)))
uint blurDivide(uint sum, int byteIndex, int clampBytes) {
    int area = b.area;
    if(area == 1)
        return sum;
    if(area <= 256) {
        uint value = ((sum + uint(u.p1)) * uint(u.p0)) >> 23;
        if(byteIndex < clampBytes)
            value = min(value, 255u);
        return value;
    }
    return uint(clamp(roundedDiv(sum, area), 0, 255));
}

void main() {
    ivec2 frag = ivec2(gl_FragCoord.xy);
    ivec2 local = frag - ivec2(r.rect.xy);
    // 快照纹理按尺寸只增不减复用，可能比本次矩形大：UV 必须按快照纹理尺寸
    // 归一化（s.src.zw），不能用矩形尺寸。
    vec2 uvD = (vec2(local) + 0.5) / s.src.zw;
    uint d = packOf(texture(uDst, uvD));

    int op = u.op;
    if(op == 6) {
        // BoxBlur 水平趟：对 reflect(x + k - kw/2) 的 kw 个像素逐字节求和，
        // 结果存进 RGBA32F 暂存纹理（整数，≤ 255*kw，精确）。
        int kw = u.kernel;
        vec4 sum = vec4(0.0);
        for(int k = 0; k < kw; ++k) {
            int x = reflect(local.x + k - kw / 2, int(r.rect.z));
            vec2 uv = (s.src.xy + vec2(float(x), float(local.y)) + 0.5) / s.src.zw;
            // UNORM 往返要用 +0.5 取整还原成精确字节（v*255 会有 ±ε）。
            vec4 t = texture(uSrc, uv);
            sum += vec4(byteOf(t.x), byteOf(t.y), byteOf(t.z), byteOf(t.w));
        }
        oColor = sum;
        return;
    }
    if(op == 7) {
        // BoxBlur 垂直趟：对 reflect(y + k - kh/2) 的 kh 行求和（每通道一个
        // 精确整数），再逐字节除法。
        int kh = u.kernel;
        vec4 sum = vec4(0.0);
        for(int k = 0; k < kh; ++k) {
            int y = reflect(local.y + k - kh / 2, int(r.rect.w));
            vec2 uv = (s.src.xy + vec2(float(local.x), float(y)) + 0.5) / s.src.zw;
            sum += texture(uSrc, uv);
        }
        int clampBytes = b.clampBytes;
        uvec4 bytes = uvec4(
            blurDivide(uint(sum.x), local.x * 4 + 0, clampBytes),
            blurDivide(uint(sum.y), local.x * 4 + 1, clampBytes),
            blurDivide(uint(sum.z), local.x * 4 + 2, clampBytes),
            blurDivide(uint(sum.w), local.x * 4 + 3, clampBytes));
        oColor = unpackOf(bytes.x | (bytes.y << 8) | (bytes.z << 16) |
                          (bytes.w << 24));
        return;
    }

    uint result = d;
    if(op == 0)
        result = doGrayScale(d);
    else if(op == 1)
        result = adjustGamma(d);
    else if(op == 2)
        result = adjustGammaA(d);
    else if(op == 3)
        result = alphaToAdditive(d);
    else if(op == 4)
        result = additiveToAlpha(d);
    else if(op == 5)
        result = removeConstOpacity(d, uint(u.p0));
    else if(op == 8) {
        // Gray(R8) 上的 ConstColorAlphaBlend：唯一通道是覆盖率/alpha，
        // 该算子保持目标 alpha，因此覆盖率不变（高字节对 R8 目标无意义）。
        result = d;
    } else if(op == 9) {
        // Gray _d：目标覆盖率按 (255 - ((255-d)*(255-opa)>>8)) 更新，
        // 与 32 位公式里目标 alpha 的结果一致。
        uint cov = d & 0xffu;
        uint opa = uint(u.p0);
        uint nd = 255u - ((255u - cov) * (255u - opa) >> 8);
        result = (d & 0xffffff00u) | nd;
    } else if(op == 10) {
        // Gray _a：饱和加算两个 alpha（TVPAddAlphaBlend_a_ca 的 dopa）。
        uint cov = d & 0xffu;
        uint opa = uint(u.p0);
        uint nd = cov + opa - (cov * opa >> 8);
        nd -= nd >> 8;
        result = (d & 0xffffff00u) | nd;
    } else if(op == 11) {
        // Layer.light：RGB 查 256 项表（三行相同），alpha 原样保留。
        result = (d & 0xff000000u) | gammaAt(0, d & 0xffu) |
            (gammaAt(1, (d >> 8) & 0xffu) << 8) |
            (gammaAt(2, (d >> 16) & 0xffu) << 16);
    }
    oColor = unpackOf(result);
}
