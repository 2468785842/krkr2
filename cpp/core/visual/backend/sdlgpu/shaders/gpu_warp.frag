#version 450

// G4 任意四边形/透视绘制的片元着色器：手动复刻软件
// krkr::imageops（cpp/core/imageops/ImageOps_native.cpp）的 warpRows/sample。
//
// 软件的做法：对 clip 内每个像素 (X,Y)，用 double 单应逆映射求出源像素索引
// 坐标 pos（texel 中心在整数坐标上），再把 pos 量化到 1/32 像素
// （lrint = 四舍六入五取偶），最后做整数双线性：
//   out = (p00*a + p01*b + p10*c + p11*d + 512) >> 10
//   a = (32-fx)(32-fy), b = fx(32-fy), c = (32-fx)fy, d = fx*fy
// 越界抽头按 0 计（软件 sample() 的 pointer() 用全零缓冲）。nearest 直接对
// pos 取整后取纹素。这里用 texelFetch 手动做同样的运算，在半格附近用定点逆矩阵
// 校正插值误差，避免量化到相邻格。
//
// 混合：软件的 warp 路径是"先把源 warp 成一张临时图，再按渲染方法把临时图
// 合成到目标"（RenderManager.cpp 的 OperatePerspective/OperateTriangles），
// 所以合成阶段的目标操作数是**同一像素的原目标内容**。这里对
// PerspectiveAlphaBlend_a / AlphaBlend_a 那条预乘 alpha 公式逐位复刻
// （tvpgl.h 的 mul_color / alpha_to_additive_alpha + blend_util_func.h 的
// premulalpha_blend_a_a_func），目标快照由 Device::WarpQuad 在绘制前拷一份。
layout(location = 0) in vec3 vUVW; // (u*d, v*d, d)
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;
// 目标快照（只覆盖 clip 矩形）。采样顺序决定 spirv-cross 给 MSL 分配的
// texture 索引：uSrc 必须先在 main 里被用到，C++ 侧 push 的槽序与之重合
// （bindings[0] = 源、bindings[1] = 权重、bindings[2] = 目标快照）。
layout(set = 2, binding = 1) uniform sampler2D uWeights;
layout(set = 2, binding = 2) uniform sampler2D uDst;

// 槽 0：源采样空间的整数边界 + 目标 clip 原点。
// 槽 0（b）：bounds.xy/zw 是软件会把源裁到四边形外接矩形（OperateTriangles
// 的 isSrcRect 分支）后的采样空间，裁掉的部分采样为 0；clip.xy 是本次绘制的
// 目标矩形原点，快照坐标 = gl_FragCoord.xy - clip.xy。
// 槽序必须与 main0 里的**首次使用顺序**一致：spirv-cross 按这个顺序给 MSL
// 分配 buffer 索引，SDL_GPU 的 push 槽也按同一份顺序，两套编号必须重合。
// fetchTexel 里先用到采样边界，所以边界在槽 0、逆矩阵在槽 1、参数在槽 2。
layout(set = 3, binding = 0) uniform WarpBounds {
    ivec4 bounds;
    ivec4 clip;
} b;
// 槽 2：插值模式、混合模式与不透明度。
//   x = 插值（0 nearest / 1 双线性 / 2 双三次）
//   y = 混合（0 copy RGBA / 1 copy RGB / 2 预乘 alpha 合成）
//   z = 不透明度（0..255；只有预乘 alpha 合成用）
layout(set = 3, binding = 2) uniform WarpParams { vec4 params; } p;

// 取一个纹素的 0..255 整数值；越界返回 0（与软件 sample() 一致）。
uvec4 fetchTexel(ivec2 at) {
    if(at.x < b.bounds.x || at.y < b.bounds.y || at.x >= b.bounds.z ||
       at.y >= b.bounds.w)
        return uvec4(0u);
    ivec2 size = ivec2(textureSize(uSrc, 0));
    if(at.x < 0 || at.y < 0 || at.x >= size.x || at.y >= size.y)
        return uvec4(0u);
    return uvec4(texelFetch(uSrc, at, 0) * 255.0 + 0.5);
}

// 把 B,G,R,A 四个字节拼成软件侧的 0xAARRGGBB（引擎扫描线是 B,G,R,A 顺序，
// 所以 .x 是最低字节 B）。不能用 byteOf(v*255) 那一套——这里的值已经是
// 0..255，再乘 255 会把源项放大 255 倍。
uint packBytes(uvec4 v) {
    return v.x | (v.y << 8) | (v.z << 16) | (v.w << 24);
}

// saturated_u8_add_func：逐字节饱和加（blend_util_func.h）。
uint satAdd(uint a, uint b) {
    uint tmp = ((a & b) + (((a ^ b) >> 1) & 0x7f7f7f7fu)) & 0x80808080u;
    tmp = (tmp << 1) - (tmp >> 7);
    return (a + b - tmp) | tmp;
}

// mul_color：按 fac 缩放颜色通道（不碰 alpha），>>8 截断。
uint mulColorFac(uint color, uint fac) {
    return (((((color & 0x00ff00u) * fac) & 0x00ff0000u) +
             (((color & 0xff00ffu) * fac) & 0xff00ff00u)) >>
            8);
}

// premulalpha_blend_a_a_func：alpha 乘算済みカラー同士の合成
//   Da' = Da + Sa - (Da*Sa>>8)，再减 Da'>>8 修正
//   Di  = sat(Si, (1-Sa)*Di)
uint premulBlendAA(uint d, uint s) {
    uint da = d >> 24;
    uint sa = s >> 24;
    da = da + sa - (da * sa >> 8);
    da -= (da >> 8);
    sa ^= 0xffu;
    s &= 0x00ffffffu;
    return (da << 24) + satAdd((((d & 0x00ff00ffu) * sa >> 8) & 0x00ff00ffu) +
                                   (((d & 0x0000ff00u) * sa >> 8) & 0x0000ff00u),
                               s);
}

