#include "PreloadBudget.h"
#include <catch2/catch_test_macros.hpp>
#include <limits>

using namespace krkr::preload;

TEST_CASE("image preload limits clamp and reserve cache space") {
    REQUIRE(Limit(0, 10) == 0);
    REQUIRE(Limit(100, 0) == 100);
    REQUIRE(Limit(100, 101) == 100);
    REQUIRE(Limit(100, 55) == 55);
    REQUIRE(Limit(100, -40) == 60);
    REQUIRE(Limit(100, -100) == 0);
    REQUIRE(Limit(100, std::numeric_limits<std::int64_t>::min()) == 0);
}

TEST_CASE("image preload expiration includes queue time") {
    Batch batch(100, 10);
    REQUIRE_FALSE(batch.Expired(batch.start + std::chrono::milliseconds(9)));
    REQUIRE(batch.Expired(batch.start + std::chrono::milliseconds(10)));
    Batch unlimited(100, 0);
    REQUIRE_FALSE(unlimited.Expired(unlimited.start + std::chrono::hours(1)));
}

TEST_CASE("image preload counts pending results across batches") {
    std::atomic<Bytes> pending{ 0 };
    auto first = std::make_shared<Batch>(64, 0);
    Reservation other(pending);
    other.batch = std::make_shared<Batch>(128, 0);
    {
        Reservation image(pending);
        image.batch = first;
        REQUIRE(image.Reserve(4, 4, 128));
        REQUIRE(pending.load() == 64);
        REQUIRE_FALSE(other.Reserve(5, 4, 128));
        REQUIRE_FALSE(other.Reserve(1, 1, 32));
        REQUIRE(other.batch->remaining == 128);
    }
    REQUIRE(pending.load() == 0);
    Reservation later(pending);
    later.batch = first;
    REQUIRE_FALSE(later.Reserve(1, 1, 128));
    REQUIRE(other.Reserve(5, 4, 128));
}

TEST_CASE("image preload rejects invalid and oversized pixel buffers before "
          "allocation") {
    std::atomic<Bytes> pending{ 0 };
    Reservation image(pending);
    image.batch = std::make_shared<Batch>(63, 0);
    REQUIRE_FALSE(image.Reserve(0, 1, 128));
    REQUIRE_FALSE(image.Reserve(4, 4, 128));
    REQUIRE_FALSE(image.Reserve(UINT32_MAX, UINT32_MAX, 128));
    REQUIRE(pending.load() == 0);
    REQUIRE(image.Reserve(3, 5, 128));
}
