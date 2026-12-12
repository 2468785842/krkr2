// G5-B1b 夹具：字形身份号（B2 字形图集的键）与文字路径的裁剪/取源几何。
//
// 背景：.agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md 的
// 「字形缓存：键与淘汰」与「接缝点」两节。B2 的图集用
// `tTVPCharacterData::Identity` 当键（裸指针会因 LRU
// 淘汰后地址复用而误命中），用
// `BlackBoxX/Y`、`Pitch`、`FullColored`（以及模糊参数）做廉价二次校验；绘制侧
// 必须能把「字形在源纹理里的整块区域」平移进裁剪后的源矩形
// （`Page.left + srect.left`），漏这一步字形会缺角或串行。
//
// 本文件只测这两件事的**纯逻辑**（构造、身份号、几何换算），不建图集页、不动渲染路径。

#include <catch2/catch_test_macros.hpp>

#include <cstring>
#include <vector>

#include "CharacterData.h"

extern "C" {
// tvpgl.cpp 的 TVPGL_C_Init() 安装的软件函数指针；Blur/Bold 的像素搬运走它们。
// 引擎在 SysInitIntf.cpp:53 调用 TVPInitTVPGL()，单测进程自己来一次（同
// sdlgpu_test.cpp:1716-1732 的做法）。
extern void TVPInitTVPGL();
}

namespace {
    struct GLDispatchInit {
        GLDispatchInit() { TVPInitTVPGL(); }
    };
    GLDispatchInit gGLDispatchInit;

    // 8x6 的灰阶字形：pitch 由 tTVPCharacterData 自己按 8 字节对齐算（8x6 →
    // 8）。
    tTVPCharacterData *MakeGlyph(tjs_uint w = 8, tjs_uint h = 6) {
        std::vector<tjs_uint8> pixels(static_cast<size_t>(w) * h, 0x40);
        tGlyphMetrics metrics{ static_cast<tjs_int>(w),
                               static_cast<tjs_int>(h) };
        return new tTVPCharacterData(pixels.data(), static_cast<tjs_int>(w), 0,
                                     0, w, h, metrics, false);
    }

    // 身份号的"快照"：B2 命中时真正参与比较的字段。
    struct GlyphKey {
        tjs_uint64 Identity;
        tjs_uint BlackBoxX, BlackBoxY;
        tjs_int Pitch;
        bool FullColored;
        tjs_int BlurLevel, BlurWidth;
        bool Blured;
    };

    GlyphKey Snapshot(const tTVPCharacterData &glyph) {
        return GlyphKey{ glyph.Identity,  glyph.BlackBoxX,   glyph.BlackBoxY,
                         glyph.Pitch,     glyph.FullColored, glyph.BlurLevel,
                         glyph.BlurWidth, glyph.Blured };
    }

    // 把快照还原成一个探针对象：MatchesIdentity 只比字段，所以用它代表
    // "图集里缓存的那一条"（拷贝构造在 CharacterData.cpp 里仍抛 unimplemented，
    // 不能用拷贝来造）。
    tTVPCharacterData *MakeProbe(const GlyphKey &key) {
        tTVPCharacterData *probe = MakeGlyph();
        probe->Identity = key.Identity;
        probe->BlackBoxX = key.BlackBoxX;
        probe->BlackBoxY = key.BlackBoxY;
        probe->Pitch = key.Pitch;
        probe->FullColored = key.FullColored;
        probe->BlurLevel = key.BlurLevel;
        probe->BlurWidth = key.BlurWidth;
        probe->Blured = key.Blured;
        return probe;
    }
} // namespace

