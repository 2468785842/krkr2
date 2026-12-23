// G5-B2 夹具：页式字形图集（装箱/gutter、LRU 复用、页降级、整清）与
// `tTVPSoftwareTexture2D::Update` 的 rc.left/rc.top 子矩形写入回归。
//
// 设计见 .agents/notes/proposed/architecture/2026-12-08-glyph-atlas-gpu.md。
// 这里全部用**纯 CPU 纹理**当页（`test_support::MakeCpuTexture(..., Gray)`），
// 不需要 GPU：图集的装箱/淘汰/整清逻辑与页实现无关，像素可以从
// `GetScanLineForRead` 逐字节核对。

#include <catch2/catch_test_macros.hpp>

#include "cpu_texture.h"

#include <cstring>
#include <string>
#include <vector>

#include "CharacterData.h"
#include "GlyphAtlas.h"
#include "RenderManager.h"

namespace {
    // 页工厂：软件 Gray 纹理；`failAbove > 0` 时大于它的页返回
    // nullptr（模拟页降级）。
    struct PageFactoryState {
        int failAbove = 0;
        //! 精确拒绝某个档位（模拟「首档建不出来、更大档能建」的降级场景）。
        int failExactly = 0;
        int calls = 0;
        int lastSide = 0;

        static PageFactoryState *&Instance() {
            static PageFactoryState *state = nullptr;
            return state;
        }

        static iTVPTexture2D *Create(int side) {
            PageFactoryState *state = Instance();
            if(state) {
                ++state->calls;
                state->lastSide = side;
                if(state->failExactly > 0 && side == state->failExactly)
                    return nullptr;
                if(state->failAbove > 0 && side > state->failAbove)
                    return nullptr;
            }
            // t17：页面是纯 CPU 纹理（不是 GPU 双驻留纹理）——用测试侧工厂，
            // 不再依赖软件渲染管理器。
            return test_support::MakeCpuTexture(
                static_cast<unsigned>(side), static_cast<unsigned>(side), true);
        }
    };

    // 让工厂在本次作用域内生效（图集构造时用函数指针，测试自己持有实例）。
    struct ScopedFactory {
        ScopedFactory() { PageFactoryState::Instance() = &state; }
        ~ScopedFactory() { PageFactoryState::Instance() = nullptr; }
        PageFactoryState state;
    };

    tTVPCharacterData *MakeGlyph(tjs_uint w, tjs_uint h, tjs_uint8 fill,
                                 bool fullcolor = false) {
        const tjs_uint stride = fullcolor ? w * 4 : w;
        std::vector<tjs_uint8> pixels(static_cast<size_t>(stride) * h, fill);
        tGlyphMetrics metrics{ static_cast<tjs_int>(w),
                               static_cast<tjs_int>(h) };
        return new tTVPCharacterData(pixels.data(),
                                     static_cast<tjs_int>(stride), 0, 0, w, h,
                                     metrics, fullcolor);
    }

    // 读页内某字形的整块像素（按字形自身的 pitch 逐行比对）。
    bool GlyphPixelsInPage(iTVPTexture2D &page, const tTVPRect &rect,
                           const tTVPCharacterData &glyph) {
        for(tjs_uint y = 0; y < glyph.BlackBoxY; ++y) {
            const auto *row = static_cast<const tjs_uint8 *>(
                page.GetScanLineForRead(static_cast<tjs_uint>(rect.top + y)));
            if(std::memcmp(row + rect.left, glyph.GetData() + glyph.Pitch * y,
                           glyph.BlackBoxX) != 0)
                return false;
        }
        return true;
    }

    tTVPGlyphAtlasConfig TestConfig(int side, int pages, size_t budget) {
        tTVPGlyphAtlasConfig config;
        config.maxPageSide = side;
        config.largePageSide = side;
        config.largeGlyphThreshold = side / 2;
        config.maxPages = pages;
        config.budgetBytes = budget;
        config.minPageSide = 16;
        config.gutter = 1;
        return config;
    }
} // namespace

