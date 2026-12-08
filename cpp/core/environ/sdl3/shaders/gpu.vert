#version 450

// 全屏三角形：不需要顶点缓冲，靠 gl_VertexIndex 生成覆盖屏幕的三个顶点。
layout(location = 0) out vec2 vUV;

void main() {
    vec2 pos[3] = vec2[3](vec2(-1.0, -3.0), vec2(-1.0, 1.0), vec2(3.0, 1.0));
    vec2 uv[3] = vec2[3](vec2(0.0, 2.0), vec2(0.0, 0.0), vec2(2.0, 0.0));
    gl_Position = vec4(pos[gl_VertexIndex], 0.0, 1.0);
    vUV = uv[gl_VertexIndex];
}
