#pragma once

#include "EmoteSurface.h"

#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

namespace motion::surface {

    // The physics anchor includes root rotation and position, but excludes
    // the display scale and slant. Restore the root before sampling corners.
    inline void sampleAnchor(std::vector<SurfaceEntry> &chain, float &x,
                             float &y) {
        auto &root = chain.front();
        const float zx = root.currZx, zy = root.currZy;
        const float sx = root.currSx, sy = root.currSy;
        root.currZx = root.currZy = 1.0f;
        root.currSx = root.currSy = 0.0f;
        evaluateSurfaceChain(chain, 0.5f, 0.5f, x, y);
        root.currZx = zx;
        root.currZy = zy;
        root.currSx = sx;
        root.currSy = sy;
    }

    // Freeze consecutive DFS paths in independent blocks. Only the first
    // sample of a block needs every ancestor copied. trim() also tracks pops
    // for cache hits, which otherwise leave a stale sibling on the path.
    class SurfaceSampleBatch {
    public:
        struct Sample {
            size_t node, prefix, begin, end;
            std::uint64_t signature;
            bool anchor, rectangle;
            float x = 0, y = 0;
            std::array<float, 8> corners{};
        };

        void reserve(size_t remaining) {
            const size_t count = std::min<size_t>(remaining, 1024);
            samples.reserve(count);
            entries.reserve(2 * count);
            costs.reserve((count + blockSize - 1) / blockSize);
        }

        void trim(size_t depth) { shared = std::min(shared, depth); }

        void add(size_t index, const std::vector<SurfaceEntry> &chain,
                 bool anchor, std::uint64_t signature, bool rectangle) {
            if(samples.size() % blockSize == 0) {
                shared = 0;
                costs.push_back(0);
            }
            const size_t begin = entries.size();
            entries.insert(entries.end(), chain.begin() + shared, chain.end());
            samples.push_back({ index, shared, begin, entries.size(), signature,
                                anchor, rectangle });
            shared = chain.size();
            costs.back() +=
                chain.size() * ((anchor ? 4u : 0u) + (rectangle ? 8u : 0u));
        }

        size_t blocks() const { return costs.size(); }
        size_t cost(size_t block) const { return costs[block]; }
        const std::vector<Sample> &results() const { return samples; }

        void evaluate(size_t block) {
            thread_local std::vector<SurfaceEntry> chain;
            const size_t first = block * blockSize;
            const size_t end = std::min(first + blockSize, samples.size());
            for(size_t i = first; i < end; ++i) {
                auto &sample = samples[i];
                chain.resize(sample.prefix);
                chain.insert(chain.end(), entries.begin() + sample.begin,
                             entries.begin() + sample.end);
                if(sample.anchor)
                    sampleAnchor(chain, sample.x, sample.y);
                if(sample.rectangle)
                    buildRectCorners(chain, sample.corners);
            }
        }

    private:
        static constexpr size_t blockSize = 16;
        size_t shared = 0;
        std::vector<SurfaceEntry> entries;
        std::vector<Sample> samples;
        std::vector<size_t> costs;
    };

} // namespace motion::surface
