#version 450

// G4 任意几何的顶点着色器：顶点就是目标窗口坐标（像素角点），片元拿到的是
// 源像素索引空间里的**齐次坐标** (u*d, v*d, d)。
//
// 为什么顶点覆盖的是裁剪矩形而不是四边形本身：软件 OperateTriangles /
// OperatePerspective 在非轴对齐时走 krkr::imageops::WarpPerspective——它把整个
// clip 矩形逐像素反投影采样（四边形外也跟着外推，越界处写 0）。只光栅化
// 四边形本身会让四边形外的区域留着目标原有内容，与软件不一致（旋转图层会
// 出现残影）。所以几何覆盖 clip 矩形，四边形的形状由单应映射带进来：由于
// 映射是投影的，画在裁剪矩形四角上的齐次值经屏幕线性插值后除以 d，处处都
// 等于同一个单应映射，四边形内外都对得上。
layout(location = 0) in vec2 aPos; // 目标窗口坐标（像素角点）
layout(location = 1) in vec3 aUVW; // (u*d, v*d, d)：源像素索引坐标的齐次值
layout(location = 0) out vec3 vUVW;

// SDL_GPU 的 SPIR-V 约定：顶点阶段的 uniform 在 set 1，由 push 提供。
layout(set = 1, binding = 0) uniform TargetSize { vec2 size; } t;

void main() {
    vUVW = aUVW;
    // 窗口坐标（像素角点，y 向下）→ NDC。
    gl_Position = vec4(aPos.x / t.size.x * 2.0 - 1.0,
                       1.0 - aPos.y / t.size.y * 2.0, 0.0, 1.0);
}