// ---------------------------------------------------------------------------
// 身份号：进程内单调、互不相同。
// ---------------------------------------------------------------------------
TEST_CASE("glyph identity is monotonic and unique", "[glyph][identity]") {
    constexpr int kCount = 64;
    std::vector<tTVPCharacterData *> glyphs;
    std::vector<tjs_uint64> ids;
    for(int i = 0; i < kCount; ++i) {
        glyphs.push_back(MakeGlyph());
        ids.push_back(glyphs.back()->Identity);
    }
    for(tTVPCharacterData *glyph : glyphs)
        delete glyph;

    // 非零起步：0 留给"没有身份"的哨兵值。
    for(tjs_uint64 id : ids)
        CHECK(id != 0);
    // 严格递增：单调计数器，没有回绕到旧值。
    for(size_t i = 1; i < ids.size(); ++i) {
        INFO("i=" << i);
        CHECK(ids[i] > ids[i - 1]);
    }

    // 内容相同的两个字形也是两个不同的键（键是"这个实例"，不是"这份内容"）。
    tTVPCharacterData *a = MakeGlyph();
    tTVPCharacterData *b = MakeGlyph();
    CHECK(a->Identity != b->Identity);
    CHECK(a->BlackBoxX == b->BlackBoxX);
    CHECK(a->MatchesIdentity(*b) == false); // 几何相同，但身份号不同
    delete a;
    delete b;

    // RenewIdentity() 也必须往前走。
    tTVPCharacterData *renewed = MakeGlyph();
    const tjs_uint64 before = renewed->Identity;
    renewed->RenewIdentity();
    CHECK(renewed->Identity > before);
    delete renewed;
}

// ---------------------------------------------------------------------------
// 派生物：Blur / Bold / Resample 改的是**同一个对象**，身份号必须换新。
//
// 这里同时钉住两件事：
//   * 这些方法自己不换号（它们在 CharacterData.cpp 里，不在 B1b 的改动范围），
//     所以调用方必须显式 RenewIdentity()——LayerBitmapImpl.cpp 的两个 Blur 站点
//     已经这么做了；
//   * 几何会变的派生物（Blur 带宽度、Bold、Resample4）即使漏了换号，
//     MatchesIdentity() 的廉价二次校验也能挡住；只改像素、不改几何的
//     Blur(level, 0) 挡不住——那种情况只能靠调用方换号。
// ---------------------------------------------------------------------------
TEST_CASE("glyph identity distinguishes Blur/Bold/Resample derivatives",
          "[glyph][identity]") {
    SECTION("Blur with a width changes the geometry") {
        tTVPCharacterData *glyph = MakeGlyph();
        const GlyphKey before = Snapshot(*glyph);
        glyph->Blur(8, 2); // blurlevel=8, blurwidth=2 → 外扩一圈
        CHECK(glyph->Identity == before.Identity); // 自身不换号
        CHECK(glyph->BlackBoxX > before.BlackBoxX);
        tTVPCharacterData *cached = MakeProbe(before);
        CHECK_FALSE(glyph->MatchesIdentity(*cached)); // 廉价校验挡住几何变化
        delete cached;
        delete glyph;
    }

    SECTION("Blur without a width keeps the geometry") {
        tTVPCharacterData *glyph = MakeGlyph();
        const GlyphKey before = Snapshot(*glyph);
        glyph->BlurLevel = 8;
        glyph->BlurWidth = 0; // 只重写像素、不改几何
        glyph->Blur();
        CHECK(glyph->Identity == before.Identity);
        CHECK(glyph->BlackBoxX == before.BlackBoxX);
        CHECK(glyph->Pitch == before.Pitch);
        // 只改像素的派生物骗得过廉价校验（字段一个没变）→ 必须靠调用方
        // RenewIdentity()。LayerBitmapImpl.cpp 的两个 Blur 站点已经这么做了；
        // FreeType 光栅器那条（不在 B1b 范围）是 B2 接入前要补的。
        glyph->BlurLevel = before.BlurLevel;
        tTVPCharacterData *cached = MakeProbe(before);
        CHECK(glyph->MatchesIdentity(*cached));
        glyph->RenewIdentity();
        CHECK_FALSE(glyph->MatchesIdentity(*cached));
        delete cached;
        delete glyph;
    }

    SECTION("Bold changes the width") {
        tTVPCharacterData *glyph = MakeGlyph();
        const GlyphKey before = Snapshot(*glyph);
        glyph->Bold(60);
        CHECK(glyph->Identity == before.Identity);
        CHECK(glyph->BlackBoxX > before.BlackBoxX);
        glyph->RenewIdentity();
        CHECK(glyph->Identity != before.Identity);
        delete glyph;
    }

    SECTION("Resample4 shrinks the geometry") {
        tTVPCharacterData *glyph = MakeGlyph(16, 8);
        const GlyphKey before = Snapshot(*glyph);
        glyph->Resample4();
        CHECK(glyph->Identity == before.Identity);
        CHECK(glyph->BlackBoxX < before.BlackBoxX);
        CHECK(glyph->BlackBoxY < before.BlackBoxY);
        glyph->RenewIdentity();
        CHECK(glyph->Identity != before.Identity);
        delete glyph;
    }
}

