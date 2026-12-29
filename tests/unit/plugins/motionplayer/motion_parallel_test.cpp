#include <catch2/catch_test_macros.hpp>

#include "CharacterProjection.h"
#include "MotionMeshBatch.h"

#include <cstring>
#include <limits>

namespace {
    using Cache = motion::detail::CharacterProjectionCache;
    using Runtime = motion::detail::PlayerRuntime;

    struct ProjectionScope {
        krkr::frame_stats::Counters stats;
        krkr::frame_stats::Counters *previous = krkr::frame_stats::current;
        std::uint64_t frame = krkr::frame_stats::engineFrame;
        int threads = krkr::imageops::GetThreadCount();
        ProjectionScope() {
            krkr::frame_stats::current = &stats;
            krkr::imageops::SetThreadCount(2);
        }
        ~ProjectionScope() {
            krkr::imageops::SetThreadCount(threads);
            krkr::frame_stats::current = previous;
            krkr::frame_stats::engineFrame = frame;
            Cache::readyRoots().clear();
        }
    };

    std::shared_ptr<Runtime> makeCharacter(size_t count, float origin) {
        auto runtime = motion::detail::makePlayerRuntime();
        runtime->activeMotion =
            std::make_shared<motion::detail::MotionSnapshot>();
        auto &node = runtime->nodes.emplace_back();
        node.hasSource = true;
        node.accumulated.active = true;
        for(size_t i = 0; i < count; ++i) {
            node.meshControlPoints.push_back(origin + float(i % 31));
            node.meshControlPoints.push_back(origin - float(i % 17));
        }
        return runtime;
    }

    void checkProjection(Cache &cache, const std::shared_ptr<Runtime> &owner,
                         const Cache::Matrix &m) {
        const auto &in = owner->nodes[1].meshControlPoints;
        std::vector<float> expected;
        std::shared_ptr<const std::vector<float>> actual;
        Cache::Box box{ -3, 1, 4, 3 }, reference = box;
        bool seeded = true;
        for(size_t i = 0; i < in.size(); i += 2) {
            const auto x =
                static_cast<float>(m[0] * in[i] + m[2] * in[i + 1] + m[4]);
            const auto y =
                static_cast<float>(m[1] * in[i] + m[3] * in[i + 1] + m[5]);
            expected.push_back(x);
            expected.push_back(y);
            reference[0] = std::min(reference[0], x);
            reference[1] = std::min(reference[1], y);
            reference[2] = std::max(reference[2], x);
            reference[3] = std::max(reference[3], y);
        }
        REQUIRE(cache.project(owner, 1, m, actual, box, seeded));
        REQUIRE(actual);
        REQUIRE(expected.size() == actual->size());
        CHECK(std::memcmp(actual->data(), expected.data(),
                          expected.size() * sizeof(float)) == 0);
        CHECK(box == reference);
    }
} // namespace

TEST_CASE("character projection preserves double precision and ordered bounds",
          "[motionplayer][parallel]") {
    Cache::Projection projection;
    const auto check = [&](const Cache::Matrix &m,
                           const std::vector<float> &in) {
        projection.freeze(m, in);
        projection.compute();
        const auto same = [](float actual, float expected) {
            if(std::isnan(expected))
                CHECK(std::isnan(actual));
            else
                CHECK(std::memcmp(&actual, &expected, sizeof(float)) == 0);
        };
        Cache::Box box{};
        for(size_t i = 0; i < in.size(); i += 2) {
            CAPTURE(i);
            for(size_t axis = 0; axis < 2; ++axis) {
                const float value = static_cast<float>(
                    m[axis] * in[i] + m[axis + 2] * in[i + 1] + m[axis + 4]);
                same((*projection.output)[i + axis], value);
                box[axis] = i ? std::min(box[axis], value) : value;
                box[axis + 2] = i ? std::max(box[axis + 2], value) : value;
            }
        }
        for(size_t i = 0; i < box.size(); ++i)
            same(projection.bounds[i], box[i]);
    };
    check({ 16777217, -16777217, -16777216, 16777216, -0.75, 0.75 },
          { 1, 1, 3, 3, -1, -1 });
    const Cache::Matrix sum{ 1, 1, 1, 1, -0.0, -0.0 };
    const float nan = std::numeric_limits<float>::quiet_NaN();
    check(sum, { -0.0f, -0.0f, 0, 0, nan, 5 });
    check(sum, { 0, 0, -0.0f, -0.0f });
    check(sum, { nan, 2, 5, -7, 1, 4 });
    check(sum, { 4, 7 });
}

