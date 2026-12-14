#version 450

// SDL_RenderTexture 以左上到右下为对角线。奇数宽高的最近邻呈现
// 在纹素边界处依赖插值方向，主画面与窗口抓帧使用同一对三角形。
layout(location = 0) out vec2 vUV;

void main() {
    const vec2 uv[6] = vec2[6](vec2(0, 0), vec2(1, 0), vec2(1, 1),
                               vec2(0, 0), vec2(1, 1), vec2(0, 1));
    vUV = uv[gl_VertexIndex];
    gl_Position = vec4(vUV * vec2(2, -2) + vec2(-1, 1), 0, 1);
}
