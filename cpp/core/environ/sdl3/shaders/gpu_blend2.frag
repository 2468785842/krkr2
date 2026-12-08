#version 450

// 需要读取目标像素的混合：同时采样源与目标。
// 因为不能边采样边写入同一张纹理，调用方先把目标拷贝到临时纹理。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uDst;

// 0 Screen, 1 Multiply, 2 PsAdd, 3 PsMul, 4 PsScreen, 5 PsLighten,
// 6 PsDarken, 7 PsDiff, 8 PsDarken? 见下方分支。
layout(set = 1, binding = 0) uniform Op { int op; } u;

void main() {
    vec4 s = texture(uSrc, vUV);
    vec4 d = texture(uDst, vUV);
    vec3 r;

    // 2..7 是 Photoshop 风格：先算混合色，再由固定管线按源 alpha 合成。
    // 0..1 是直接的通道组合，输出 alpha 取 1 且不混合。
    switch(u.op) {
        case 1: r = s.rgb * d.rgb; break;                    // Multiply
        case 2: r = min(s.rgb + d.rgb, vec3(1.0)); break;    // PsAdd
        case 3: r = s.rgb * d.rgb; break;                    // PsMul
        case 4: r = 1.0 - (1.0 - s.rgb) * (1.0 - d.rgb); break; // PsScreen
        case 5: r = max(s.rgb, d.rgb); break;                // PsLighten
        case 6: r = min(s.rgb, d.rgb); break;                // PsDarken
        case 7: r = abs(s.rgb - d.rgb); break;               // PsDiff
        default: r = 1.0 - (1.0 - s.rgb) * (1.0 - d.rgb); break; // Screen
    }

    bool ps = u.op >= 2 && u.op <= 7;
    oColor = ps ? vec4(r, s.a) : vec4(r, 1.0);
}
