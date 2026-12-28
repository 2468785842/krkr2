#include <catch2/catch_test_macros.hpp>

#include "WindowUpdateRegion.h"
#include <bitset>
#include <random>

namespace {
    constexpr int side = 32;
    using Pixels = std::bitset<side * side>;

    // 每个像素应只合成一次。只比覆盖集合会漏掉矩形相交造成的重复混合。
    Pixels coverage(const tTVPComplexRect &region) {
        const tTVPRect bounds(-side / 2, -side / 2, side / 2, side / 2);
        Pixels pixels;
        size_t area = 0;
        auto it = region.GetIterator();
        while(it.Step()) {
            REQUIRE(it->included_in(bounds));
            area += it->get_width() * it->get_height();
            for(int y = it->top; y < it->bottom; ++y)
                for(int x = it->left; x < it->right; ++x)
                    pixels.set((y - bounds.top) * side + (x - bounds.left));
        }
        REQUIRE(pixels.count() == area);
        return pixels;
    }

    void checkCompaction(tTVPComplexRect &region) {
        const auto before = coverage(region);
        const auto count = region.GetCount();
        krkr::visual::CompactWindowUpdateRegion(region);
        REQUIRE(region.GetCount() <= count);
        const auto after = coverage(region);
        REQUIRE((before ^ after).none());
    }

    // 先铺水平条，再让内部更新跨过多条边界，模拟同一帧多个图层的更新。
    void fillStripes(tTVPComplexRect &region) {
        for(int y = -12; y < 12; y += 2)
            region.Or(tTVPRect(-14, y, 14, y + 2));
        region.Or(tTVPRect(-8, -9, 1, 7));
        region.Or(tTVPRect(-2, -6, 10, 11));
    }
} // namespace

TEST_CASE("Window update region keeps empty and single updates intact") {
    tTVPComplexRect region;
    checkCompaction(region);
    region.Or(tTVPRect(-5, -2, -4, -1));
    checkCompaction(region);
}

TEST_CASE("Window update region restores a fragmented rectangle") {
    tTVPComplexRect region;
    fillStripes(region);
    REQUIRE(region.GetCount() > 1);
    checkCompaction(region);
    REQUIRE(region.GetCount() == 1);
    REQUIRE(region.GetBound() == tTVPRect(-14, -12, 14, 12));
}

TEST_CASE("Window update region preserves holes and disconnected pixels") {
    tTVPComplexRect region;
    fillStripes(region);
    region.Sub(tTVPRect(-4, -7, 3, 6));
    region.Sub(tTVPRect(7, 2, 14, 3));
    region.Or(tTVPRect(0, 0, 1, 1));
    checkCompaction(region);
}

TEST_CASE("Window update region preserves random pixel coverage") {
    std::mt19937 rng(20261228);
    for(int trial = 0; trial < 100; ++trial) {
        CAPTURE(trial);
        tTVPComplexRect region;
        for(int i = 0; i < 40; ++i) {
            const int x = static_cast<int>(rng() % 24) - 16;
            const int y = static_cast<int>(rng() % 24) - 16;
            const int width = 1 + rng() % 9;
            const int height = 1 + rng() % 9;
            const tTVPRect rect(x, y, x + width, y + height);
            if(i % 5 == 4)
                region.Sub(rect);
            else
                region.Or(rect);
        }
        checkCompaction(region);
    }
}

TEST_CASE("Window update region limits dense composition after compaction") {
    using krkr::visual::IsDenseWindowUpdate;
    tTVPComplexRect region;
    const tTVPRect window(0, 0, 80, 12);
    // 交替高度 4、2 的相邻竖条，偶数条正好覆盖包围盒的 75%。
    for(int x = 0; x < 65; ++x) {
        region.Or(tTVPRect(x + 3, x % 2 ? 4 : 2, x + 4, 6));
        krkr::visual::CompactWindowUpdateRegion(region);
        if(x == 4 || x == 64)
            CHECK_FALSE(IsDenseWindowUpdate(region, window));
        if(x == 5 || x == 63) {
            CHECK(IsDenseWindowUpdate(region, window));
            CHECK_FALSE(IsDenseWindowUpdate(region, tTVPRect(0, 0, 8, 12)));
            CHECK_FALSE(IsDenseWindowUpdate(region, tTVPRect(1, 0, 80, 12)));
        }
        if(x == 5) {
            tTVPComplexRect sparse(region);
            sparse.Sub(tTVPRect(3, 2, 4, 3));
            CHECK_FALSE(IsDenseWindowUpdate(sparse, window));
        }
    }
}
