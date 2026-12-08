#version 450

// 需要读取目标像素的混合：同时采样源与目标。
// 因为不能边采样边写入同一张纹理，调用方先把目标拷贝到临时纹理。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 0, binding = 0) uniform sampler2D uSrc;
layout(set = 0, binding = 1) uniform sampler2D uDst;

// 0 Screen, 1 Multiply,
// 2 PsAdd, 3 PsMul, 4 PsScreen, 5 PsLighten, 6 PsDarken, 7 PsDiff,
// 8 PsSoftLight, 9 PsColorDodge, 10 PsColorBurn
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
        // SoftLight 的软件实现是一张 256x256 查表，由 pow 生成：
        //   s>=128 时 pow(d, 128/s)，否则 pow(d, (1-s)/0.5)。
        case 8: {
            vec3 sd = d.rgb;
            vec3 ss = s.rgb;
            vec3 hi = pow(sd, 128.0 / max(ss * 255.0, vec3(1.0)));
            vec3 lo = pow(sd, (1.0 - ss) / 0.5);
            r = mix(lo, hi, step(vec3(128.0 / 255.0), ss));
            break;
        }
        // ColorDodge：d >= 255-s 时饱和到 1，否则 d/(1-s)。
        case 9: {
            vec3 denom = max(1.0 - s.rgb, vec3(1e-6));
            r = min(d.rgb / denom, vec3(1.0));
            r = mix(r, vec3(1.0), step(1.0 - s.rgb, d.rgb));
            break;
        }
        // ColorBurn：d <= 255-s 时归零，否则 1-(1-d)/s。
        case 10: {
            vec3 denom = max(s.rgb, vec3(1e-6));
            r = 1.0 - min((1.0 - d.rgb) / denom, vec3(1.0));
            r = mix(r, vec3(0.0), step(d.rgb, 1.0 - s.rgb));
            break;
        }
        default: r = 1.0 - (1.0 - s.rgb) * (1.0 - d.rgb); break; // Screen
    }

    bool ps = u.op >= 2 && u.op <= 10;
    oColor = ps ? vec4(r, s.a) : vec4(r, 1.0);
}
