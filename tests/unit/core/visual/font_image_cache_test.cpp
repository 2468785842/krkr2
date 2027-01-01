#include <catch2/catch_test_macros.hpp>

#include "FontImageCache.h"

#include <cstdint>
#include <memory>
#include <vector>

namespace {
    std::shared_ptr<const std::vector<unsigned char>>
    MakeImage(std::size_t n, unsigned char v) {
        return std::make_shared<const std::vector<unsigned char>>(n, v);
    }
} // namespace

TEST_CASE("font image cache enforces entry cap when entries are evictable",
          "[font][cache]") {
    tTVPFontImageCache cache(2, 1024);
    (void)cache.Admit("a", 1, MakeImage(10, 1));
    (void)cache.Admit("b", 1, MakeImage(10, 2));
    REQUIRE(cache.CachedEntryCount() == 2);
    // a/b 无外部引用（use_count==1）时可被淘汰以给 c 腾位。
    (void)cache.Admit("c", 1, MakeImage(10, 3));
    REQUIRE(cache.CachedEntryCount() == 2);
    REQUIRE(cache.CachedBytes() == 20);
    REQUIRE(cache.Find("c", 1) != nullptr);
    // unordered_map 遍历顺序未规定：只要求淘汰了 a/b 中可淘汰的一个。
    const bool aKept = cache.Find("a", 1) != nullptr;
    const bool bKept = cache.Find("b", 1) != nullptr;
    REQUIRE(aKept != bKept);
}

TEST_CASE("font image cache does not grow when all entries are held",
          "[font][cache]") {
    tTVPFontImageCache cache(2, 1024);
    auto a = cache.Admit("a", 1, MakeImage(10, 1));
    auto b = cache.Admit("b", 1, MakeImage(10, 2));
    REQUIRE(cache.CachedEntryCount() == 2);
    // 两个缓存项都被 Face 持有：第三个不能挤掉它们，也不能写入缓存。
    auto c = cache.Admit("c", 1, MakeImage(10, 3));
    REQUIRE(c != nullptr);
    REQUIRE(cache.CachedEntryCount() == 2);
    REQUIRE(cache.CachedBytes() == 20);
    REQUIRE(cache.Find("c", 1) == nullptr);
    REQUIRE(cache.Find("a", 1).get() == a.get());
    REQUIRE(cache.Find("b", 1).get() == b.get());
}

TEST_CASE("font image cache enforces byte budget", "[font][cache]") {
    tTVPFontImageCache cache(8, 20);
    auto a = cache.Admit("a", 1, MakeImage(12, 1));
    REQUIRE(cache.CachedBytes() == 12);
    // a 被持有，超预算时不能淘汰它；b 不进入缓存。
    auto b = cache.Admit("b", 1, MakeImage(12, 2));
    REQUIRE(b != nullptr);
    REQUIRE(cache.CachedEntryCount() == 1);
    REQUIRE(cache.CachedBytes() == 12);
    REQUIRE(cache.Find("b", 1) == nullptr);
    REQUIRE(cache.Find("a", 1).get() == a.get());

    // 单个超预算字体同样可返回但绝不入缓存。
    auto huge = cache.Admit("huge", 1, MakeImage(21, 3));
    REQUIRE(huge != nullptr);
    REQUIRE(cache.CachedEntryCount() == 1);
    REQUIRE(cache.CachedBytes() == 12);

    // 未被 Face 持有的项可因字节预算被淘汰，给新项腾空间。
    tTVPFontImageCache evictable(8, 20);
    (void)evictable.Admit("old", 1, MakeImage(12, 4));
    REQUIRE(evictable.CachedBytes() == 12);
    (void)evictable.Admit("new", 1, MakeImage(12, 5));
    REQUIRE(evictable.CachedEntryCount() == 1);
    REQUIRE(evictable.CachedBytes() == 12);
    REQUIRE(evictable.Find("old", 1) == nullptr);
    REQUIRE(evictable.Find("new", 1) != nullptr);
}

TEST_CASE("font image cache invalidates on mapping generation change",
          "[font][cache]") {
    tTVPFontImageCache cache(8, 1024);
    (void)cache.Admit("family:/font/a.ttf#1", 1, MakeImage(10, 1));
    REQUIRE(cache.Find("family:/font/a.ttf#1", 1) != nullptr);

    // 字体名映射变更（同名 addFont 等）→ 新代次，旧缓存不可见并清空。
    REQUIRE(cache.Find("family:/font/a.ttf#1", 2) == nullptr);
    REQUIRE(cache.CachedEntryCount() == 0);
    REQUIRE(cache.CachedBytes() == 0);

    (void)cache.Admit("family:/font/b.ttf#2", 2, MakeImage(20, 2));
    REQUIRE(cache.Find("family:/font/b.ttf#2", 2) != nullptr);
    REQUIRE(cache.CachedBytes() == 20);
}
