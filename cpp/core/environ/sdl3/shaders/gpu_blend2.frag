#version 450

// 需要读取目标像素的混合：同时采样源与目标。
// 因为不能边采样边写入同一张纹理，调用方先把目标拷贝到临时纹理。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uDst;

// 0 = Screen, 1 = Multiply。SDL_GPU 没有 push constant，用片元 uniform 槽 0。
layout(set = 1, binding = 0) uniform Op { int op; } u;

void main() {
    vec4 s = texture(uSrc, vUV);
    vec4 d = texture(uDst, vUV);
    vec3 r;
    if(u.op == 1) {
        r = s.rgb * d.rgb;
    } else {
        // Screen：1 - (1-s)(1-d)
        r = vec3(1.0) - (vec3(1.0) - s.rgb) * (vec3(1.0) - d.rgb);
    }
    oColor = vec4(r, 1.0);
}
