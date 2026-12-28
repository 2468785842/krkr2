#pragma once

#include "RuntimeSupport.h"
#include "imageops/ImageOps.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <memory>
#include <system_error>
#include <vector>

namespace motion::detail {

    // One cache per root preparation. The previous traversal tells us which
    // Players to look at without a second walk through TJS particle arrays.
    // Only the numeric snapshot below is visible to the worker threads.
    struct CharacterProjectionCache {
        using Matrix = std::array<double, 6>;
        using Box = std::array<float, 4>;

        struct Projection {
            Matrix transform{};
            std::vector<float> input;
            std::shared_ptr<std::vector<float>> output;
            Box bounds{};

            bool matches(const Matrix &matrix,
                         const std::vector<float> &points) const {
                return input.size() == points.size() && output &&
                    output->size() == points.size() &&
                    std::memcmp(transform.data(), matrix.data(),
                                matrix.size() * sizeof(double)) == 0 &&
                    std::memcmp(input.data(), points.data(),
                                points.size() * sizeof(float)) == 0;
            }

            void freeze(const Matrix &matrix,
                        const std::vector<float> &points) {
                // A retained draw can still own the preceding projection.
                if(!output || !output.unique())
                    output = std::make_shared<std::vector<float>>();
                output->resize(points.size());
                input = points;
                transform = matrix;
            }

            void compute() noexcept {
                const auto &m = transform;
                for(size_t i = 0; i + 1 < input.size(); i += 2) {
                    const double x = input[i], y = input[i + 1];
                    const float px =
                        static_cast<float>(m[0] * x + m[2] * y + m[4]);
                    const float py =
                        static_cast<float>(m[1] * x + m[3] * y + m[5]);
                    (*output)[i] = px;
                    (*output)[i + 1] = py;
                    if(i == 0) {
                        bounds = { px, py, px, py };
                    } else {
                        bounds[0] = std::min(bounds[0], px);
                        bounds[1] = std::min(bounds[1], py);
                        bounds[2] = std::max(bounds[2], px);
                        bounds[3] = std::max(bounds[3], py);
                    }
                }
            }
        };

        struct Slot {
            size_t index = 0;
            Projection projection;
            bool computed = false;
        };
        struct Character {
            std::weak_ptr<PlayerRuntime> owner;
            std::vector<Slot> slots;
            size_t used = 0;
        };
        std::vector<Character> characters;
        size_t lastCharacter = 0;
        size_t previousVertices = 0;

        // Children inherit the root matrix during prepare. Snapshot only the
        // changed meshes of independent Players, then join before any script,
        // source lookup or GPU work. The first frame uses the serial path.
        void begin(const Matrix &matrix, bool parallel) {
            for(auto &character : characters)
                character.used = 0;
            const auto capacity = previousVertices;
            previousVertices = 0;
            if(!parallel || characters.size() < 2 || capacity < 4096 ||
               krkr::imageops::GetThreadCount() < 2)
                return;
            struct Batch {
                Character *character;
                std::shared_ptr<PlayerRuntime> owner;
                std::vector<size_t> dirty;
            };
            std::vector<Batch> batches;
            size_t vertices = 0, largest = 0;
            for(auto &character : characters) {
                Batch batch{ &character, character.owner.lock(), {} };
                if(!batch.owner || !batch.owner->activeMotion)
                    continue;
                const auto &nodes = batch.owner->nodes;
                size_t count = 0;
                for(size_t i = 0; i < character.slots.size(); ++i) {
                    const auto &slot = character.slots[i];
                    if(slot.index >= nodes.size())
                        continue;
                    const auto &node = nodes[slot.index];
                    const auto &points = node.meshControlPoints;
                    if(!node.accumulated.active || !node.hasSource ||
                       points.empty() || points.size() % 2 ||
                       slot.projection.matches(matrix, points))
                        continue;
                    count += points.size() / 2;
                    batch.dirty.push_back(i);
                }
                if(count) {
                    vertices += count;
                    largest = std::max(largest, count);
                    batches.push_back(std::move(batch));
                }
            }
            // Avoid dispatching a large main mesh alongside a tiny accessory.
            if(batches.size() < 2 || vertices < 4096 ||
               vertices - largest < 512)
                return;

            std::vector<std::vector<Projection>> jobs(batches.size());
            for(size_t i = 0; i < batches.size(); ++i) {
                auto &batch = batches[i];
                jobs[i].reserve(batch.dirty.size());
                for(const auto index : batch.dirty) {
                    auto &slot = batch.character->slots[index];
                    auto &job =
                        jobs[i].emplace_back(std::move(slot.projection));
                    job.freeze(
                        matrix,
                        batch.owner->nodes[slot.index].meshControlPoints);
                }
            }
            try {
                krkr::imageops::ForRanges(static_cast<int>(jobs.size()), 4,
                                          [&jobs](int first, int last) {
                                              for(int i = first; i < last; ++i)
                                                  for(auto &job : jobs[i])
                                                      job.compute();
                                          });
            } catch(const std::system_error &) {
                // The thread pool joins submitted work before rethrowing.
                // If no workers can be created, append recomputes on demand.
                for(auto &batch : batches)
                    for(const auto i : batch.dirty)
                        batch.character->slots[i].projection = {};
                return;
            }
            for(size_t i = 0; i < batches.size(); ++i) {
                auto &batch = batches[i];
                for(size_t j = 0; j < batch.dirty.size(); ++j) {
                    auto &slot = batch.character->slots[batch.dirty[j]];
                    slot.projection = std::move(jobs[i][j]);
                    slot.computed = true;
                }
            }
            if(auto *stats = krkr::frame_stats::current) {
                stats->parallelCharacters +=
                    static_cast<unsigned>(batches.size());
                stats->parallelProjectionVertices +=
                    static_cast<unsigned>(vertices);
            }
        }

