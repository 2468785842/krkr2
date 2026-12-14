#pragma once

// t16：把"软件渲染管理器当 CPU oracle"的测试参考值固化成 golden。
//
// 使用方式（每个被迁移的测试文件）：
//   1. 录制：`KRKR2_GOLDEN_RECORD=1 ctest --test-dir out/macos/release -R
//   <test>`
//      —— 此时测试仍保留旧的 `hw == sw` 断言，同时 `GoldenBytes(name, sw)`
//      把软件参考写进 `tests/unit-tests/golden/<name>.bin`；
//   2. 校验：去掉录制开关再跑一遍（仍保留 `hw == sw`），确认 golden
//   与现实现一致；
//   3. 删除 oracle：`GoldenBytes(name, {})` 只读文件，删除 `f.Software` 传参与
//      `hw == sw` 比较，改用它做参考（需要容差时对 golden 字节做同样的比较）。
//
// 目录由测试目标的编译定义 `KRKR2_GOLDEN_DIR` 指定（源码树内，随测试提交）。

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <vector>

#include <catch2/interfaces/catch_interfaces_capture.hpp>
#include <catch2/catch_test_macros.hpp>
#include <catch2/catch_message.hpp>

namespace golden {
    inline bool Recording() {
        const char *env = std::getenv("KRKR2_GOLDEN_RECORD");
        return env && *env && std::strcmp(env, "0") != 0;
    }

    inline std::filesystem::path PathOf(const std::string &name) {
#ifdef KRKR2_GOLDEN_DIR
        const std::filesystem::path root = KRKR2_GOLDEN_DIR;
#else
        const std::filesystem::path root = "tests/unit-tests/golden";
#endif
        return root / (name + ".bin");
    }

    // t17：自动命名（测试名 + 标签 + 文件内调用序）。每个 ctest 用例一个进程，
    // 同一用例里按调用顺序编号 → 名字稳定、跨用例不冲突。
    inline std::string AutoName(const char *tag) {
        static std::map<std::string, int> counters;
        const std::string base =
            Catch::getResultCapture().getCurrentTestName() + "/" + tag;
        return base + "#" + std::to_string(counters[base]++);
    }

    // record 非空 = 录制模式下写入（返回 record）；否则读文件。
    inline std::vector<std::uint8_t>
    Bytes(const std::string &name, const std::vector<std::uint8_t> &record) {
        const std::filesystem::path path = PathOf(name);
        if(Recording() && !record.empty()) {
            std::filesystem::create_directories(path.parent_path());
            std::ofstream out(path, std::ios::binary | std::ios::trunc);
            INFO("golden 写入失败：" << path.string());
            REQUIRE(out.good());
            out.write(reinterpret_cast<const char *>(record.data()),
                      static_cast<std::streamsize>(record.size()));
            return record;
        }
        std::ifstream in(path, std::ios::binary);
        INFO("缺少 golden 文件（先录制）：" << path.string());
        REQUIRE(in.good());
        return std::vector<std::uint8_t>(std::istreambuf_iterator<char>(in),
                                         std::istreambuf_iterator<char>());
    }
} // namespace golden