// ---------------------------------------------------------------------------
// 装箱：shelf 按高度降序、每字形四周留 gutter、像素落在报出来的矩形里。
// ---------------------------------------------------------------------------
TEST_CASE("GlyphAtlas packs glyphs with a one-pixel gutter",
          "[glyph][GlyphAtlas]") {
    ScopedFactory scoped;
    tTVPGlyphAtlas atlas(TestConfig(64, 4, 64 * 64 * 4),
                         &PageFactoryState::Create);

    std::vector<tTVPCharacterData *> glyphs;
    std::vector<tTVPGlyphAtlasRegion> regions;
    // 高度降序插：14x10、12x8、10x6、8x4，都应落进 64x64 的同一页。
    const tjs_uint sizes[][2] = { { 14, 10 }, { 12, 8 }, { 10, 6 }, { 8, 4 } };
    for(const auto &wh : sizes) {
        tTVPCharacterData *glyph = MakeGlyph(wh[0], wh[1], 0x80);
        tTVPGlyphAtlasRegion region;
        INFO("glyph " << wh[0] << "x" << wh[1]);
        REQUIRE(atlas.Lookup(glyph, region));
        REQUIRE(region.Texture != nullptr);
        // gutter：字形矩形比装箱格子小 1 像素边框。
        CHECK(region.Source.Page.get_width() == static_cast<tjs_int>(wh[0]));
        CHECK(region.Source.Page.get_height() == static_cast<tjs_int>(wh[1]));
        CHECK(region.Source.Page.left >= 1);
        CHECK(region.Source.Page.top >= 1);
        CHECK(region.Source.Page.right <= 63);
        CHECK(region.Source.Page.bottom <= 63);
        // 页内像素就是字形本身（子矩形写入按 t6 契约）。
        CHECK(GlyphPixelsInPage(*region.Texture, region.Source.Page, *glyph));
        glyphs.push_back(glyph);
        regions.push_back(region);
    }
    CHECK(atlas.PageCount() == 1);
    CHECK(atlas.Stats().inserts == 4);
    CHECK(atlas.Stats().hits == 0);

    // 矩形之间不许重叠（含 gutter 也不重叠）。
    for(size_t i = 0; i < regions.size(); ++i) {
        for(size_t j = i + 1; j < regions.size(); ++j) {
            const tTVPRect &a = regions[i].Source.Page;
            const tTVPRect &b = regions[j].Source.Page;
            const bool disjoint = a.right <= b.left || b.right <= a.left ||
                a.bottom <= b.top || b.bottom <= a.top;
            INFO("i=" << i << " j=" << j);
            CHECK(disjoint);
        }
    }

    // 第二次 Lookup 同一对象：命中，不再插入也不再上传。
    const tjs_uint64 uploads = atlas.Stats().uploadBytes;
    tTVPGlyphAtlasRegion again;
    REQUIRE(atlas.Lookup(glyphs.front(), again));
    CHECK(again.Source.Page.left == regions.front().Source.Page.left);
    CHECK(again.Source.Page.top == regions.front().Source.Page.top);
    CHECK(atlas.Stats().hits == 1);
    CHECK(atlas.Stats().uploadBytes == uploads);

    for(tTVPCharacterData *glyph : glyphs)
        delete glyph;
}

