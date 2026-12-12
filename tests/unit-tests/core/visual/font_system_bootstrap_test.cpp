// t39 回归夹具：字体系统必须能在**没有 Window/Layer** 的情况下就绪。
//
// 缺陷：`tTJSNI_Font::Construct`（LayerIntf.cpp）在无参构造时取
// `TVPFontSystem->GetDefaultFont()`，而 `TVPFontSystem` 以前只在第一次
// `tTVPNativeBaseBitmap` 构造（= 创建 Window/Layer）时才由
// `TVPInializeFontRasterizers()` 创建。于是无窗脚本里 `new Font()`
// 对空指针取成员， Windows 上直接 0xC0000005（连 TJS 异常都来不及抛）。
//
// 修复：`TVPEnsureFontSystemInitialized()`（FontImpl.cpp）幂等地把字体系统拉起来，
// 并由启动期的 `TVPInitFontNames()` 末尾调用一次。本夹具钉住三条不变量：
//   1) 该入口在没有任何位图的情况下可用且非空；
//   2) 幂等（重复调用返回同一个 FontSystem）；
//   3) 它确实把全局 `TVPFontSystem` 填上（`tTJSNI_Font::Construct`
//   读的就是这个）。
//
// 注意：这里不依赖字形枚举（那要 app
// 路径与打包资源），所以只断言"系统对象就绪"， 不断言默认 face
// 名——真正的端到端对照由 out/ 里的探针（无窗 `new Font()` 前后 退出码）给出。

#include <catch2/catch_test_macros.hpp>

#include "FontImpl.h"
#include "FontSystem.h" // 提供 extern FontSystem *TVPFontSystem

TEST_CASE("font system initializes without any window or layer",
          "[font][Font][text]") {
    // 前置：本进程可能已经被别的用例拉起过字体系统（同一个进程里跑多个用例）。
    // 无论此前是否初始化，这个入口都必须返回非空且稳定。
    FontSystem *first = TVPEnsureFontSystemInitialized();
    REQUIRE(first != nullptr);
    CHECK(TVPFontSystem == first);

    // 幂等：再调两次不换对象、不泄漏第二个 FontSystem。
    FontSystem *second = TVPEnsureFontSystemInitialized();
    CHECK(second == first);
    CHECK(TVPEnsureFontSystemInitialized() == first);
}

TEST_CASE("font system default font is readable once the system exists",
          "[font][Font][text]") {
    FontSystem *system = TVPEnsureFontSystemInitialized();
    REQUIRE(system != nullptr);

    // tTJSNI_Font::Construct 无参分支做的就是这个取用；这里直接复现它，
    // 确保"取默认字体"本身在无窗环境里是安全的（以前这里是空指针解引用）。
    const tTVPFont &def = system->GetDefaultFont();
    // 高度/角度是 FontSystem 构造里写死的默认值；face
    // 允许为空（未枚举字体时）， 但不许是野指针——访问它本身就是回归断言。
    CHECK(def.Height <= 0);
    CHECK(def.Angle == 0);
    (void)def.Face.c_str();
}
