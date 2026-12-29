#pragma once

#include "RuntimeSupport.h"
#include "imageops/ImageOps.h"

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstring>
#include <memory>
#include <system_error>
#include <vector>
#if defined(__SSE2__) || defined(_M_X64)
#include <emmintrin.h>
#endif

namespace motion::detail {

    // One cache per root preparation. The previous traversal tells us which
    // Players to look at without a second walk through TJS particle arrays.
    // Only the numeric snapshot below is visible to the worker threads.
    struct CharacterProjectionCache {
        using Matrix = std::array<double, 6>;
        using Box = std::array<float, 4>;
        static constexpr size_t minParallelVertices = 4096;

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
#if defined(__SSE2__) || defined(_M_X64)
                if(input.size() < 2)
                    return;
                // 两个通道分别投影 X、Y。与标量相同，最后一次平移后才缩为
                // float。
                const auto xAxis = _mm_loadu_pd(m.data());
                const auto yAxis = _mm_loadu_pd(m.data() + 2);
                const auto offset = _mm_loadu_pd(m.data() + 4);
                const auto project = [&](size_t i) {
                    const auto x = _mm_mul_pd(xAxis, _mm_set1_pd(input[i]));
                    const auto y = _mm_mul_pd(yAxis, _mm_set1_pd(input[i + 1]));
                    const auto xy =
                        _mm_cvtpd_ps(_mm_add_pd(_mm_add_pd(x, y), offset));
                    std::memcpy(output->data() + i, &xy, 2 * sizeof(float));
                    return xy;
                };
                auto lo = project(0);
                auto hi = lo;
                for(size_t i = 2; i + 1 < input.size(); i += 2) {
                    const auto xy = project(i);
                    // MINPS/MAXPS 相等或遇到 NaN 时保留第二个参数。
                    // 逐点更新并保留旧值，匹配 std::min/max 的符号零与 NaN。
                    lo = _mm_min_ps(xy, lo);
                    hi = _mm_max_ps(xy, hi);
                }
                _mm_storeu_ps(bounds.data(), _mm_movelh_ps(lo, hi));
#else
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
#endif
            }
        };

        struct Slot {
            size_t index = 0;
            Projection projection;
            bool computed = false;

            // 曲面任务只接触自己的数值槽，绘制前仍按实时矩阵和网格复验。
            void projectGrid(const Matrix &matrix,
                             const std::vector<float> &points) {
                if(projection.matches(matrix, points))
                    return;
                projection.freeze(matrix, points);
                projection.compute();
                computed = true;
            }
        };
        struct Character {
            std::weak_ptr<PlayerRuntime> owner;
            std::vector<Slot> slots;
            size_t used = 0;

            bool
            belongsTo(const std::shared_ptr<PlayerRuntime> &runtime) const {
                return !owner.owner_before(runtime) &&
                    !runtime.owner_before(owner) && owner.lock() == runtime;
            }

            // 上次绘制的顺序可与曲面任务不同，按节点下标找已用过的槽。
            Slot *gridSlot(size_t index, size_t vertices) {
                if(vertices < 64)
                    return nullptr;
                for(auto &slot : slots)
                    if(slot.index == index &&
                       slot.projection.input.size() == 2 * vertices)
                        return &slot;
                return nullptr;
            }
        };
        std::vector<Character> characters;
        size_t lastCharacter = 0;
        size_t previousVertices = 0;

        // Registration never keeps a Player, a script object or a render
        // target alive. Only roots that finished Final in this engine frame
        // can participate. A script may invalidate any of them before draw.
        struct ReadyRoot {
            std::weak_ptr<PlayerRuntime> owner;
            std::uint64_t serial, epoch;
        };
        static std::vector<ReadyRoot> &readyRoots() {
            static thread_local std::vector<ReadyRoot> pending;
            static thread_local std::uint64_t frame = 0;
            if(frame != krkr::frame_stats::engineFrame) {
                frame = krkr::frame_stats::engineFrame;
                pending.clear();
            }
            return pending;
        }

        bool preparing = false;
        std::uint64_t projectedFrame = 0;

        Character *gridCharacter(const std::shared_ptr<PlayerRuntime> &owner) {
            if(preparing || previousVertices < minParallelVertices)
                return nullptr;
            for(auto &character : characters)
                if(character.belongsTo(owner))
                    return &character;
            return nullptr;
        }

        static void ready(const std::shared_ptr<PlayerRuntime> &runtime) {
            auto &cache = runtime->characterProjections;
            if(!krkr::frame_stats::engineFrame || !cache || cache->preparing ||
               !cache->previousVertices || runtime->evaluationInProgress ||
               runtime->evaluationResultKind != EvaluationResultKind::Final)
                return;
            cache->projectedFrame = 0;
            auto &pending = readyRoots();
            const ReadyRoot entry{ runtime, runtime->resultSerial,
                                   runtime->resultEpoch };
            for(auto &root : pending) {
                if(root.owner.lock() == runtime) {
                    root = entry;
                    return;
                }
            }
            // Bound the amount of speculative work for hidden characters.
            if(pending.size() < 32)
                pending.push_back(entry);
        }

        // Children inherit the root matrix during prepare. Snapshot only the
        // changed meshes of independent Players, then join before any script,
        // source lookup or GPU work. The first frame uses the serial path.
        void begin(const Matrix &matrix, bool parallel) {
            preparing = true;
            for(auto &character : characters)
                character.used = 0;
            auto capacity = previousVertices;
            previousVertices = 0;
            if(!parallel || krkr::imageops::GetThreadCount() < 2 ||
               (projectedFrame &&
                projectedFrame == krkr::frame_stats::engineFrame))
                return;
            std::vector<std::shared_ptr<PlayerRuntime>> others;
            auto &pending = readyRoots();
            bool registered = false;
            for(const auto &root : pending) {
                auto owner = root.owner.lock();
                if(!owner || !owner->activeMotion ||
                   owner->evaluationInProgress ||
                   owner->evaluationResultKind != EvaluationResultKind::Final ||
                   owner->resultSerial != root.serial ||
                   owner->resultEpoch != root.epoch)
                    continue;
                const auto &cache = owner->characterProjections;
                if(cache.get() == this)
                    registered = true;
                else if(cache && !cache->preparing && cache->previousVertices &&
                        std::none_of(others.begin(), others.end(),
                                     [&](const auto &other) {
                                         return other->characterProjections ==
                                             cache;
                                     }))
                    others.push_back(std::move(owner));
            }
            if(registered) {
                pending.clear();
                for(auto &owner : others)
                    capacity += owner->characterProjections->previousVertices;
            } else {
                others.clear();
            }
            if((characters.size() < 2 && others.empty()) ||
               capacity < minParallelVertices)
                return;
            struct Batch {
                Character *character;
                std::shared_ptr<PlayerRuntime> owner;
                Matrix matrix;
                std::vector<size_t> dirty;
            };
            std::vector<Batch> batches;
            size_t vertices = 0, largest = 0, roots = 0;
            const auto collect = [&](CharacterProjectionCache &cache,
                                     const Matrix &transform) {
                const auto first = batches.size();
                for(auto &character : cache.characters) {
                    Batch batch{
                        &character, character.owner.lock(), transform, {}
                    };
                    if(!batch.owner || !batch.owner->activeMotion ||
                       batch.owner->evaluationInProgress)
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
                           slot.projection.matches(transform, points))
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
                if(first != batches.size())
                    ++roots;
            };
            collect(*this, matrix);
            for(auto &owner : others)
                collect(*owner->characterProjections, owner->drawAffineMatrix);
            // Avoid dispatching a large main mesh alongside a tiny accessory.
            if(batches.size() < 2 || vertices < minParallelVertices ||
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
                        batch.matrix,
                        batch.owner->nodes[slot.index].meshControlPoints);
                }
            }
            try {
                // A main character and a small accessory can differ by
                // orders of magnitude. Schedule meshes by size across roots.
                std::vector<Projection *> work;
                for(auto &group : jobs)
                    for(auto &job : group)
                        work.push_back(&job);
                std::sort(work.begin(), work.end(), [](auto *a, auto *b) {
                    return a->input.size() > b->input.size();
                });
                std::atomic<size_t> next{ 0 };
                const int workers =
                    static_cast<int>(std::min<size_t>(work.size(), 4));
                krkr::imageops::ForRanges(workers, workers, [&](int, int) {
                    for(;;) {
                        const size_t i =
                            next.fetch_add(1, std::memory_order_relaxed);
                        if(i >= work.size())
                            return;
                        work[i]->compute();
                    }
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
            for(auto &owner : others)
                owner->characterProjections->projectedFrame =
                    krkr::frame_stats::engineFrame;
            if(auto *stats = krkr::frame_stats::current) {
                if(roots > 1)
                    stats->parallelProjectionRoots +=
                        static_cast<unsigned>(roots);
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
                return c.belongsTo(owner);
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
            preparing = false;
            for(auto &character : characters)
                character.slots.resize(character.used);
            characters.erase(
                std::remove_if(characters.begin(), characters.end(),
                               [](const Character &c) { return c.used == 0; }),
                characters.end());
        }
    };
} // namespace motion::detail
