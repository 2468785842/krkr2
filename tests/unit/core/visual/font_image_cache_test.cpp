#include <catch2/catch_test_macros.hpp>

#include "FontImageCache.h"

#include "TVPPlatform.h"

#include <chrono>
#include <cstdio>
#include <cstdint>
#include <filesystem>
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
    (void)cache.Admit("a", MakeImage(10, 1));
    (void)cache.Admit("b", MakeImage(10, 2));
    REQUIRE(cache.CachedEntryCount() == 2);
    // a/b 无外部引用（use_count==1）时可被淘汰以给 c 腾位。
    (void)cache.Admit("c", MakeImage(10, 3));
    REQUIRE(cache.CachedEntryCount() == 2);
    REQUIRE(cache.CachedBytes() == 20);
    REQUIRE(cache.Find("c") != nullptr);
    // unordered_map 遍历顺序未规定：只要求淘汰了 a/b 中可淘汰的一个。
    const bool aKept = cache.Find("a") != nullptr;
    const bool bKept = cache.Find("b") != nullptr;
    REQUIRE(aKept != bKept);
}

TEST_CASE("font image cache does not grow when all entries are held",
          "[font][cache]") {
    tTVPFontImageCache cache(2, 1024);
    auto a = cache.Admit("a", MakeImage(10, 1));
    auto b = cache.Admit("b", MakeImage(10, 2));
    REQUIRE(cache.CachedEntryCount() == 2);
    // 两个缓存项都被 Face 持有：第三个不能挤掉它们，也不能写入缓存。
    auto c = cache.Admit("c", MakeImage(10, 3));
    REQUIRE(c != nullptr);
    REQUIRE(cache.CachedEntryCount() == 2);
    REQUIRE(cache.CachedBytes() == 20);
    REQUIRE(cache.Find("c") == nullptr);
    REQUIRE(cache.Find("a").get() == a.get());
    REQUIRE(cache.Find("b").get() == b.get());
}

TEST_CASE("font image cache enforces byte budget", "[font][cache]") {
    tTVPFontImageCache cache(8, 20);
    auto a = cache.Admit("a", MakeImage(12, 1));
    REQUIRE(cache.CachedBytes() == 12);
    // a 被持有，超预算时不能淘汰它；b 不进入缓存。
    auto b = cache.Admit("b", MakeImage(12, 2));
    REQUIRE(b != nullptr);
    REQUIRE(cache.CachedEntryCount() == 1);
    REQUIRE(cache.CachedBytes() == 12);
    REQUIRE(cache.Find("b") == nullptr);
    REQUIRE(cache.Find("a").get() == a.get());

    // 单个超预算字体同样可返回但绝不入缓存。
    auto huge = cache.Admit("huge", MakeImage(21, 3));
    REQUIRE(huge != nullptr);
    REQUIRE(cache.CachedEntryCount() == 1);
    REQUIRE(cache.CachedBytes() == 12);

    // 未被 Face 持有的项可因字节预算被淘汰，给新项腾空间。
    tTVPFontImageCache evictable(8, 20);
    (void)evictable.Admit("old", MakeImage(12, 4));
    REQUIRE(evictable.CachedBytes() == 12);
    (void)evictable.Admit("new", MakeImage(12, 5));
    REQUIRE(evictable.CachedEntryCount() == 1);
    REQUIRE(evictable.CachedBytes() == 12);
    REQUIRE(evictable.Find("old") == nullptr);
    REQUIRE(evictable.Find("new") != nullptr);
}

TEST_CASE("font image cache key includes resolved identity and generation",
          "[font][cache]") {
    const std::string storageOld = MakeFontImageCacheKey("/fonts/a.ttf", "", 1);
    const std::string storageNew = MakeFontImageCacheKey("/fonts/a.ttf", "", 2);
    const std::string nativeSameGen =
        MakeFontImageCacheKey("/fonts/a.ttf", "/native/a.ttf", 1);
    const std::string otherPath = MakeFontImageCacheKey("/fonts/b.ttf", "", 1);
    REQUIRE(storageOld == MakeFontImageCacheKey("/fonts/a.ttf", "", 1));
    REQUIRE(storageOld != storageNew);
    REQUIRE(storageOld != nativeSameGen);
    REQUIRE(storageOld != otherPath);

    // 键已经包含资源身份与代次；旧代次条目不会命中新代次查询，也不影响新条目。
    tTVPFontImageCache cache(8, 1024);
    (void)cache.Admit(storageOld, MakeImage(10, 1));
    REQUIRE(cache.Find(storageOld) != nullptr);
    REQUIRE(cache.Find(storageNew) == nullptr);
    (void)cache.Admit(storageNew, MakeImage(20, 2));
    REQUIRE(cache.Find(storageNew) != nullptr);
    REQUIRE(cache.Find(storageOld) != nullptr);
    REQUIRE(cache.CachedEntryCount() == 2);
    REQUIRE(cache.CachedBytes() == 30);
}

TEST_CASE("font image cache defaults stay bounded and ignore null or duplicate",
          "[font][cache]") {
    REQUIRE(tTVPFontImageCache::DefaultMaxEntries == 8);
    REQUIRE(tTVPFontImageCache::DefaultMaxBytes == 64u * 1024u * 1024u);

    tTVPFontImageCache cache;
    REQUIRE(cache.Find("missing") == nullptr);
    REQUIRE(cache.Admit("null", nullptr) == nullptr);
    REQUIRE(cache.CachedEntryCount() == 0);
    REQUIRE(cache.CachedBytes() == 0);

    // 同键重复 Admit 保留已有图像，不重复计字节。
    auto first = MakeImage(10, 7);
    REQUIRE(cache.Admit("same", first).get() == first.get());
    auto second = MakeImage(30, 8);
    REQUIRE(cache.Admit("same", second).get() == first.get());
    REQUIRE(cache.CachedEntryCount() == 1);
    REQUIRE(cache.CachedBytes() == 10);
}

TEST_CASE("font image cache checks the open file version on every lookup",
          "[font][cache]") {
    namespace fs = std::filesystem;
    REQUIRE(MakeLocalFontImageCacheKey("probe.ttf", "", 1, -1).empty());

    // 在测试工作目录创建独占夹具，避免依赖系统字体或修改真实资源。
    const auto path =
        "font-image-" +
        std::to_string(
            std::chrono::steady_clock::now().time_since_epoch().count()) +
        ".tmp";
    auto *created = std::fopen(path.c_str(), "wbx");
    REQUIRE(created != nullptr);
    struct Cleanup {
        const std::string &path;
        ~Cleanup() { std::remove(path.c_str()); }
    } cleanup{ path };
    std::fclose(created);

    auto key = [&]() {
        std::unique_ptr<std::FILE, decltype(&std::fclose)> file(
            std::fopen(path.c_str(), "rb"), &std::fclose);
        REQUIRE(file != nullptr);
#if defined(TVP_PLATFORM_WINDOWS)
        int fd = _fileno(file.get());
#else
        int fd = fileno(file.get());
#endif
        return MakeLocalFontImageCacheKey(path, "", 1, fd);
    };
    fs::resize_file(path, 8);
    const auto first = key();
    REQUIRE_FALSE(first.empty());
    REQUIRE(key() == first);
    const auto modified = fs::last_write_time(path);
    fs::last_write_time(path, modified - std::chrono::seconds(10));
    REQUIRE(key() != first);
    fs::resize_file(path, 16);
    fs::last_write_time(path, modified);
    REQUIRE(key() != first);
}
