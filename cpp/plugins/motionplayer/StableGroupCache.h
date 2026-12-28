#pragma once

#include <algorithm>
#include <cstdint>
#include <list>
#include <memory>
#include <vector>

namespace motion::detail {
    // Independent transparent composites only. No destination pixels are
    // included in the snapshot. Limit both tiny entries and RGBA storage.
    template <class Dependency, class Image>
    class StableGroupCache {
        struct Entry {
            int width, height;
            std::vector<Dependency> inputs;
            std::shared_ptr<Image> image;
            size_t bytes;
        };
        std::list<Entry> entries, candidates;
        size_t bytes = 0;
        size_t limit;
        int device = -1;
        std::uint64_t revision = 0;

    public:
        explicit StableGroupCache(size_t maxBytes = 8u << 20) :
            limit(maxBytes) {}
        void reset() {
            entries.clear();
            candidates.clear();
            bytes = 0;
        }
        void begin(int generation, std::uint64_t resource) {
            if(generation != device || resource != revision) {
                reset();
                device = generation;
                revision = resource;
            }
        }
        size_t sizeBytes() const { return bytes; }
        bool fits(int width, int height) const {
            return width > 0 && height > 0 &&
                static_cast<std::uint64_t>(width) * height <= limit / 4;
        }
        // The common case in animated masks is a new revision every frame.
        // Remember only its key until it recurs, avoiding texture detachment
        // and eviction of useful composites for one-shot inputs.
        bool admit(int width, int height,
                   const std::vector<Dependency> &inputs) {
            if(inputs.empty() || !fits(width, height))
                return false;
            for(auto it = candidates.begin(); it != candidates.end(); ++it) {
                if(it->width == width && it->height == height &&
                   it->inputs == inputs) {
                    candidates.erase(it);
                    return true;
                }
            }
            if(candidates.size() >= 16)
                candidates.pop_back();
            candidates.push_front({ width, height, inputs, {}, 0 });
            return false;
        }
        std::shared_ptr<Image> find(int width, int height,
                                    const std::vector<Dependency> &inputs) {
            for(auto it = entries.begin(); it != entries.end(); ++it) {
                if(it->width == width && it->height == height &&
                   it->inputs == inputs) {
                    entries.splice(entries.begin(), entries, it);
                    return entries.front().image;
                }
            }
            return {};
        }
        unsigned insert(int width, int height,
                        const std::vector<Dependency> &inputs,
                        std::shared_ptr<Image> image) {
            if(!image || inputs.empty() || !fits(width, height) ||
               find(width, height, inputs))
                return 0;
            const auto cost = static_cast<size_t>(width) * height * 4;
            unsigned evicted = 0;
            while(entries.size() >= 16 || bytes > limit - cost) {
                bytes -= entries.back().bytes;
                entries.pop_back();
                ++evicted;
            }
            entries.push_front(
                { width, height, inputs, std::move(image), cost });
            bytes += cost;
            return evicted;
        }
    };
} // namespace motion::detail
