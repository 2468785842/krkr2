#pragma once

// t16：测试侧创建**纯 CPU 纹理**（不是 HybridTexture）的统一入口。
//
// 用途：删除软件渲染管理器后，那些"需要一个非双驻留纹理当源/目标"的用例
// 不能再用 `manager->CreateTexture2D` 的软件实现。这里把 CpuTexture2D
// （header-only，t10）包一层，且**只在一个 translation unit** 里包含它，
// 避免 inline 类在多 TU 下的重复符号问题。

class iTVPTexture2D;

namespace test_support {
    // gray=false → RGBA，gray=true → Gray。
    iTVPTexture2D *MakeCpuTexture(unsigned int w, unsigned int h, bool gray);
    // 静态像素引用（不拷贝，调用方保证缓冲存活）。
    iTVPTexture2D *MakeCpuTextureStatic(const void *pixels, int pitch,
                                        unsigned int w, unsigned int h,
                                        bool gray);
} // namespace test_support