// ---------------------------------------------------------------------------
// 廉价二次校验：地址复用（ABA）后"身份号碰巧相同"也不能算命中。
// ---------------------------------------------------------------------------
TEST_CASE("glyph identity rejects stale entries that reuse the same id",
          "[glyph][identity]") {
    tTVPCharacterData *cached = MakeGlyph(8, 6);
    tTVPCharacterData *fresh = MakeGlyph(10, 6); // 几何不同

    // 模拟"裸指针/身份号碰撞"：把新对象的身份号强行改成旧条目的。
    fresh->Identity = cached->Identity;
    CHECK_FALSE(fresh->MatchesIdentity(*cached)); // BlackBoxX 不同 → 不算命中

    fresh->BlackBoxX = cached->BlackBoxX; // 几何补齐，但 Pitch 仍可能不同
    if(fresh->Pitch != cached->Pitch)
        CHECK_FALSE(fresh->MatchesIdentity(*cached));

    fresh->Pitch = cached->Pitch;
    fresh->FullColored = cached->FullColored;
    fresh->BlurLevel = cached->BlurLevel;
    fresh->BlurWidth = cached->BlurWidth;
    fresh->Blured = cached->Blured;
    CHECK(fresh->MatchesIdentity(*cached)); // 全部字段对齐后才算命中

    // 格式位不同也必须挡住（FullColored 走 RGBA 数据，与灰阶不是一种内容）。
    fresh->FullColored = !cached->FullColored;
    CHECK_FALSE(fresh->MatchesIdentity(*cached));

    delete cached;
    delete fresh;
}

