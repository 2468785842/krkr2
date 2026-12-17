// G5/t30 夹具：WIN32 系统字体候选表与"第一个可用候选"的选择语义。
//
// 背景：`TVPInitFontNames()` 的 WIN32 分支以前只试 `msyh.ttf` → `simhei.ttf` 并
// `break`，而微软雅黑的现行包装是 `msyh.ttc`（TrueType Collection）。绝大多数
// Windows 装机（包括本轮开发机：Fonts 目录只有 `msyh.ttc` / `msyhbd.ttc` /
// `msyhl.ttc`，没有 `msyh.ttf`）都会因此落到黑体，非 SimHei
// 的字体请求拿不到雅黑。
//
// 这里测两件事：
//   1. 候选表本身：`msyh.ttc` 在表里，且顺序是「雅黑优先、黑体兜底」；
//   2. 选择语义：注入假枚举器，覆盖"候选存在 / 不存在 / 多个存在"三种情形，
//      确认第一个成功者胜出、后面的候选不再尝试（与改动前 `break`
//      的语义一致）。
//
// 非 Windows 平台没有这条候选表（macOS/Linux/Android 走 SystemFonts_* 的
// 系统字体发现），整个文件退化成一个占位用例，避免平台无关的目标链接失败。

#include "TVPPlatform.h"
#include <catch2/catch_test_macros.hpp>

#if defined(TVP_PLATFORM_WINDOWS)

#include <algorithm>
#include <cstring>
#include <string>
#include <vector>

#include "tjsCommHead.h"

// FontImpl.cpp 里的 WIN32 分支辅助（本任务新增，非 static 以便夹具直接验证）。
// 不放进头文件：它们只在 WIN32 字体初始化里用，夹具是唯一的外部调用者。
extern const std::vector<ttstr> &TVPGetWin32FontCandidates();
extern const ttstr *TVPFindFirstWin32Font(const std::vector<ttstr> &candidates,
                                          int (*enumerate)(const ttstr &));

namespace {
    // ttstr 没有 AsStdString，tjs_char 也不一定是 wchar_t（本仓库是
    // char16_t）。 候选路径都是 ASCII，逐字符转成 tjs_char 再找子串即可。
    bool PathContains(const ttstr &path, const wchar_t *needle) {
        std::basic_string<tjs_char> hay(path.c_str());
        std::basic_string<tjs_char> pin;
        for(const wchar_t *p = needle; *p; ++p)
            pin.push_back(static_cast<tjs_char>(*p));
        return hay.find(pin) != std::basic_string<tjs_char>::npos;
    }

    // 假枚举器：只对测试放行的路径返回"枚举到 1 个面"。
    struct FakeEnumerator {
        std::vector<ttstr> accepted;
        std::vector<ttstr> calls;

        static FakeEnumerator *&Current() {
            static FakeEnumerator *current = nullptr;
            return current;
        }

        static int Enumerate(const ttstr &path) {
            FakeEnumerator *self = Current();
            if(self)
                self->calls.push_back(path);
            if(!self)
                return 0;
            return std::find(self->accepted.begin(), self->accepted.end(),
                             path) != self->accepted.end()
                ? 1
                : 0;
        }

        static bool Called(const ttstr &path) {
            FakeEnumerator *self = Current();
            return self &&
                std::find(self->calls.begin(), self->calls.end(), path) !=
                self->calls.end();
        }
    };

    struct ScopedEnumerator {
        ScopedEnumerator() { FakeEnumerator::Current() = &fake; }
        ~ScopedEnumerator() { FakeEnumerator::Current() = nullptr; }
        FakeEnumerator fake;
    };
} // namespace

