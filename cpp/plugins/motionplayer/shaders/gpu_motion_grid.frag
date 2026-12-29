#version 450

// 精确 SLA 的整图复制。源矩形与实际纹理同尺寸，越界抽头一律取零。
layout(location = 0) in vec3 vUVW;
layout(location = 0) out vec4 oColor;
layout(set = 2, binding = 0) uniform sampler2D uSrc;
layout(set = 3, binding = 0, std140) uniform GridParams {
    ivec4 params; // 源宽、高、双线性开关、保留
};

uvec4 fetchTexel(ivec2 at) {
    if (any(greaterThanEqual(uvec2(at), uvec2(params.xy))))
        return uvec4(0u);
    return uvec4(texelFetch(uSrc, at, 0) * 255.0 + 0.5);
}

ivec2 quantize(vec2 local) {
    // 与 gpu_warp.frag 的零逆矩阵网格一致。任一轴接近半格时，
    // 定点复核的两轴余数均为零，故两轴都按恰好半格取偶。
    if (any(lessThan(abs(fract(local) - 0.5), vec2(0.03))) &&
        all(lessThan(abs(local), vec2(1000000.0)))) {
        ivec2 lo = ivec2(floor(local));
        return lo + (lo & 1);
    }
    return ivec2(roundEven(local));
}

void main() {
    vec2 pos = vUVW.xy / vUVW.z;
    if (params.z == 0) {
        oColor = vec4(fetchTexel(quantize(pos))) / 255.0;
        return;
    }
    ivec2 fixedPos = quantize(pos * 32.0);
    ivec2 at = fixedPos >> 5;
    uvec2 f = uvec2(fixedPos & 31);
    uvec4 top = fetchTexel(at) * (32u - f.x) +
                fetchTexel(at + ivec2(1, 0)) * f.x;
    uvec4 bottom = fetchTexel(at + ivec2(0, 1)) * (32u - f.x) +
                   fetchTexel(at + ivec2(1, 1)) * f.x;
    uvec4 value = (top * (32u - f.y) + bottom * f.y + 512u) >> 10u;
    oColor = vec4(value) / 255.0;
}
