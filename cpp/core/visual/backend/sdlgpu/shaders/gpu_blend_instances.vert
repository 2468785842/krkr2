#version 450

// 与 SdlGpu.cpp 的 MaxBatchDraws 一致。每个实例使用裁剪空间的两个对角点。
layout(set = 1, binding = 0, std140) uniform Regions {
    vec4 bounds[32];
} u;
layout(location = 0) out vec2 vUV;

void main() {
    vec2 corners[6] = vec2[6](vec2(0,0), vec2(1,0), vec2(0,1),
                              vec2(0,1), vec2(1,0), vec2(1,1));
    vec4 rect = u.bounds[gl_InstanceIndex];
    vUV = corners[gl_VertexIndex];
    gl_Position = vec4(mix(rect.xy, rect.zw, vUV), 0.0, 1.0);
}
