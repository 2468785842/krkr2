#pragma once

#include "RuntimeSupport.h"

namespace motion::detail {
    // Only local values can be evaluated before the script advances this
    // character. A new tick, parent pose or resource is resolved at use.
    struct CharacterSamples {
        struct Local {
            int parent = 0;
            bool valid = false;
            bool interpolated = false;
            double begin = 0, end = 0;
            MotionNode::DeltaState delta;
        };
        std::vector<Local> values;
        const void *layers = nullptr;
        std::uint64_t prepared = 0;
        std::uint64_t seen = 0;

        static void beginFrame();
        static void remember(const std::shared_ptr<PlayerRuntime> &root,
                             const std::shared_ptr<PlayerRuntime> &player);
    };
} // namespace motion::detail
