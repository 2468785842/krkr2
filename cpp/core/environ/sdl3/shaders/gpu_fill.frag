#version 450

// 纯色填充：颜色由片元 uniform 槽 0 传入（SDL_GPU 用 push uniform，没有
// uniform buffer 绑定）。
layout(location = 0) out vec4 oColor;

layout(set = 1, binding = 0) uniform Fill { vec4 color; } u;

void main() {
    oColor = u.color;
}