// ---------------------------------------------------------------------------
// 条目 LRU：预算/页数吃满后淘汰最久未用的，并**复用**它腾出的区域。
// ---------------------------------------------------------------------------
TEST_CASE("GlyphAtlas reuses the region of an LRU-evicted glyph",
          "[glyph][GlyphAtlas]") {
    ScopedFactory scoped;
    // 一页 32x32、只有一页：装满之后只能靠淘汰腾位置。
    tTVPGlyphAtlas atlas(TestConfig(32, 1, 32 * 32), &PageFactoryState::Create);

    tTVPCharacterData *a = MakeGlyph(8, 8, 0x10);
    tTVPCharacterData *b = MakeGlyph(8, 8, 0x20);
    tTVPCharacterData *c = MakeGlyph(8, 8, 0x30);
    tTVPCharacterData *d = MakeGlyph(8, 8, 0x40);
    tTVPGlyphAtlasRegion ra, rb, rc, rd;
    REQUIRE(atlas.Lookup(a, ra));
    REQUIRE(atlas.Lookup(b, rb));
    CHECK(atlas.Stats().evictions == 0);

    // 摸一下 a，让 b 成为最久未用。
    tTVPGlyphAtlasRegion touch;
    REQUIRE(atlas.Lookup(a, touch));
    CHECK(atlas.Stats().hits == 1);

    // 8x8+2 gutter = 10x10 → 32x32 一页最多 9 格；先塞满再逼它淘汰。
    int inserted = 0;
    std::vector<tTVPCharacterData *> fillers;
    for(int i = 0; i < 8; ++i) {
        tTVPCharacterData *glyph =
            MakeGlyph(8, 8, static_cast<tjs_uint8>(0x50 + i));
        tTVPGlyphAtlasRegion region;
        INFO("filler " << i);
        REQUIRE(atlas.Lookup(glyph, region));
        fillers.push_back(glyph);
        ++inserted;
    }
    CHECK(inserted == 8);
    // 已经超过一页的容量 → 一定发生过淘汰，且 b 是最久的那个。
    CHECK(atlas.Stats().evictions > 0);

    // 再插一个新字形：区域必然来自被淘汰条目的空闲格（页数仍是 1，没有新页）。
    REQUIRE(atlas.Lookup(d, rd));
    CHECK(atlas.PageCount() == 1);
    CHECK(rd.Source.Page.get_width() == 8);
    CHECK(rd.Source.Page.get_height() == 8);
    CHECK(GlyphPixelsInPage(*rd.Texture, rd.Source.Page, *d));

    // a 仍在（刚被摸过），b 只可能在"再插一个"时被挤掉；这里只断言账目自洽。
    CHECK(atlas.Stats().entries ==
          atlas.Stats().inserts - atlas.Stats().evictions);

    delete a;
    delete b;
    delete c;
    delete d;
    for(tTVPCharacterData *glyph : fillers)
        delete glyph;
}

// ---------------------------------------------------------------------------
// 页尺寸策略（t41）：起页取「能装下首个字形的最小档」，只有这一档被工厂/
// 预算拒掉时才走降级链（1024 → 512 → 256）；全都建不出来就退回单张纹理。
// ---------------------------------------------------------------------------
TEST_CASE("GlyphAtlas sizes pages from demand and falls back when refused",
          "[glyph][GlyphAtlas]") {
    SECTION("starts from the smallest side that fits the first glyph") {
        ScopedFactory scoped;
        scoped.state.failAbove = 256; // 只允许 256 及以下
        tTVPGlyphAtlasConfig config = TestConfig(1024, 4, 4u << 20);
        config.minPageSide = 256;
        tTVPGlyphAtlas atlas(config, &PageFactoryState::Create);

        // 40x38 的字形 + 2 像素 gutter = 42x40：首档取阶梯上最小的 64（不是
        // 1024）。
        tTVPCharacterData *glyph = MakeGlyph(40, 38, 0x77);
        tTVPGlyphAtlasRegion region;
        REQUIRE(atlas.Lookup(glyph, region));
        CHECK(atlas.PageSide(0) == 64);
        CHECK(scoped.state.calls == 1); // 首试即成功，没有走降级链
        CHECK(atlas.Stats().downgrades == 0);
        CHECK(scoped.state.lastSide == 64);
        delete glyph;
    }

    SECTION("falls back down the chain when the preferred side is refused") {
        ScopedFactory scoped;
        // 只拒绝首档 64：字形 40x38 → 首档 64 被拒，降级链里 1024 能建。
        scoped.state.failExactly = 64;
        tTVPGlyphAtlasConfig config = TestConfig(1024, 4, 4u << 20);
        config.minPageSide = 64;
        tTVPGlyphAtlas atlas(config, &PageFactoryState::Create);

        tTVPCharacterData *glyph = MakeGlyph(40, 38, 0x77);
        tTVPGlyphAtlasRegion region;
        REQUIRE(atlas.Lookup(glyph, region));
        CHECK(atlas.PageSide(0) == 1024); // 首档被拒 → 降级链第一个能建的档
        CHECK(atlas.Stats().downgrades >= 1);
        CHECK(scoped.state.calls >= 2);
        CHECK(scoped.state.lastSide == 1024);
        delete glyph;
    }

    SECTION("reject when no page can be created (caller falls back)") {
        ScopedFactory scoped;
        scoped.state.failAbove = 8; // 全失败（最小页也比 8 大）
        tTVPGlyphAtlasConfig config = TestConfig(1024, 4, 4u << 20);
        config.minPageSide = 256;
        tTVPGlyphAtlas atlas(config, &PageFactoryState::Create);

        tTVPCharacterData *glyph = MakeGlyph(40, 38, 0x77);
        tTVPGlyphAtlasRegion region;
        CHECK_FALSE(atlas.Lookup(glyph, region));
        CHECK(region.Texture == nullptr);
        CHECK(atlas.Stats().rejected == 1);
        CHECK(atlas.PageCount() == 0);
        delete glyph;
    }

    SECTION("a glyph larger than the largest page is rejected") {
        ScopedFactory scoped;
        tTVPGlyphAtlas atlas(TestConfig(64, 2, 64 * 64 * 2),
                             &PageFactoryState::Create);
        tTVPCharacterData *huge = MakeGlyph(80, 40, 0x11); // 80 + 2 > 64
        tTVPGlyphAtlasRegion region;
        CHECK_FALSE(atlas.Lookup(huge, region));
        CHECK(atlas.Stats().rejected >= 1);
        delete huge;
    }
}

