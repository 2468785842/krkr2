#version 450

// 仿射/透视变换覆盖裁剪矩形，在四角携带逆映射后的齐次源坐标。
// 顶点顺序与 gpu_warp.vert 调用方的两个三角形一致。
layout(set = 1, binding = 0, std140) uniform Quad {
    vec4 size;
    vec4 clip;
    vec4 uvw[4];
};
layout(location = 0) out vec3 vUVW;

void main() {
    const int order[6] = int[6](0, 1, 2, 0, 2, 3);
    int i = order[gl_VertexIndex];
    vec2 p = vec2(i == 1 || i == 2 ? clip.z : clip.x,
                  i >= 2 ? clip.w : clip.y);
    vUVW = uvw[i].xyz;
    gl_Position = vec4(p.x / size.x * 2.0 - 1.0,
                       1.0 - p.y / size.y * 2.0, 0.0, 1.0);
}