// ---------------------------------------------------------------------------
// 候选表：必须包含 msyh.ttc，且保持「先雅黑、后黑体」的优先顺序。
// ---------------------------------------------------------------------------
TEST_CASE("windows text font candidates cover both YaHei packagings",
          "[text][font]") {
    const std::vector<ttstr> &candidates = TVPGetWin32FontCandidates();
    REQUIRE(!candidates.empty());

    // 候选路径都是 ASCII，用宽串逐字比较即可（ttstr 没有 AsStdString）。
    const auto index_of = [&](const wchar_t *needle) -> std::ptrdiff_t {
        for(std::size_t i = 0; i < candidates.size(); ++i) {
            if(PathContains(candidates[i], needle))
                return static_cast<std::ptrdiff_t>(i);
        }
        return -1;
    };

    const std::ptrdiff_t ttf = index_of(L"msyh.ttf");
    const std::ptrdiff_t ttc = index_of(L"msyh.ttc");
    const std::ptrdiff_t simhei = index_of(L"simhei.ttf");

    // 现行雅黑包装必须在表里——这就是本任务要修的那一条。
    CHECK(ttc >= 0);
    // 黑体兜底仍在。
    CHECK(simhei >= 0);
    // 顺序语义：雅黑（任意包装）先于黑体；.ttf 仍排在 .ttc 前（老包装先试）。
    if(ttf >= 0 && ttc >= 0)
        CHECK(ttf < ttc);
    if(ttc >= 0 && simhei >= 0)
        CHECK(ttc < simhei);
    // 粗体/细体不列：字重交给 FreeType 按 face 选。
    CHECK(index_of(L"msyhbd.ttc") < 0);
    CHECK(index_of(L"msyhl.ttc") < 0);
}

// ---------------------------------------------------------------------------
// 选择语义：第一个"枚举成功"的候选胜出，后面的不再尝试。
// ---------------------------------------------------------------------------
TEST_CASE("windows text font selection keeps the YaHei-first order",
          "[text][font]") {
    const std::vector<ttstr> &candidates = TVPGetWin32FontCandidates();

    SECTION("only the .ttc packaging exists (this machine)") {
        ScopedEnumerator scoped;
        scoped.fake.accepted = { TJS_W("file://./c/Windows/Fonts/msyh.ttc") };
        const ttstr *picked =
            TVPFindFirstWin32Font(candidates, &FakeEnumerator::Enumerate);
        REQUIRE(picked != nullptr);
        CHECK(PathContains(*picked, L"msyh.ttc"));
        // 命中后不再尝试黑体。
        CHECK_FALSE(FakeEnumerator::Called(
            TJS_W("file://./c/Windows/Fonts/simhei.ttf")));
    }

    SECTION("both packagings exist: the .ttf one still wins") {
        ScopedEnumerator scoped;
        scoped.fake.accepted = { TJS_W("file://./c/Windows/Fonts/msyh.ttf"),
                                 TJS_W("file://./c/Windows/Fonts/msyh.ttc") };
        const ttstr *picked =
            TVPFindFirstWin32Font(candidates, &FakeEnumerator::Enumerate);
        REQUIRE(picked != nullptr);
        CHECK(PathContains(*picked, L"msyh.ttf"));
    }

    SECTION("no YaHei packaging: falls back to SimHei") {
        ScopedEnumerator scoped;
        scoped.fake.accepted = { TJS_W("file://./c/Windows/Fonts/simhei.ttf") };
        const ttstr *picked =
            TVPFindFirstWin32Font(candidates, &FakeEnumerator::Enumerate);
        REQUIRE(picked != nullptr);
        CHECK(PathContains(*picked, L"simhei.ttf"));
    }

    SECTION("nothing exists: no candidate is picked") {
        ScopedEnumerator scoped; // accepted 为空 = 全部候选都枚举失败
        const ttstr *picked =
            TVPFindFirstWin32Font(candidates, &FakeEnumerator::Enumerate);
        CHECK(picked == nullptr);
        // 所有候选都被试过（顺序即优先级，不是只试第一个）。
        CHECK(scoped.fake.calls.size() == candidates.size());
    }
}

#else

TEST_CASE("windows text font candidates are a WIN32-only path",
          "[text][font]") {
    // macOS/Linux/Android 使用平台系统字体发现，没有这张候选表。
    SUCCEED("WIN32-only fixture");
}

#endif