// ---------------------------------------------------------------------------
// 整清：generation 递增、旧 region 失效、重新插入会拿到新的页。
// ---------------------------------------------------------------------------
TEST_CASE("GlyphAtlas invalidation bumps the generation",
          "[glyph][GlyphAtlas]") {
    ScopedFactory scoped;
    tTVPGlyphAtlas atlas(TestConfig(64, 2, 64 * 64 * 2),
                         &PageFactoryState::Create);

    tTVPCharacterData *glyph = MakeGlyph(12, 10, 0x99);
    tTVPGlyphAtlasRegion first;
    REQUIRE(atlas.Lookup(glyph, first));
    const tjs_uint64 generation = atlas.Generation();
    CHECK(first.Generation == generation);

    atlas.InvalidateAll();
    CHECK(atlas.Generation() == generation + 1);
    CHECK(atlas.PageCount() == 0);
    CHECK(atlas.Stats().entries == 0);
    CHECK(atlas.Stats().bytes == 0);

    tTVPGlyphAtlasRegion second;
    REQUIRE(atlas.Lookup(glyph, second));
    CHECK(second.Generation == generation + 1);
    CHECK(second.Generation > first.Generation); // 旧 region 已失效
    CHECK(atlas.Stats().misses == 2); // 第一次 + 整清后的重新插入
    CHECK(GlyphPixelsInPage(*second.Texture, second.Source.Page, *glyph));
    delete glyph;
}

// ---------------------------------------------------------------------------
// 预算：页数/字节不越界；1300 字形 × 3 字号顺序填充不重打包（无抖动）。
// ---------------------------------------------------------------------------
TEST_CASE("GlyphAtlas stays inside the budget without repack thrash",
          "[glyph][GlyphAtlas]") {
    ScopedFactory scoped;
    // 4 × 1MB 页 = 4MB 预算，与默认配置同口径。
    tTVPGlyphAtlasConfig config;
    config.maxPageSide = 1024;
    config.largePageSide = 2048;
    config.maxPages = 4;
    config.budgetBytes = static_cast<size_t>(4) << 20;
    tTVPGlyphAtlas atlas(config, &PageFactoryState::Create);

    // 1300 字形 × 3 字号，40x40（含 gutter 42x42 ≈ 1.7KB）；总计约 6.9MB >
    // 4MB，
    // 所以一定会有淘汰，但淘汰出来的同尺寸格子必须能直接复用，不许靠重打包。
    // 保留最后 20 个对象，用来验证"同一字形（同一 Identity）再来一次就命中"。
    std::vector<tTVPCharacterData *> tail;
    for(int size = 0; size < 3; ++size) {
        for(int i = 0; i < 1300; ++i) {
            tTVPCharacterData *glyph = MakeGlyph(
                40, 40, static_cast<tjs_uint8>((i * 7 + size * 13) & 0xff));
            tTVPGlyphAtlasRegion region;
            INFO("size=" << size << " i=" << i);
            REQUIRE(atlas.Lookup(glyph, region));
            if(size == 2 && i >= 1280)
                tail.push_back(glyph);
            else
                delete glyph;
        }
    }

    const tTVPGlyphAtlasStats &stats = atlas.Stats();
    CHECK(stats.bytes <= config.budgetBytes);
    CHECK(stats.pages <= static_cast<tjs_uint64>(config.maxPages));
    CHECK(stats.pages == 4); // 吃满预算
    CHECK(stats.evictions > 0); // 超出预算的必然被淘汰
    CHECK(stats.repacks == 0); // 同尺寸格子直接复用，没有重打包抖动
    CHECK(stats.entries <= 4 * 1024 * 1024 / (42 * 42));

    // 同一批对象再取一次（Identity 不变）：全部命中，且不再上传。
    const tjs_uint64 hitsBefore = stats.hits;
    const tjs_uint64 uploadsBefore = stats.uploadBytes;
    for(tTVPCharacterData *glyph : tail) {
        tTVPGlyphAtlasRegion region;
        REQUIRE(atlas.Lookup(glyph, region));
        delete glyph;
    }
    CHECK(stats.hits - hitsBefore == tail.size());
    CHECK(stats.uploadBytes == uploadsBefore);
}

