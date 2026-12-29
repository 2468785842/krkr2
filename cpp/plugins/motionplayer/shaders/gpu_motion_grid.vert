#version 450

// 精确 SLA 已有裁剪后的二维点。直接按 gpu_motion_mesh.comp 的顺序取点，
// 不生成每格六份中间顶点。相邻的两个点共用一个 std140 槽。
layout(set = 1, binding = 0, std140) uniform Grid {
    ivec4 dims;
    vec4 sizes; // 目标宽高、源宽高
    vec4 points[256];
};
layout(location = 0) out vec3 vUVW;

void main() {
    const int cols = dims.x - 1;
    const int cell = gl_VertexIndex / 6;
    const int corner = gl_VertexIndex % 6;
    // TL, TR, BL, TR, BR, BL。折叠网格的覆盖顺序也必须一致。
    const int x = cell % cols + int(corner == 1 || corner == 3 || corner == 4);
    const int y = cell / cols + int(corner == 2 || corner >= 4);
    const int index = y * dims.x + x;
    const vec4 pair = points[index >> 1];
    const vec2 p = (index & 1) == 0 ? pair.xy : pair.zw;
    // 与计算管线相同，先乘后除，避免非整数 UV 跨过采样边界。
    precise vec2 scaled = sizes.zw * vec2(x, y);
    precise vec2 uv = scaled / vec2(cols, dims.y - 1);
    vUVW = vec3(uv, 1.0);
    gl_Position = vec4(p.x / sizes.x * 2.0 - 1.0,
                       1.0 - p.y / sizes.y * 2.0, 0.0, 1.0);
}
