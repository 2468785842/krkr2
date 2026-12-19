#include "tjsCommHead.h"
#include "Determinism.h"
#include "Random.h"

namespace krkr::determinism {
    namespace {
        bool enabled = false;
        std::uint32_t seed = 0;
    } // namespace

    void Enable(std::uint32_t value) {
        enabled = true;
        seed = value;
        TVPResetRandomSeedPool(value);
    }

    bool Enabled() { return enabled; }

    std::uint32_t Seed() { return seed; }
} // namespace krkr::determinism