TEST_CASE("surface workers project warm grids and recheck script changes",
          "[motionplayer][parallel][surface]") {
    ProjectionScope scope;
    Cache cache;
    auto a = makeCharacter(2209, 1), b = makeCharacter(2304, 2);
    auto tiny = makeCharacter(4, 3);
    Cache::Matrix matrix{ 1.125, -0.25, 0.5, 1.0625, 0.0, 1.25 };
    REQUIRE_FALSE(cache.gridCharacter(a));
    cache.begin(matrix, true);
    for(const auto &owner : { a, b, tiny })
        checkProjection(cache, owner, matrix);
    cache.finish();

    REQUIRE_FALSE(cache.gridCharacter(makeCharacter(2209, 1)));
    REQUIRE(cache.gridCharacter(tiny));
    CHECK_FALSE(cache.gridCharacter(tiny)->gridSlot(1, 4));
    tiny.reset();
    REQUIRE(cache.gridCharacter(a));
    REQUIRE(cache.gridCharacter(b));
    CHECK_FALSE(cache.gridCharacter(a)->gridSlot(2, 2209));
    CHECK_FALSE(cache.gridCharacter(a)->gridSlot(1, 2304));
    Cache::Slot *slots[] = { cache.gridCharacter(a)->gridSlot(1, 2209),
                             cache.gridCharacter(b)->gridSlot(1, 2304) };
    REQUIRE(slots[0]);
    REQUIRE(slots[1]);
    const auto retained = slots[0]->projection.output;
    const auto oldX = retained->front();
    std::vector<float> grids[] = { a->nodes[1].meshControlPoints,
                                   b->nodes[1].meshControlPoints };
    grids[0][0] += 0.375f;
    grids[1][1] += 2.25f;
    krkr::imageops::ForRanges(2, 2, [&](int first, int end) {
        for(int i = first; i < end; ++i)
            slots[i]->projectGrid(matrix, grids[i]);
    });
    a->nodes[1].meshControlPoints = std::move(grids[0]);
    b->nodes[1].meshControlPoints = std::move(grids[1]);
    const auto predicted = slots[0]->projection.output;
    CHECK(retained->front() == oldX);
    CHECK(predicted->front() != oldX);

    SECTION("the unchanged matrix avoids another projection dispatch") {
        cache.begin(matrix, true);
        CHECK_FALSE(cache.gridCharacter(a));
        checkProjection(cache, b, matrix);
        checkProjection(cache, a, matrix);
        CHECK(scope.stats.parallelCharacters == 0);
        CHECK(slots[0]->projection.output == predicted);
    }
    SECTION("a signed zero matrix change invalidates both predictions") {
        matrix[4] = -0.0;
        cache.begin(matrix, true);
        checkProjection(cache, a, matrix);
        checkProjection(cache, b, matrix);
        CHECK(scope.stats.parallelCharacters == 2);
        CHECK(slots[0]->projection.output != predicted);
    }
    SECTION("a vertex changed after preparation wins at consumption") {
        cache.begin(matrix, true);
        a->nodes[1].meshControlPoints[1] -= 0.25f;
        checkProjection(cache, a, matrix);
        checkProjection(cache, b, matrix);
        CHECK(scope.stats.parallelCharacters == 0);
        CHECK(slots[0]->projection.output != predicted);
    }
    cache.finish();
    CHECK(retained->front() == oldX);
}