// ---------------------------------------------------------------------------
// 裁剪几何：与 InternalDrawText 原来的内联实现逐行等价。 [glyph][geometry]
// ---------------------------------------------------------------------------
TEST_CASE("glyph draw geometry matches the legacy clip", "[glyph][geometry]") {
    constexpr tjs_int kW = 10, kH = 8;
    const tTVPRect glyph_rect(0, 0, kW, kH);

    SECTION("no clipping keeps the whole glyph") {
        tTVPGlyphDrawGeometry g;
        REQUIRE(TVPClipGlyphDrawGeometry(tTVPRect(0, 0, 100, 100), 20, 30, 1, 2,
                                         kW, kH, g));
        CHECK(g.Source.left == 0);
        CHECK(g.Source.top == 0);
        CHECK(g.Source.right == kW);
        CHECK(g.Source.bottom == kH);
        CHECK(g.Dest.left == 21); // x + OriginX
        CHECK(g.Dest.top == 32); // y + OriginY
        CHECK(g.Dest.right == 21 + kW);
        CHECK(g.Dest.bottom == 32 + kH);
    }

    SECTION("left clip shifts srect.left and clamps drect.left") {
        tTVPGlyphDrawGeometry g;
        REQUIRE(TVPClipGlyphDrawGeometry(tTVPRect(25, 0, 100, 100), 20, 30, 1,
                                         2, kW, kH, g));
        CHECK(g.Source.left == 4); // clip.left(25) - dest.left(21)
        CHECK(g.Dest.left == 25);
        CHECK(g.Dest.right == 31);
        CHECK(g.Source.right == kW);
    }

    SECTION("right clip shortens srect.right") {
        tTVPGlyphDrawGeometry g;
        REQUIRE(TVPClipGlyphDrawGeometry(tTVPRect(0, 0, 25, 100), 20, 30, 1, 2,
                                         kW, kH, g));
        CHECK(g.Source.right == 4); // kW - (dest.right(31) - clip.right(25))
        CHECK(g.Dest.right == 25);
        CHECK(g.Source.left == 0);
    }

    SECTION("top clip shifts srect.top and clamps drect.top") {
        tTVPGlyphDrawGeometry g;
        REQUIRE(TVPClipGlyphDrawGeometry(tTVPRect(0, 35, 100, 100), 20, 30, 1,
                                         2, kW, kH, g));
        CHECK(g.Source.top == 3); // clip.top(35) - dest.top(32)
        CHECK(g.Dest.top == 35);
        CHECK(g.Dest.bottom == 40);
    }

    SECTION("bottom clip shortens srect.bottom") {
        tTVPGlyphDrawGeometry g;
        REQUIRE(TVPClipGlyphDrawGeometry(tTVPRect(0, 0, 100, 37), 20, 30, 1, 2,
                                         kW, kH, g));
        CHECK(g.Source.bottom == 5); // kH - (dest.bottom(40) - clip.bottom(37))
        CHECK(g.Dest.bottom == 37);
    }

    SECTION("all four sides clipped at once") {
        tTVPGlyphDrawGeometry g;
        REQUIRE(TVPClipGlyphDrawGeometry(tTVPRect(23, 34, 28, 38), 20, 30, 1, 2,
                                         kW, kH, g));
        CHECK(g.Source.left == 2); // 23 - 21
        CHECK(g.Source.top == 2); // 34 - 32
        CHECK(g.Source.right == 7); // 10 - (31 - 28)
        CHECK(g.Source.bottom == 6); // 8 - (40 - 38)
        CHECK(g.Dest.left == 23);
        CHECK(g.Dest.top == 34);
        CHECK(g.Dest.right == 28);
        CHECK(g.Dest.bottom == 38);
    }

    SECTION("glyph fully outside on each axis is not drawable") {
        tTVPGlyphDrawGeometry g;
        // 右侧完全在裁剪外
        CHECK_FALSE(TVPClipGlyphDrawGeometry(tTVPRect(0, 0, 21, 100), 20, 30, 1,
                                             2, kW, kH, g));
        // 左侧完全在裁剪外
        CHECK_FALSE(TVPClipGlyphDrawGeometry(tTVPRect(31, 0, 100, 100), 20, 30,
                                             1, 2, kW, kH, g));
        // 下方完全在裁剪外
        CHECK_FALSE(TVPClipGlyphDrawGeometry(tTVPRect(0, 0, 100, 32), 20, 30, 1,
                                             2, kW, kH, g));
        // 上方完全在裁剪外
        CHECK_FALSE(TVPClipGlyphDrawGeometry(tTVPRect(0, 40, 100, 100), 20, 30,
                                             1, 2, kW, kH, g));
        // 零尺寸字形
        CHECK_FALSE(TVPClipGlyphDrawGeometry(tTVPRect(0, 0, 100, 100), 20, 30,
                                             0, 0, 0, 0, g));
    }

    SECTION("clipping never changes the copied size") {
        // 属性测试：任何被接受的结果里，"源子矩形尺寸 == 目标矩形尺寸"。
        for(tjs_int cx0 = -5; cx0 <= 35; cx0 += 5) {
            for(tjs_int cy0 = -5; cy0 <= 45; cy0 += 5) {
                for(tjs_int cw = 0; cw <= 40; cw += 10) {
                    tTVPGlyphDrawGeometry g;
                    const bool ok = TVPClipGlyphDrawGeometry(
                        tTVPRect(cx0, cy0, cx0 + cw, cy0 + cw), 20, 30, 1, 2,
                        kW, kH, g);
                    if(!ok)
                        continue;
                    INFO("clip=" << cx0 << "," << cy0 << "," << (cx0 + cw)
                                 << "," << (cy0 + cw));
                    CHECK(g.Source.right - g.Source.left ==
                          g.Dest.right - g.Dest.left);
                    CHECK(g.Source.bottom - g.Source.top ==
                          g.Dest.bottom - g.Dest.top);
                    // 源子矩形必须落在字形内。
                    CHECK(g.Source.left >= glyph_rect.left);
                    CHECK(g.Source.top >= glyph_rect.top);
                    CHECK(g.Source.right <= glyph_rect.right);
                    CHECK(g.Source.bottom <= glyph_rect.bottom);
                }
            }
        }
    }
}

