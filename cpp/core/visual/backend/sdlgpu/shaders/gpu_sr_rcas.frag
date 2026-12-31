#version 450

// FSR 1.0 RCAS (Robust Contrast Adaptive Sharpening), adapted from
// AMD FidelityFX FSR v1.20210629 (MIT, Copyright (c) 2021 Advanced Micro
// Devices, Inc.).
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;

layout(set = 3, binding = 0) uniform RcasParams {
    vec4 params; // x = sharpness factor (exp2(-stops))
} p;

vec4 rcasLoad(sampler2D tex, vec2 pos, vec2 size) {
    const vec2 clamped = clamp(pos, vec2(0.0), size - vec2(1.0));
    return texture(tex, (clamped + 0.5) / size);
}

void main() {
    const vec2 size = vec2(textureSize(uSrc, 0));
    const vec2 ip = floor(gl_FragCoord.xy);
    const vec3 b = rcasLoad(uSrc, ip + vec2(0.0, -1.0), size).rgb;
    const vec3 d = rcasLoad(uSrc, ip + vec2(-1.0, 0.0), size).rgb;
    const vec4 center = rcasLoad(uSrc, ip, size);
    const vec3 e = center.rgb;
    const vec3 f = rcasLoad(uSrc, ip + vec2(1.0, 0.0), size).rgb;
    const vec3 h = rcasLoad(uSrc, ip + vec2(0.0, 1.0), size).rgb;

    const vec3 lumaW = vec3(0.5, 1.0, 0.5);
    const float bL = dot(b, lumaW);
    const float dL = dot(d, lumaW);
    const float eL = dot(e, lumaW);
    const float fL = dot(f, lumaW);
    const float hL = dot(h, lumaW);
    float nz = 0.25 * bL + 0.25 * dL + 0.25 * fL + 0.25 * hL - eL;
    nz = clamp(abs(nz) / max(max(max(bL, dL), max(eL, max(fL, hL))) -
                                 min(min(bL, dL), min(eL, min(fL, hL))),
                             1e-6), 0.0, 1.0);
    nz = -0.5 * nz + 1.0;

    const vec3 mn4 = min(min(b, d), min(f, h));
    const vec3 mx4 = max(max(b, d), max(f, h));
    const vec3 hitMin = min(mn4, e) / max(4.0 * mx4, vec3(1e-6));
    const vec3 hitMax =
        (vec3(1.0) - max(mx4, e)) / min(4.0 * mn4 - 4.0, vec3(-1e-6));
    const vec3 lobe3 = max(-hitMin, hitMax);
    const float lobe = max(-0.1875, min(max(max(lobe3.r, lobe3.g), lobe3.b),
                                        0.0)) * p.params.x * nz;
    const float rcpL = 1.0 / (4.0 * lobe + 1.0);
    const vec3 result =
        (lobe * (b + d + f + h) + e) * rcpL;
    oColor = vec4(clamp(result, vec3(0.0), vec3(1.0)), center.a);
}
