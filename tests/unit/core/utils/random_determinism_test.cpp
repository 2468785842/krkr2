#include <array>
#include <cstddef>
#include <cstdint>

#include <catch2/catch_test_macros.hpp>

#include "tjsCommHead.h"
#include "Determinism.h"
#include "Random.h"

TEST_CASE("deterministic mode ignores environment noise from before enable",
          "[core][determinism]") {
    unsigned char noise[64];
    for(std::size_t i = 0; i < sizeof(noise); ++i) {
        noise[i] = static_cast<unsigned char>(i * 37 + 5);
    }
    // Host/CLI startup can push environment noise before the deterministic
    // seed is parsed. Enable must replace that pool, not freeze its contents.
    TVPPushEnvironNoise(noise, static_cast<int>(sizeof(noise)));
    krkr::determinism::Enable(7);
    std::array<unsigned char, 16> first{}, second{}, repeat{};
    TVPGetRandomBits128(first.data());
    TVPGetRandomBits128(second.data());
    CHECK(first == second);

    TVPPushEnvironNoise(noise, static_cast<int>(sizeof(noise)));
    TVPGetRandomBits128(repeat.data());
    CHECK(first == repeat);

    krkr::determinism::Enable(7);
    TVPGetRandomBits128(repeat.data());
    CHECK(first == repeat);

    krkr::determinism::Enable(8);
    TVPGetRandomBits128(repeat.data());
    CHECK(first != repeat);

    krkr::determinism::Enable(0);
    std::array<unsigned char, 16> zeroSeed{};
    TVPGetRandomBits128(zeroSeed.data());
    CHECK(zeroSeed != first);
}