TEST_CASE("seven independent roots join numeric projections within one frame",
          "[motionplayer][parallel]") {
    ProjectionScope scope;
    auto &frame = krkr::frame_stats::engineFrame;
    frame = 100;
    std::array<std::shared_ptr<Runtime>, 7> roots;
    const auto prepare = [](const auto &owner) {
        auto &cache = *owner->characterProjections;
        cache.begin(owner->drawAffineMatrix, true);
        checkProjection(cache, owner, owner->drawAffineMatrix);
        cache.finish();
    };
    for(size_t i = 0; i < roots.size(); ++i) {
        auto &owner = roots[i];
        owner = makeCharacter(2200 + 100 * i, float(i));
        owner->drawAffineMatrix = { 1.25, -2, 4, 2, double(i), -1 };
        owner->characterProjections = std::make_shared<Cache>();
        owner->evaluationResultKind =
            motion::detail::EvaluationResultKind::Final;
        prepare(owner);
    }
    for(unsigned iteration = 0; iteration < 4; ++iteration) {
        ++frame;
        for(auto &owner : roots) {
            ++owner->resultSerial;
            owner->nodes[1].meshControlPoints[1] += 0.5f;
            Cache::ready(owner);
            Cache::ready(owner);
        }
        prepare(roots[3]);
        REQUIRE(scope.stats.parallelProjectionRoots == (iteration + 1) * 7);
        CHECK(scope.stats.parallelProjectionVertices ==
              (iteration + 1) * 17500);
        // Setters after the joined batch must win when the script draws.
        roots[5]->drawAffineMatrix[3] -= 0.25;
        roots[6]->nodes[1].meshControlPoints[4] -= 3;
        for(auto &owner : roots)
            if(owner != roots[3])
                prepare(owner);
        CHECK(scope.stats.parallelProjectionRoots == (iteration + 1) * 7);
    }
    ++frame;
    for(auto &owner : roots) {
        owner->drawAffineMatrix[4] += 1;
        Cache::ready(owner);
    }
    SECTION("old frame") {
        ++frame;
        prepare(roots[0]);
        CHECK(scope.stats.parallelProjectionRoots == 28);
    }
    SECTION("cancel reload destruction and in-flight evaluation") {
        std::weak_ptr<Runtime> expired = roots[1];
        roots[1].reset();
        CHECK(expired.expired());
        roots[2]->evaluationResultKind =
            motion::detail::EvaluationResultKind::Invalid;
        ++roots[3]->resultEpoch;
        ++roots[4]->resultSerial;
        roots[5]->evaluationInProgress = true;
        roots[6]->activeMotion.reset();
        prepare(roots[0]);
        CHECK(scope.stats.parallelProjectionRoots == 28);
    }
    SECTION("single thread") {
        krkr::imageops::SetThreadCount(1);
        for(auto &owner : roots)
            prepare(owner);
        CHECK(scope.stats.parallelProjectionRoots == 28);
    }
}

TEST_CASE(
    "character projections join before ordered append and recheck live inputs",
    "[motionplayer][parallel]") {
    ProjectionScope scope;
    Cache cache;
    auto first = makeCharacter(2200, -2);
    auto second = makeCharacter(2300, 5);
    second->activeMotion = first->activeMotion;
    Cache::Matrix matrix{ 1.125, -2, -0.5, 3, 0.75, 7.875 };
    cache.begin(matrix, true);
    checkProjection(cache, first, matrix);
    checkProjection(cache, second, matrix);
    cache.finish();
    CHECK(scope.stats.parallelCharacters == 0);
    CHECK(scope.stats.projectionMisses == 2);

    cache.begin(matrix, true);
    checkProjection(cache, second, matrix);
    checkProjection(cache, first, matrix);
    cache.finish();
    CHECK(scope.stats.parallelCharacters == 0);
    CHECK(scope.stats.projectionHits == 2);

    for(int frame = 0; frame < 8; ++frame) {
        matrix[4] += 0.25;
        cache.begin(matrix, true);
        CHECK(scope.stats.parallelCharacters == 2u * (frame + 1));
        CHECK(scope.stats.parallelProjectionVertices == 4500u * (frame + 1));
        // A callback may change one mesh after the batch has joined.
        first->nodes[1].meshControlPoints[3] += 5.0f;
        checkProjection(cache, second, matrix);
        checkProjection(cache, first, matrix);
        cache.finish();
    }

    // Neither a hidden Player nor its prior motion is retained by the cache.
    std::weak_ptr<Runtime> old = second;
    second.reset();
    CHECK(old.expired());
    matrix[1] = 5;
    cache.begin(matrix, true);
    CHECK(scope.stats.parallelCharacters == 16);
    auto replacement = makeCharacter(2600, 13);
    checkProjection(cache, replacement, matrix);
    cache.finish();
    REQUIRE(cache.characters.size() == 1);
    CHECK(cache.characters[0].owner.lock() == replacement);
}

TEST_CASE("small or single-threaded projections stay serial and reject "
          "malformed meshes",
          "[motionplayer][parallel]") {
    ProjectionScope scope;
    Cache cache;
    auto a = makeCharacter(4, 0), b = makeCharacter(4, 2);
    Cache::Matrix matrix{ 1, 0, 0, 1, 0, 0 };
    const auto draw = [&](bool parallel) {
        cache.begin(matrix, parallel);
        checkProjection(cache, a, matrix);
        checkProjection(cache, b, matrix);
        cache.finish();
        ++matrix[5];
    };
    draw(true);
    draw(true);
    a->nodes[1].meshControlPoints.resize(5000);
    b->nodes[1].meshControlPoints.resize(5000);
    draw(false);
    krkr::imageops::SetThreadCount(1);
    draw(true);
    CHECK(scope.stats.parallelCharacters == 0);

    std::shared_ptr<const std::vector<float>> out;
    Cache::Box box{};
    bool seeded = false;
    cache.begin(matrix, true);
    REQUIRE(cache.project(a, 1, matrix, out, box, seeded));
    CHECK(seeded);
    CHECK(box == Cache::Box{ 0, 1, 3, 4 });
    b->nodes[1].meshControlPoints.pop_back();
    CHECK_FALSE(cache.project(b, 1, matrix, out, box, seeded));
    b->nodes[1].meshControlPoints = { std::numeric_limits<float>::quiet_NaN(),
                                      1 };
    CHECK_FALSE(cache.project(b, 1, matrix, out, box, seeded));
    cache.finish();
}

