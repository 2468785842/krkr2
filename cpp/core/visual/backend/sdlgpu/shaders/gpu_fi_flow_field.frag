#version 450

// 块匹配运动场：每个目标像素对应源画面的一个 16x16 块，输出该块从上一帧
// 到下一帧的像素位移。搜索半径 12、步长 4（7x7 候选），用 5 点亮度差做
// 匹配；开销只与块数相关。
layout(location = 0) in vec2 vUV;
layout(location = 0) out vec4 oColor;

layout(set = 2, binding = 0) uniform sampler2D uPrev;
layout(set = 2, binding = 1) uniform sampler2D uNext;

layout(set = 3, binding = 0) uniform FlowFieldParams {
    vec4 params; // xy = frame size, z = block size, w = search radius
} p;

float lumaAt(sampler2D tex, vec2 pos, vec2 size) {
    const vec2 uv =
        (clamp(pos, vec2(0.0), size - vec2(1.0)) + 0.5) / size;
    return dot(texture(tex, uv).rgb, vec3(0.299, 0.587, 0.114));
}

void main() {
    const vec2 size = p.params.xy;
    const float block = p.params.z;
    const float radius = p.params.w;
    const vec2 center = (floor(gl_FragCoord.xy) + 0.5) * block;
    const vec2 offsets[5] =
        vec2[5](vec2(0.0), vec2(2.0, 0.0), vec2(-2.0, 0.0),
                vec2(0.0, 2.0), vec2(0.0, -2.0));
    float bestCost = 1.0e30;
    vec2 best = vec2(0.0);
    for(int dy = -3; dy <= 3; ++dy) {
        for(int dx = -3; dx <= 3; ++dx) {
            const vec2 delta = vec2(float(dx), float(dy)) * 4.0;
            if(abs(delta.x) > radius || abs(delta.y) > radius)
                continue;
            float cost = 0.0;
            for(int s = 0; s < 5; ++s) {
                const vec2 pos = center + offsets[s];
                cost += abs(lumaAt(uPrev, pos, size) -
                            lumaAt(uNext, pos + delta, size));
            }
            cost += 0.0001 * dot(delta, delta);
            if(cost < bestCost) {
                bestCost = cost;
                best = delta;
            }
        }
    }
    // RGBA8 存储：位移 [-12, 12] 映射到 [0.3125, 0.6875]，解码误差 <= 0.25px。
    oColor = vec4(best / 64.0 + 0.5, 0.0, 1.0);
}
