#include <atomic>
#include <chrono>
#include <mutex>
#include <set>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include <catch2/catch_test_macros.hpp>

#include "tjsCommHead.h"
#include "ThreadIntf.h"

extern tjs_int TVPDrawThreadNum;

namespace {
    struct ScopedDrawThreadNum {
        explicit ScopedDrawThreadNum(tjs_int value) :
            previous(TVPDrawThreadNum) {
            TVPDrawThreadNum = value;
        }
        ~ScopedDrawThreadNum() { TVPDrawThreadNum = previous; }
        tjs_int previous;
    };
} // namespace

TEST_CASE("TVPExecThreadTask with zero threads invokes nothing",
          "[core][thread-task]") {
    int calls = 0;
    TVPExecThreadTask(0, [&](int) { ++calls; });
    CHECK(calls == 0);
}

TEST_CASE("TVPExecThreadTask with one thread runs index zero on caller",
          "[core][thread-task]") {
    std::vector<int> indices;
    std::thread::id caller = std::this_thread::get_id();
    std::thread::id worker;
    TVPExecThreadTask(1, [&](int index) {
        indices.push_back(index);
        worker = std::this_thread::get_id();
    });
    CHECK(indices == std::vector<int>{ 0 });
    CHECK(worker == caller);
}

TEST_CASE("TVPExecThreadTask runs every index exactly once",
          "[core][thread-task]") {
    for(int threads : { 2, 5, TVPMaxThreadNum + 3 }) {
        INFO("threads=" << threads);
        std::vector<std::atomic<int>> counts(static_cast<std::size_t>(threads));
        for(auto &count : counts)
            count.store(0);
        TVPExecThreadTask(threads, [&](int index) {
            REQUIRE(index >= 0);
            REQUIRE(index < threads);
            counts[static_cast<std::size_t>(index)].fetch_add(1);
        });
        for(int index = 0; index < threads; ++index) {
            INFO("index=" << index);
            CHECK(counts[static_cast<std::size_t>(index)].load() == 1);
        }
    }
}

TEST_CASE("TVPExecThreadTask propagates the first exception by index",
          "[core][thread-task]") {
    const int threads = 4;
    std::vector<std::atomic<int>> counts(threads);
    for(auto &count : counts)
        count.store(0);
    std::string message;
    REQUIRE_THROWS_AS(
        TVPExecThreadTask(
            threads,
            [&](int index) {
                if(index == 3)
                    std::this_thread::sleep_for(std::chrono::milliseconds(20));
                counts[static_cast<std::size_t>(index)].fetch_add(1);
                if(index == 1 || index == 2)
                    throw std::runtime_error("task failed at " +
                                             std::to_string(index));
            }),
        std::runtime_error);
    try {
        std::vector<std::atomic<int>> repeat(threads);
        for(auto &count : repeat)
            count.store(0);
        TVPExecThreadTask(threads, [&](int index) {
            if(index == 0 || index == 2)
                throw std::runtime_error("task failed at " +
                                         std::to_string(index));
        });
    } catch(const std::runtime_error &error) {
        message = error.what();
    }
    CHECK(message == "task failed at 0");
    // 抛异常的并行区必须等所有已启动索引收敛后才向调用线程重抛。
    for(int index = 0; index < threads; ++index) {
        INFO("index=" << index);
        CHECK(counts[static_cast<std::size_t>(index)].load() == 1);
    }
}

TEST_CASE("TVPExecThreadTask supports nested calls without deadlock",
          "[core][thread-task]") {
    std::vector<std::atomic<int>> innerCounts(4);
    for(auto &count : innerCounts)
        count.store(0);
    std::atomic<int> outerCount{ 0 };
    TVPExecThreadTask(2, [&](int outer) {
        outerCount.fetch_add(1);
        TVPExecThreadTask(4, [&](int inner) {
            CHECK(outer >= 0);
            innerCounts[static_cast<std::size_t>(inner)].fetch_add(1);
        });
    });
    CHECK(outerCount.load() == 2);
    for(int index = 0; index < 4; ++index) {
        INFO("inner=" << index);
        CHECK(innerCounts[static_cast<std::size_t>(index)].load() == 2);
    }
}

TEST_CASE("TVPGetThreadNum follows runtime override and caps at maximum",
          "[core][thread-task]") {
    {
        ScopedDrawThreadNum guard(1);
        CHECK(TVPGetThreadNum() == 1);
    }
    {
        ScopedDrawThreadNum guard(TVPMaxThreadNum + 2);
        CHECK(TVPGetThreadNum() == TVPMaxThreadNum);
    }
    {
        ScopedDrawThreadNum guard(3);
        CHECK(TVPGetThreadNum() == 3);
    }
}