TEST_CASE("projected commands share unchanged points and freeze changed meshes",
          "[motionplayer][parallel]") {
    Cache cache;
    Cache::Matrix identity{ 1, 0, 0, 1, 0, 0 };
    auto player = makeCharacter(4, 2);
    const auto project = [&] {
        std::shared_ptr<const std::vector<float>> output;
        Cache::Box box{};
        bool initialized = false;
        cache.begin(identity, false);
        REQUIRE(cache.project(player, 1, identity, output, box, initialized));
        cache.finish();
        return output;
    };
    const auto before = project();
    CHECK(before == project());
    player->nodes[1].meshControlPoints[0] += 1;
    const auto after = project();
    CHECK(before != after);
    CHECK(before->front() == 2);
    CHECK(after->front() == 3);
}

TEST_CASE("adjacent mesh cells preserve texel coordinates and draw order",
          "[motionplayer][mesh-batch]") {
    using namespace motion::internal::render_detail;
    MotionMeshBatch batch;
    std::vector<MeshCell> emitted;
    const auto emit = [&](const MeshCell &cell) { emitted.push_back(cell); };
    const tTVPRect clip(0, 0, 100, 100);
    const std::vector<tTVPPointD> first{ { 1.5, 2.5 },  { 9.5, 2.5 },
                                         { 17.5, 2.5 }, { 1.5, 10.5 },
                                         { 9.5, 10.5 }, { 17.5, 10.5 } };
    const std::vector<tTVPPointD> next{
        { 17.5, 2.5 }, { 25.5, 2.5 }, { 17.5, 10.5 }, { 25.5, 10.5 }
    };
    REQUIRE(batch.append(first, 3, 2, { 0, 0, 16, 8 }, clip, true, emit));
    REQUIRE(batch.append(next, 2, 2, { 16, 0, 24, 8 }, clip, true, emit));
    // Same positions, different source. Overlap still needs a fresh draw.
    REQUIRE(batch.append(next, 2, 2, { 0, 0, 8, 8 }, clip, true, emit));
    batch.flush(emit);
    REQUIRE(emitted.size() == 2);
    CHECK(batch.merged == 2);
    CHECK(emitted[0].tl.x == 1.5);
    CHECK(emitted[0].br.x == 25.5);
    CHECK(emitted[0].left == 0);
    CHECK(emitted[0].right == 24);
    CHECK(emitted[1].tl.x == 17.5);
    CHECK(emitted[1].right == 8);
}

TEST_CASE(
    "mesh batches split at clipping scaling stencil and projective boundaries",
    "[motionplayer][mesh-batch]") {
    using namespace motion::internal::render_detail;
    MotionMeshBatch batch;
    std::vector<MeshCell> emitted;
    const auto emit = [&](const MeshCell &cell) { emitted.push_back(cell); };
    std::vector<tTVPPointD> points{ { 0, 0 }, { 8, 0 }, { 16, 0 },
                                    { 0, 8 }, { 8, 8 }, { 16, 8 } };
    tTVPRect clip(0, 0, 16, 8), src(0, 0, 16, 8);
    bool allow = true;
    SECTION("clipped first cell") { clip.left = 2; }
    SECTION("outward rounded UVs overlap") { src.right = 15; }
    SECTION("scaled source") { src.right = 32; }
    SECTION("masked or aliased source") { allow = false; }
    SECTION("second cell is warped") { points[5].y = 7.999; }
    SECTION("reversed destination") { points[5].x = points[2].x = 4; }
    REQUIRE(batch.append(points, 3, 2, src, clip, allow, emit));
    batch.flush(emit);
    CHECK(batch.merged == 0);
    REQUIRE(emitted.size() == 2);
    CHECK(emitted[0].tl.x == 0);
    CHECK(emitted[1].tl.x == 8);
    CHECK(emitted[0].right == std::ceil(src.right * 0.5));
    CHECK(emitted[1].left == std::floor(src.right * 0.5));
    CHECK_FALSE(batch.append(points, 7, 2, src, clip, true, emit));
}
