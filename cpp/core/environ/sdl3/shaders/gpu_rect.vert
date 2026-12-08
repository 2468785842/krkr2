#version 450

// 矩形拷贝：视口被设为目标矩形，顶点仍是全屏三角形，UV 由 push uniform
// 缩放到源矩形的相对位置。
layout(location = 0) out vec2 vUV;

// SDL_GPU 的 SPIR-V 约定：uniform 数据在 set 1，由 push 提供。
layout(set = 1, binding = 0) uniform Transform {
    vec4 uv_scale_offset; // xy = scale, zw = offset
} u;

void main() {
    vec2 pos[3] = vec2[3](vec2(-1.0, -3.0), vec2(-1.0, 1.0), vec2(3.0, 1.0));
    vec2 uv[3] = vec2[3](vec2(0.0, 2.0), vec2(0.0, 0.0), vec2(2.0, 0.0));
    gl_Position = vec4(pos[gl_VertexIndex], 0.0, 1.0);
    vUV = uv[gl_VertexIndex] * u.uv_scale_offset.xy + u.uv_scale_offset.zw;
}
