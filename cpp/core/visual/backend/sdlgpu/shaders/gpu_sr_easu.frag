#version 450

// FSR 1.0 EASU (Edge Adaptive Spatial Upsampling), adapted from
// AMD FidelityFX FSR v1.20210629 (MIT, Copyright (c) 2021 Advanced Micro
// Devices, Inc.). 12 taps are sampled explicitly instead of using gather4 so
// the shader stays portable across the Vulkan and Metal SDL_GPU backends.
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uSrc;

layout(set = 3, binding = 0) uniform EasuParams {
    vec4 size; // xy = input size, zw = output size
} p;

vec3 easuLoad(sampler2D tex, vec2 pos, vec2 size) {
    const vec2 clamped = clamp(pos, vec2(0.0), size - vec2(1.0));
    return texture(tex, (clamped + 0.5) / size).rgb;
}

float easuLuma(vec3 c) { return dot(c, vec3(0.5, 1.0, 0.5)); }

vec3 easuTap(inout vec3 aC, inout float aW, vec2 off, vec2 dir, vec2 len,
             float lob, float clp, vec3 c) {
    const vec2 v = vec2(off.x * dir.x + off.y * dir.y,
                        off.x * (-dir.y) + off.y * dir.x) * len;
    float d2 = min(v.x * v.x + v.y * v.y, clp);
    float wB = 0.4 * d2 - 1.0;
    float wA = lob * d2 - 1.0;
    wB *= wB;
    wA *= wA;
    wB = 1.5625 * wB - 0.5625;
    const float w = wB * wA;
    aC += c * w;
    aW += w;
    return aC;
}

void easuSet(inout vec2 dir, inout float len, vec2 pp, int corner, float lA,
             float lB, float lC, float lD, float lE) {
    float w = 0.0;
    if(corner == 0)
        w = (1.0 - pp.x) * (1.0 - pp.y);
    else if(corner == 1)
        w = pp.x * (1.0 - pp.y);
    else if(corner == 2)
        w = (1.0 - pp.x) * pp.y;
    else
        w = pp.x * pp.y;
    const float dc = lD - lC;
    const float cb = lC - lB;
    float lenX = 1.0 / max(max(abs(dc), abs(cb)), 1e-9);
    const float dirX = lD - lB;
    dir.x += dirX * w;
    lenX = clamp(abs(dirX) * lenX, 0.0, 1.0);
    lenX *= lenX;
    len += lenX * w;
    const float ec = lE - lC;
    const float ca = lC - lA;
    float lenY = 1.0 / max(max(abs(ec), abs(ca)), 1e-9);
    const float dirY = lE - lA;
    dir.y += dirY * w;
    lenY = clamp(abs(dirY) * lenY, 0.0, 1.0);
    lenY *= lenY;
    len += lenY * w;
}

