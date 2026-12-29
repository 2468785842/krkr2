#version 450

// 复合遮罩的目标只写 alpha，LOAD 保留原 RGB 和通过测试的像素。
layout(location = 0) out vec4 oColor;
layout(set = 2, binding = 0) uniform sampler2D uSrc;
layout(set = 3, binding = 0) uniform Origins {
    ivec4 rect; // 目标原点、源原点
};

void main() {
    ivec2 pos = ivec2(gl_FragCoord.xy) - rect.xy + rect.zw;
    if (texelFetch(uSrc, pos, 0).a >= 0.5)
        discard;
    oColor = vec4(0.0);
}