        // Never consume a prediction without checking the live input. A new
        // child, reorder or setter between prepare and append is handled here.
        bool project(const std::shared_ptr<PlayerRuntime> &owner, size_t index,
                     const Matrix &matrix,
                     std::shared_ptr<const std::vector<float>> &output,
                     Box &box, bool &haveBox) {
            const auto &points = owner->nodes[index].meshControlPoints;
            if(points.empty() || points.size() % 2)
                return false;
            previousVertices += points.size() / 2;
            const auto sameOwner = [&](const Character &c) {
                return !c.owner.owner_before(owner) &&
                    !owner.owner_before(c.owner) && c.owner.lock() == owner;
            };
            if(lastCharacter >= characters.size() ||
               !sameOwner(characters[lastCharacter])) {
                const auto found = std::find_if(characters.begin(),
                                                characters.end(), sameOwner);
                lastCharacter = static_cast<size_t>(found - characters.begin());
                if(found == characters.end())
                    characters.emplace_back(Character{ owner, {}, 0 });
            }
            auto &character = characters[lastCharacter];
            if(character.used == character.slots.size())
                character.slots.emplace_back();
            auto &slot = character.slots[character.used++];
            auto &result = slot.projection;
            const bool match =
                slot.index == index && result.matches(matrix, points);
            if(auto *stats = krkr::frame_stats::current) {
                if(match && !slot.computed)
                    ++stats->projectionHits;
                else
                    ++stats->projectionMisses;
            }
            slot.computed = false;
            if(!match) {
                result.freeze(matrix, points);
                result.compute();
                slot.index = index;
            }
            // When the first point is NaN, extending a pre-existing box has
            // different semantics from starting a new one. Keep the scalar
            // loop.
            if(haveBox &&
               (std::isnan((*result.output)[0]) ||
                std::isnan((*result.output)[1])))
                return false;
            output = result.output;
            if(haveBox) {
                box[0] = std::min(box[0], result.bounds[0]);
                box[1] = std::min(box[1], result.bounds[1]);
                box[2] = std::max(box[2], result.bounds[2]);
                box[3] = std::max(box[3], result.bounds[3]);
            } else {
                box = result.bounds;
                haveBox = true;
            }
            return true;
        }

        void finish() {
            for(auto &character : characters)
                character.slots.resize(character.used);
            characters.erase(
                std::remove_if(characters.begin(), characters.end(),
                               [](const Character &c) { return c.used == 0; }),
                characters.end());
        }
    };
} // namespace motion::detail