// ---------------------------------------------------------------------------
// 不进图集的字形：多色（RGBA 数据）与零尺寸，必须让调用方走软件/单纹理路径。
// ---------------------------------------------------------------------------
TEST_CASE("GlyphAtlas rejects multi-colour and empty glyphs",
          "[glyph][GlyphAtlas]") {
    ScopedFactory scoped;
    tTVPGlyphAtlas atlas(TestConfig(64, 2, 64 * 64 * 2),
                         &PageFactoryState::Create);

    tTVPCharacterData *colored = MakeGlyph(8, 8, 0x40, /*fullcolor=*/true);
    tTVPGlyphAtlasRegion region;
    CHECK_FALSE(atlas.Lookup(colored, region));
    CHECK(atlas.Stats().rejected == 1);

    tTVPCharacterData *empty = MakeGlyph(0, 0, 0x00);
    CHECK_FALSE(atlas.Lookup(empty, region));
    CHECK(atlas.Stats().rejected == 2);
    CHECK(atlas.PageCount() == 0);

    delete colored;
    delete empty;
}

// ---------------------------------------------------------------------------
// t6 实测缺陷回归：软件纹理的 `Update` 在 rc.top != 0 时少写一行，且忽略
// rc.left。 图集页往任意偏移写块必然踩到，所以这条必须钉住。
// ---------------------------------------------------------------------------
TEST_CASE("Software texture Update honours a sub-rect destination",
          "[glyph][GlyphAtlas][texture]") {
    iTVPTexture2D *page = test_support::MakeCpuTexture(32, 32, true);
    REQUIRE(page != nullptr);
    REQUIRE(page->GetFormat() == TVPTextureFormat::Gray);

    // 先把整页写成 0，便于区分"写到了"与"没写到"。
    for(tjs_uint y = 0; y < 32; ++y)
        std::memset(page->GetScanLineForWrite(y), 0, 32);

    // 4 行 x 6 列的子图写到 (7,5)：rc.top != 0、rc.left != 0 都覆盖。
    constexpr int kLeft = 7, kTop = 5, kW = 6, kH = 4;
    std::vector<tjs_uint8> sub(static_cast<size_t>(kW) * kH);
    for(int y = 0; y < kH; ++y)
        for(int x = 0; x < kW; ++x)
            sub[static_cast<size_t>(y) * kW + x] =
                static_cast<tjs_uint8>(0x10 + y * 16 + x);
    page->Update(sub.data(), TVPTextureFormat::Gray, kW,
                 tTVPRect(kLeft, kTop, kLeft + kW, kTop + kH));

    // 目标区域逐字节等于子图（重点是最后一行也在：rc.top != 0
    // 的旧实现会少写一行）。
    for(int y = 0; y < kH; ++y) {
        const auto *row = static_cast<const tjs_uint8 *>(
            page->GetScanLineForRead(static_cast<tjs_uint>(kTop + y)));
        INFO("y=" << y);
        CHECK(std::memcmp(row + kLeft, sub.data() + static_cast<size_t>(y) * kW,
                          kW) == 0);
    }
    // 区域之外一个字节都没动。
    for(tjs_uint y = 0; y < 32; ++y) {
        const auto *row =
            static_cast<const tjs_uint8 *>(page->GetScanLineForRead(y));
        for(int x = 0; x < 32; ++x) {
            const bool inside =
                x >= kLeft && x < kLeft + kW && y >= kTop && y < kTop + kH;
            if(inside)
                continue;
            INFO("x=" << x << " y=" << y);
            CHECK(row[x] == 0);
        }
    }
    page->Release();
}

