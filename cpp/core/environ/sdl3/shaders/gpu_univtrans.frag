#version 450

// 通用转场（UnivTransBlend 族）在 GPU 上复刻 TVPUnivTransBlend_c。
//
// 软件（cpp/core/visual/tvpgl.cpp:4612 起）逐像素：
//   opa = table[rule];                         // 0..255，由 phase/vague 纯整数算出
//   s1_ = s1 & 0xff00ff;                       // R、B（以及 alpha 位）
//   s1_ = (s1_ + (((s2 & 0xff00ff) - s1_) * opa >> 8)) & 0xff00ff;
//   s2g = s2 & 0xff00; s1g = s1 & 0xff00;      // G
//   out = s1_ | ((s1g + ((s2g - s1g) * opa >> 8)) & 0xff00);
// 也就是 RGB 按 opa 从 src1 插值到 src2、alpha 保持 src1。全部 uint32 运算，
// 减法与乘法的回绕语义必须与 C++ 无符号算术一致，因此这里一律用 uint。
//
// 表 TVPInitUnivTransBlendTable_c（tvpgl.cpp:4576）：
//   ph = phase - vague; phasemax = phase;
//   i <  ph          -> 255
//   i >= phasemax    -> 0
//   否则              -> clamp(255 - (i - ph) * 255 / vague, 0, 255)
// 是纯整数函数，直接在着色器里算；不引入浮点，因此与软件逐值相等。
//
// 只接管 vague >= 512 的这条路径。vague < 512 走 FuncSwitch 的阈值分支
// （tvpgl.cpp:4934 起约 207 行），由 C++ 侧按回退计数并交回软件。
layout(location = 0) out vec4 oColor;

// binding 顺序必须与 C++ 侧 SDL_BindGPUFragmentSamplers 的顺序一致：
// uSrc1(0)、uSrc2(1)、uRule(2)（spirv-cross 按 main 里的首次使用分配索引）。
layout(set = 2, binding = 0) uniform sampler2D uSrc1; // RGBA，src1
layout(set = 2, binding = 1) uniform sampler2D uSrc2; // RGBA，src2
layout(set = 2, binding = 2) uniform sampler2D uRule; // R8，规则掩码

// 槽 0：目标原点 (xy) 与 src1 原点 (zw)，单位像素。
layout(set = 3, binding = 1) uniform RectA { vec4 dstSrc1; } ra;
// 槽 1：src2 原点 (xy) 与规则掩码原点 (zw)。
layout(set = 3, binding = 0) uniform RectB { vec4 src2Rule; } rb;
// 槽 2：phase 与 vague（与软件 SetParameterInt 的 id 0/1 对应）。
layout(set = 3, binding = 2) uniform Params { ivec2 phaseVague; } u;

uint rawAt(sampler2D t, ivec2 p) {
    vec4 c = texelFetch(t, p, 0);
    uint r = uint(c.r * 255.0 + 0.5);
    uint g = uint(c.g * 255.0 + 0.5);
    uint b = uint(c.b * 255.0 + 0.5);
    uint a = uint(c.a * 255.0 + 0.5);
    return r | (g << 8) | (b << 16) | (a << 24);
}

// 与 TVPInitUnivTransBlendTable_c 逐值一致（整数除法，无浮点）。
int tableAt(int i, int phase, int vague) {
    int phasemax = phase;
    int ph = phase - vague;
    if(i < ph)
        return 255;
    if(i >= phasemax)
        return 0;
    if(vague <= 0) // 与软件一致：vague==0 时上面的两个分支已覆盖全部 i
        return 0;
    int tmp = 255 - ((i - ph) * 255 / vague);
    return tmp < 0 ? 0 : (tmp > 255 ? 255 : tmp);
}

void main() {
    ivec2 p = ivec2(gl_FragCoord.xy);
    ivec2 dstPos = ivec2(ra.dstSrc1.xy);
    ivec2 src1Pos = ivec2(ra.dstSrc1.zw) + (p - dstPos);
    ivec2 src2Pos = ivec2(rb.src2Rule.xy) + (p - dstPos);
    ivec2 rulePos = ivec2(rb.src2Rule.zw) + (p - dstPos);

    // 规则掩码是 R8；texelFetch 的 r 已是精确的 0..255。
    int rule = int(texelFetch(uRule, rulePos, 0).r * 255.0 + 0.5);
    int opa = tableAt(rule, u.phaseVague.x, u.phaseVague.y);

    uint s1 = rawAt(uSrc1, src1Pos);
    uint s2 = rawAt(uSrc2, src2Pos);
    uint opau = uint(opa);

    // R/B（含 alpha 位）：与软件的 uint32 回绕语义一致。
    uint a = s1 & 0xff00ffu;
    uint b = s2 & 0xff00ffu;
    a = (a + ((b - a) * opau >> 8)) & 0xff00ffu;
    // G 通道。
    uint ga = s1 & 0xff00u;
    uint gb = s2 & 0xff00u;
    uint g = (ga + ((gb - ga) * opau >> 8)) & 0xff00u;

    uint o = a | g;
    oColor = vec4(float((o >> 0) & 0xffu), float((o >> 8) & 0xffu),
                  float((o >> 16) & 0xffu), float((o >> 24) & 0xffu)) /
        255.0;
}