void main() {
    const vec2 srcSize = p.size.xy;
    const vec2 dstSize = p.size.zw;
    // Output pixel center -> input texel-index coordinate (texel centers at
    // integer positions in the FSR formulation).
    const vec2 pp0 = gl_FragCoord.xy * (srcSize / dstSize) - 0.5;
    const vec2 fp = floor(pp0);
    const vec2 pp = pp0 - fp;

    const vec3 b = easuLoad(uSrc, fp + vec2(0.0, -1.0), srcSize);
    const vec3 c = easuLoad(uSrc, fp + vec2(1.0, -1.0), srcSize);
    const vec3 e = easuLoad(uSrc, fp + vec2(-1.0, 0.0), srcSize);
    const vec3 f = easuLoad(uSrc, fp + vec2(0.0, 0.0), srcSize);
    const vec3 g = easuLoad(uSrc, fp + vec2(1.0, 0.0), srcSize);
    const vec3 h = easuLoad(uSrc, fp + vec2(2.0, 0.0), srcSize);
    const vec3 i = easuLoad(uSrc, fp + vec2(-1.0, 1.0), srcSize);
    const vec3 j = easuLoad(uSrc, fp + vec2(0.0, 1.0), srcSize);
    const vec3 k = easuLoad(uSrc, fp + vec2(1.0, 1.0), srcSize);
    const vec3 l = easuLoad(uSrc, fp + vec2(2.0, 1.0), srcSize);
    const vec3 n = easuLoad(uSrc, fp + vec2(0.0, 2.0), srcSize);
    const vec3 o = easuLoad(uSrc, fp + vec2(1.0, 2.0), srcSize);

    const float bL = easuLuma(b);
    const float cL = easuLuma(c);
    const float eL = easuLuma(e);
    const float fL = easuLuma(f);
    const float gL = easuLuma(g);
    const float hL = easuLuma(h);
    const float iL = easuLuma(i);
    const float jL = easuLuma(j);
    const float kL = easuLuma(k);
    const float lL = easuLuma(l);
    const float nL = easuLuma(n);
    const float oL = easuLuma(o);

    vec2 dir = vec2(0.0);
    float len = 0.0;
    easuSet(dir, len, pp, 0, bL, eL, fL, gL, jL);
    easuSet(dir, len, pp, 1, cL, fL, gL, hL, kL);
    easuSet(dir, len, pp, 2, fL, iL, jL, kL, nL);
    easuSet(dir, len, pp, 3, gL, jL, kL, lL, oL);

    const vec2 dir2 = dir * dir;
    float dirR = dir2.x + dir2.y;
    const bool zero = dirR < (1.0 / 32768.0);
    dirR = zero ? 1.0 : 1.0 / sqrt(dirR);
    dir = zero ? vec2(1.0, 0.0) : dir * dirR;
    len *= 0.5;
    len *= len;
    const float stretch = (dir.x * dir.x + dir.y * dir.y) /
        max(max(abs(dir.x), abs(dir.y)), 1e-9);
    const vec2 len2 = vec2(1.0 + (stretch - 1.0) * len, 1.0 - 0.5 * len);
    const float lob = 0.5 + (0.25 - 0.04 - 0.5) * len;
    const float clp = 1.0 / lob;

    const vec3 min4 = min(min(f, g), min(j, k));
    const vec3 max4 = max(max(f, g), max(j, k));

    vec3 aC = vec3(0.0);
    float aW = 0.0;
    easuTap(aC, aW, vec2(0.0, -1.0) - pp, dir, len2, lob, clp, b);
    easuTap(aC, aW, vec2(1.0, -1.0) - pp, dir, len2, lob, clp, c);
    easuTap(aC, aW, vec2(-1.0, 1.0) - pp, dir, len2, lob, clp, i);
    easuTap(aC, aW, vec2(0.0, 1.0) - pp, dir, len2, lob, clp, j);
    easuTap(aC, aW, vec2(0.0, 0.0) - pp, dir, len2, lob, clp, f);
    easuTap(aC, aW, vec2(-1.0, 0.0) - pp, dir, len2, lob, clp, e);
    easuTap(aC, aW, vec2(1.0, 1.0) - pp, dir, len2, lob, clp, k);
    easuTap(aC, aW, vec2(2.0, 1.0) - pp, dir, len2, lob, clp, l);
    easuTap(aC, aW, vec2(2.0, 0.0) - pp, dir, len2, lob, clp, h);
    easuTap(aC, aW, vec2(1.0, 0.0) - pp, dir, len2, lob, clp, g);
    easuTap(aC, aW, vec2(1.0, 2.0) - pp, dir, len2, lob, clp, o);
    easuTap(aC, aW, vec2(0.0, 2.0) - pp, dir, len2, lob, clp, n);

    const vec3 result =
        clamp(aC / max(aW, 1e-9), vec3(0.0), vec3(1.0));
    const vec3 dering = min(max4, max(min4, result));
    oColor = vec4(dering, 1.0);
}
