#version 450

// G4 任意四边形/透视绘制的片元着色器：手动复刻软件
// TVPImageOps（cpp/core/imageops/ImageOps_native.cpp）的 warpRows/sample。
//
// 软件的做法：对 clip 内每个像素 (X,Y)，用 double 单应逆映射求出源像素索引
// 坐标 pos（texel 中心在整数坐标上），再把 pos 量化到 1/32 像素
// （lrint = 四舍六入五取偶），最后做整数双线性：
//   out = (p00*a + p01*b + p10*c + p11*d + 512) >> 10
//   a = (32-fx)(32-fy), b = fx(32-fy), c = (32-fx)fy, d = fx*fy
// 越界抽头按 0 计（软件 sample() 的 pointer() 用全零缓冲）。nearest 直接对
// pos 取整后取纹素。这里用 texelFetch 手动做同样的运算，所以数值上只差
// float 与 double 在 1/32 量化边界上的取舍——这就是本任务声明的几何容差。
layout(location = 0) in vec3 vUVW; // (u*d, v*d, d)
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;

// 槽 0：x = 插值（0 nearest / 1 双线性），y = 混合（0 copy RGBA / 1 copy RGB /
// 2 alpha over），zw 保留。
// 槽序必须与 main0 里的**首次使用顺序**一致：spirv-cross 按这个顺序给 MSL 分配
// buffer 索引，SDL_GPU 的 push 槽也按同一份顺序，两套编号必须重合。fetchTexel
// 里先用到采样边界，所以边界在槽 0、参数在槽 1。
// 槽 0：源采样空间的整数边界。软件会把源裁到四边形外接矩形（OperateTriangles
// 的 isSrcRect 分支），裁掉的部分采样为 0；这里用同一组边界做越界判断。
layout(set = 3, binding = 0) uniform WarpBounds { ivec4 bounds; } b;
// 槽 1：插值模式与混合模式。
layout(set = 3, binding = 1) uniform WarpParams { vec4 params; } p;

// 取一个纹素的 0..255 整数值；越界返回 0（与软件 sample() 一致）。
vec4 fetchTexel(ivec2 at) {
    if(at.x < b.bounds.x || at.y < b.bounds.y || at.x >= b.bounds.z ||
       at.y >= b.bounds.w)
        return vec4(0.0);
    ivec2 size = ivec2(textureSize(uSrc, 0));
    if(at.x < 0 || at.y < 0 || at.x >= size.x || at.y >= size.y)
        return vec4(0.0);
    return floor(texelFetch(uSrc, at, 0) * 255.0 + 0.5);
}

void main() {
    // 透视除法：vUVW 是屏幕线性插值出来的齐次值，除以 d 就是源像素索引坐标。
    vec2 pos = vUVW.xy / vUVW.z;
    vec4 value;
    if(p.params.x < 0.5) {
        // nearest：软件 coordinate() = lrint，取整后直接取纹素
        value = fetchTexel(ivec2(int(roundEven(pos.x)), int(roundEven(pos.y))));
    } else {
        // 双线性：先量化到 1/32 像素，再用与软件相同的整数权重
        int ixf = int(roundEven(pos.x * 32.0));
        int iyf = int(roundEven(pos.y * 32.0));
        int ix = ixf >> 5, iy = iyf >> 5;
        int fx = ixf & 31, fy = iyf & 31;
        vec4 p00 = fetchTexel(ivec2(ix, iy));
        vec4 p01 = fetchTexel(ivec2(ix + 1, iy));
        vec4 p10 = fetchTexel(ivec2(ix, iy + 1));
        vec4 p11 = fetchTexel(ivec2(ix + 1, iy + 1));
        float a = float((32 - fx) * (32 - fy));
        float b = float(fx * (32 - fy));
        float c = float((32 - fx) * fy);
        float d = float(fx * fy);
        value = floor((p00 * a + p01 * b + p10 * c + p11 * d + 512.0) / 1024.0);
    }
    oColor = clamp(value, 0.0, 255.0) / 255.0;
}
