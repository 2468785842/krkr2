#pragma once
// 「skip 原因 → 计数」汇总（t43）。
//
// 目的：`ctest` 全绿在有 SKIP 的场景下含义模糊——本机 2 条模板用例因
// `StencilCapable()==false` 根本没跑，但日志里只有零散的 `SKIP(...)`。这个
// listener 只**观察**断言事件，在进程退出前打印一张表：
//
//   [skip-summary] cases=132 passed=129 failed=0 skipped=3
//   [skip-summary]   depth-stencil-unavailable: 2
//   [skip-summary]   gpu-copy-not-in-effect: 1
//
// 它不改任何用例的判定与 SKIP 条件（`tests/unit-tests/core/environ/sdlgpu/`
// 里的 SKIP 调用一行不动）；Catch2 的 `ResultWas::ExplicitSkip` 就是
// `SKIP(...)` 的实现，所以这里数到的条数与 console reporter 的 `skipped` 一致。
//
// 由 `sdlgpu_test.cpp` include 一次（CATCH_REGISTER_LISTENER 必须落在一个 TU
// 里）。

#include <catch2/catch_totals.hpp>
#include <catch2/interfaces/catch_interfaces_reporter.hpp>
#include <catch2/reporters/catch_reporter_event_listener.hpp>
#include <catch2/reporters/catch_reporter_registrars.hpp>

#include <cstdio>
#include <map>
#include <string>

namespace krkr_test {
    namespace detail {
        // 把 SKIP(...) 的文本归一成少数几类，便于计数。
        inline const char *ClassifySkip(const std::string &message) {
            if(message.find("depth-stencil") != std::string::npos ||
               message.find("StencilCapable") != std::string::npos)
                return "depth-stencil-unavailable";
            if(message.find("KRKR2_GPU_COPY was not in effect") !=
               std::string::npos)
                return "gpu-copy-not-in-effect";
            if(message.find("no shader binary") != std::string::npos)
                return "no-shader-binary";
            if(message.find("SDL video subsystem unavailable") !=
               std::string::npos)
                return "no-video-subsystem";
            if(message.find("device is not created") != std::string::npos ||
               message.find("device unavailable") != std::string::npos)
                return "device-unavailable";
            return "other";
        }

        class SkipSummaryListener final : public Catch::EventListenerBase {
        public:
            using Catch::EventListenerBase::EventListenerBase;

            void assertionEnded(
                Catch::AssertionStats const &assertionStats) override {
                if(assertionStats.assertionResult.getResultType() !=
                   Catch::ResultWas::ExplicitSkip)
                    return;
                const Catch::StringRef message =
                    assertionStats.assertionResult.getMessage();
                ++counts_[ClassifySkip(
                    std::string(message.data(), message.size()))];
                ++skipped_;
            }

            void testRunEnded(Catch::TestRunStats const &stats) override {
                // 没有 skip 的运行不打印，避免每条单独的 ctest 用例刷屏。
                if(!skipped_)
                    return;
                const Catch::Counts &cases = stats.totals.testCases;
                std::fprintf(
                    stderr,
                    "[skip-summary] cases=%llu passed=%llu failed=%llu "
                    "skipped=%llu\n",
                    static_cast<unsigned long long>(cases.total()),
                    static_cast<unsigned long long>(cases.passed),
                    static_cast<unsigned long long>(cases.failed),
                    static_cast<unsigned long long>(cases.skipped));
                for(const auto &entry : counts_)
                    std::fprintf(stderr, "[skip-summary]   %s: %llu\n",
                                 entry.first.c_str(),
                                 static_cast<unsigned long long>(entry.second));
                if(counts_.count("depth-stencil-unavailable"))
                    std::fprintf(
                        stderr,
                        "[skip-summary] 注意：本机 SDL_GPU 丢弃 depth-stencil "
                        "状态，模板路径本次未被覆盖（见 SdlGpu.cpp "
                        "StencilCapable）\n");
            }

        private:
            std::map<std::string, unsigned long long> counts_;
            unsigned long long skipped_ = 0;
        };
    } // namespace detail
} // namespace krkr_test

CATCH_REGISTER_LISTENER(krkr_test::detail::SkipSummaryListener)