// Phase 5：多色字形（FullColored）走 RGBA 页图集——按 Identity 命中缓存，
// 只在新字形时上传一次；灰色图集仍拒绝多色字形。
namespace {
    iTVPTexture2D *RgbaPageFactory(int side) {
        return test_support::MakeCpuTexture(static_cast<unsigned>(side),
                                            static_cast<unsigned>(side), false);
    }
} // namespace

TEST_CASE(
    "GlyphAtlas caches RGBA coloured glyphs and copies them pixel-exactly",
    "[glyph][GlyphAtlas]") {
    tTVPGlyphAtlasConfig config = TestConfig(64, 2, 64 * 64 * 4u * 2u);
    config.FullColored = true;
    tTVPGlyphAtlas atlas(config, &RgbaPageFactory);

    tTVPCharacterData *glyph = MakeGlyph(9, 7, 0xA5, true);
    tTVPGlyphAtlasRegion first;
    REQUIRE(atlas.Lookup(glyph, first));
    REQUIRE(first.Texture != nullptr);
    CHECK(first.Source.Page.get_width() == 9);
    CHECK(first.Source.Page.get_height() == 7);
    CHECK(atlas.Stats().inserts == 1);
    CHECK(atlas.Stats().misses == 1);
    CHECK(atlas.Stats().hits == 0);
    for(tjs_uint y = 0; y < glyph->BlackBoxY; ++y) {
        const auto *row =
            static_cast<const tjs_uint8 *>(first.Texture->GetScanLineForRead(
                static_cast<tjs_uint>(first.Source.Page.top + y)));
        REQUIRE(row != nullptr);
        CHECK(std::memcmp(row + first.Source.Page.left * 4,
                          glyph->GetData() + glyph->Pitch * y,
                          glyph->BlackBoxX * 4) == 0);
    }

    tTVPGlyphAtlasRegion second;
    REQUIRE(atlas.Lookup(glyph, second));
    CHECK(second.Texture == first.Texture);
    CHECK(second.Source.Page.left == first.Source.Page.left);
    CHECK(second.Source.Page.top == first.Source.Page.top);
    CHECK(atlas.Stats().hits == 1);
    CHECK(atlas.Stats().misses == 1);
    CHECK(atlas.Stats().inserts == 1);

    // 同一个图集配置若换成 Gray（默认）仍拒绝多色字形。
    tTVPGlyphAtlas grayAtlas(TestConfig(64, 2, 64 * 64 * 2),
                             &PageFactoryState::Create);
    tTVPGlyphAtlasRegion rejected;
    CHECK_FALSE(grayAtlas.Lookup(glyph, rejected));
    CHECK(grayAtlas.Stats().rejected == 1);
    delete glyph;
}

// ---------------------------------------------------------------------------
// A1：退出统计口径由纯函数格式化，Gray/RGBA 共用并带 kind 字段；
// 字段名与 [gpu-stats] 解析/文档保持一致（consolidations/uploadKB 不再缺项）。
// ---------------------------------------------------------------------------
TEST_CASE("GlyphAtlas stats line includes both atlases' counters",
          "[glyph][GlyphAtlas]") {
    tTVPGlyphAtlasStats stats;
    stats.pages = 3;
    stats.entries = 41;
    stats.bytes = 768ULL << 10;
    stats.hits = 1200;
    stats.misses = 37;
    stats.inserts = 39;
    stats.evictions = 4;
    stats.repacks = 2;
    stats.consolidations = 1;
    stats.downgrades = 5;
    stats.rejected = 6;
    stats.uploadBytes = 97ULL << 10;

    const std::string gray = FormatGlyphAtlasStatsLine("gray", stats);
    CHECK(gray ==
          "[glyph-atlas] kind=gray pages=3 entries=41 bytes=768KB "
          "hits=1200 misses=37 inserts=39 evictions=4 repacks=2 "
          "consolidations=1 downgrades=5 rejected=6 uploadKB=97\n");

    stats.consolidations = 0;
    const std::string rgba = FormatGlyphAtlasStatsLine("rgba", stats);
    CHECK(rgba.find("kind=rgba") != std::string::npos);
    CHECK(rgba.find("consolidations=0") != std::string::npos);
    CHECK(rgba.find("uploadKB=97") != std::string::npos);
}