// ---------------------------------------------------------------------------
// 取源平移：字形在源纹理里的矩形 + 裁剪后的子矩形 → 纹理坐标。
//
// 今天单纹理回退路径的 Page 原点恒为 (0,0)，所以这条换算等价于"直接用 srect"；
// B2 的图集页原点非零，`rect.left + srect.left` 就是最容易写错的一行。
// ---------------------------------------------------------------------------
TEST_CASE("glyph source rect translates by the page origin",
          "[glyph][source]") {
    SECTION("single-texture fallback keeps the rect untouched") {
        tTVPGlyphSourceRect source;
        source.Page = tTVPRect(0, 0, 10, 8);
        const tTVPRect clipped(3, 2, 9, 7);
        const tTVPRect translated = source.Translate(clipped);
        CHECK(translated.left == 3);
        CHECK(translated.top == 2);
        CHECK(translated.right == 9);
        CHECK(translated.bottom == 7);
    }

    SECTION("atlas page origin shifts both corners") {
        tTVPGlyphSourceRect source;
        source.Page = tTVPRect(40, 20, 50, 28); // 页内矩形
        const tTVPRect clipped(3, 2, 9, 7);
        const tTVPRect translated = source.Translate(clipped);
        CHECK(translated.left == 43); // Page.left + srect.left
        CHECK(translated.top == 22);
        CHECK(translated.right == 49);
        CHECK(translated.bottom == 27);
        // 尺寸不变：平移不能丢列/丢行。
        CHECK(translated.get_width() == clipped.get_width());
        CHECK(translated.get_height() == clipped.get_height());
        // 仍落在页内矩形里。
        CHECK(translated.left >= source.Page.left);
        CHECK(translated.top >= source.Page.top);
        CHECK(translated.right <= source.Page.right);
        CHECK(translated.bottom <= source.Page.bottom);
    }

    SECTION("clip geometry and page translation compose") {
        // 先按裁剪算出字形内子矩形，再平移到页坐标：等价于
        // "字形页原点 + (clip 偏移)"——两处都容易各自写错，这里一起钉住。
        tTVPGlyphDrawGeometry g;
        const tTVPRect clip(25, 34, 28, 38);
        REQUIRE(TVPClipGlyphDrawGeometry(clip, 20, 30, 1, 2, 10, 8, g));
        tTVPGlyphSourceRect source;
        source.Page = tTVPRect(100, 200, 110, 208);
        const tTVPRect translated = source.Translate(g.Source);
        CHECK(translated.left == 104); // 100 + (25 - 21)
        CHECK(translated.top == 202); // 200 + (34 - 32)
        CHECK(translated.right == 107); // 100 + (10 - (31 - 28))
        CHECK(translated.bottom == 206); // 200 + (8 - (40 - 38))
    }
}