// float 插值足以定位采样格。接近半格时比较 2*scale*分子 与
// (2*格号+1)*分母，避免透视除法舍入到错误的一侧。按 1024 进位，
// 每段只做 32 位整数运算，不需要设备支持 double 或 int64。
layout(set = 3, binding = 1) uniform WarpTransform { ivec4 columns[15]; } m;

ivec2 quantize(vec2 pos, int scale) {
    vec2 local = (pos - vec2(b.bounds.xy)) * float(scale);
    ivec2 result = ivec2(roundEven(local));
    if(any(lessThan(abs(fract(local) - 0.5), vec2(0.03))) &&
       all(lessThan(abs(local), vec2(1000000.0)))) {
        ivec2 pixel = ivec2(gl_FragCoord.xy) - b.clip.xy;
        ivec2 lo = ivec2(floor(local));
        ivec2 mid = lo * 2 + 1;
        ivec3 carry = ivec3(0);
        ivec2 diff = ivec2(0);
        ivec2 remainder = ivec2(0);
        for(int i = 0; i < 15; i += 3) {
            ivec3 v = m.columns[i].xyz * pixel.x +
                m.columns[i+1].xyz * pixel.y + m.columns[i+2].xyz + carry;
            carry = v >> 10;
            v &= ivec3(1023);
            diff += v.xy * (scale * 2) - v.z * mid;
            remainder |= diff & ivec2(1023);
            diff >>= 10;
        }
        diff += carry.xy * (scale * 2) - carry.z * mid;
        for(int k = 0; k < 2; ++k) {
            bool tie = diff[k] == 0 && remainder[k] == 0;
            bool upper = tie ? (lo[k] & 1) != 0 : (diff[k] < 0) == (carry.z < 0);
            result[k] = lo[k] + int(upper);
        }
    }
    return result + b.bounds.xy * scale;
}

uvec4 sampleCubic(ivec2 base, int phase) {
    ivec4 sum = ivec4(0);
    for(int pair = 0; pair < 8; ++pair) {
        ivec4 bytes = ivec4(texelFetch(uWeights, ivec2(pair, phase), 0) * 255.0 + 0.5);
        ivec2 weights = bytes.xz + (bytes.yw << 8);
        weights = (weights ^ ivec2(32768)) - 32768;
        ivec2 at = base + ivec2((pair & 1) * 2, pair >> 1) - 1;
        sum += ivec4(fetchTexel(at)) * weights.x;
        sum += ivec4(fetchTexel(at + ivec2(1, 0))) * weights.y;
    }
    return uvec4(clamp((sum + 16384) >> 15, 0, 255));
}

void main() {
    // 透视除法：vUVW 是屏幕线性插值出来的齐次值，除以 d 就是源像素索引坐标。
    vec2 pos = vUVW.xy / vUVW.z;
    uvec4 value;
    if(p.params.x < 0.5) {
        // nearest：软件 coordinate() = lrint，取整后直接取纹素
        value = fetchTexel(quantize(pos, 1));
    } else if(p.params.x > 1.5) {
        ivec2 fixedPos = quantize(pos, 32);
        value = sampleCubic(fixedPos >> 5, (fixedPos.y & 31) * 32 + (fixedPos.x & 31));
    } else {
        // 双线性：先量化到 1/32 像素，再用与软件相同的整数权重
        ivec2 fixedPos = quantize(pos, 32);
        int ixf = fixedPos.x, iyf = fixedPos.y;
        int ix = ixf >> 5, iy = iyf >> 5;
        int fx = ixf & 31, fy = iyf & 31;
        uvec4 p00 = fetchTexel(ivec2(ix, iy));
        uvec4 p01 = fetchTexel(ivec2(ix + 1, iy));
        uvec4 p10 = fetchTexel(ivec2(ix, iy + 1));
        uvec4 p11 = fetchTexel(ivec2(ix + 1, iy + 1));
        uint a = uint((32 - fx) * (32 - fy));
        uint b = uint(fx * (32 - fy));
        uint c = uint((32 - fx) * fy);
        uint d = uint(fx * fy);
        value = (p00 * a + p01 * b + p10 * c + p11 * d + uvec4(512u)) >> 10u;
    }
    if(p.params.y < 1.5) {
        // 纯写入：Copy 写 RGBA、CopyRgb 由管线的写掩码只写 RGB。
        oColor = vec4(value) / 255.0;
        return;
    }
    // 预乘 alpha 合成（PerspectiveAlphaBlend_a / AlphaBlend_a）。目标取
    // 快照里同一像素：快照是 clip 矩形按 (0,0) 拷出来的，所以
    // 快照坐标 = 目标像素 - clip 原点。
    ivec2 dstAt = ivec2(gl_FragCoord.xy) - b.clip.xy;
    uint d = packBytes(uvec4(texelFetch(uDst, dstAt, 0) * 255.0 + 0.5));
    uint s = packBytes(value);
    uint opa = uint(p.params.z + 0.5);
    // premulalpha_blend_a_d_o_func：opa!=255 时先把源 alpha 按 opa 缩放。
    if(opa != 255u)
        s = (s & 0x00ffffffu) + ((((s >> 24) * opa) >> 8) << 24);
    // alpha_to_additive_alpha：颜色按自身 alpha 预乘（TVPMulColor 截断）。
    uint r = premulBlendAA(d, mulColorFac(s, s >> 24) | (s & 0xff000000u));
    oColor = vec4(float(r & 0xffu), float((r >> 8) & 0xffu),
                  float((r >> 16) & 0xffu), float((r >> 24) & 0xffu)) /
        255.0;
}
