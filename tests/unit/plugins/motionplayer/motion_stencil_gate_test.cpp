//
// G8 收尾（t2）：模板合成路径是**显式选开**的，不会因为设备有模板能力就自动
// 生效。
//
// 背景：设备支持模板并不保证插件的模板合成与真实子图层等价——带遮罩姿态
// （口パク / 全体構造）在模板路径下与软件后端逐字节不等价（t1/t2 探针记录）。
// 所以默认保留精确合成，只有 `KRKR2_GPU_MOTION_STENCIL=1` **且**设备真的能用
// 模板时才选模板路径（`MotionStencilCapability()`）。
//
// 这里锁住开关那一半（`MotionStencilEnabledBySwitch()`）：
//   * 未设置 / 空串 / 纯空白 / 0 / false / off / no → 不选开（走精确路径）；
//   * 1 / true / on / yes 等非空值 → 选开（是否真的走模板仍取决于设备能力）。
// 组合后的行为由运行期探针对拍：tests/smoke/repros/motion_sla_baseline.py
// 的 `[motion-stencil]` 行同时给出 capability、route 与 stencilSwitch 三个字段
// （默认 capability=0 / route=accurate / stencilSwitch=unset；显式选开时
// capability=1 / route=stencil / stencilSwitch=on）。不在单测里伪造一个带模板
// 能力的渲染管理器：那需要实现整个 iTVPRenderManager 接口，且真设备能力必须
// 由设备回答，伪造成本高而证据价值低。
//

#include "TVPPlatform.h"
#include <cstdlib>
#include <string>

#include <catch2/catch_test_macros.hpp>

#include "PlayerRenderInternal.h"

namespace {
    namespace render_detail = motion::internal::render_detail;

    // 与 sdlgpu 用例同一套写法：生产代码用 std::getenv（CRT 环境），所以这里
    // 也必须改 CRT 那一份。POSIX 用 setenv/unsetenv；Windows 用 _putenv_s——
    // SetEnvironmentVariable 只改进程环境块，MSVC 下 getenv 可能看不到。
    void SetTestEnvVar(const char *name, const char *value) {
#if defined(TVP_PLATFORM_WINDOWS)
        _putenv_s(name, value ? value : "");
#else
        if(value)
            (void)setenv(name, value, 1);
        else
            (void)unsetenv(name);
#endif
    }

    // 作用域内临时改一个环境变量，析构时恢复进入前的状态（原本未设置就删除），
    // 避免把开关泄漏给同进程的后续用例。
    class ScopedEnvOverride {
    public:
        ScopedEnvOverride(const char *name, const char *value) : name(name) {
            if(const char *previous = std::getenv(name)) {
                hadPrevious = true;
                previousValue = previous;
            }
            SetTestEnvVar(name, value);
        }
        ~ScopedEnvOverride() {
            SetTestEnvVar(name, hadPrevious ? previousValue.c_str() : nullptr);
        }
        ScopedEnvOverride(const ScopedEnvOverride &) = delete;
        ScopedEnvOverride &operator=(const ScopedEnvOverride &) = delete;

    private:
        const char *name;
        bool hadPrevious = false;
        std::string previousValue;
    };
} // namespace

TEST_CASE("the motion stencil route stays off unless the switch selects it") {
    // 进入用例时的实际取值：用于断言"作用域结束后恢复原状"，不假定外部环境
    // 一定没有设置这个开关（开发者可能带着 =1 跑单测）。
    const bool entryState = render_detail::MotionStencilEnabledBySwitch();

    SECTION("未设置时不选开（默认走精确合成）") {
        ScopedEnvOverride guard("KRKR2_GPU_MOTION_STENCIL", nullptr);
        CHECK_FALSE(render_detail::MotionStencilEnabledBySwitch());
    }

    SECTION("空值、纯空白与关闭词都不选开") {
        for(const char *value :
            { "", "   ", "\t", "0", " 0 ", "false", "FALSE", "off", "no" }) {
            ScopedEnvOverride guard("KRKR2_GPU_MOTION_STENCIL", value);
            CHECK_FALSE(render_detail::MotionStencilEnabledBySwitch());
        }
    }

    SECTION("显式开启词才选开（设备能力另由 HasStencil 决定）") {
        for(const char *value : { "1", "true", "on", "yes", "anything" }) {
            ScopedEnvOverride guard("KRKR2_GPU_MOTION_STENCIL", value);
            CHECK(render_detail::MotionStencilEnabledBySwitch());
        }
    }

    SECTION("关闭词可以覆盖显式开启") {
        {
            ScopedEnvOverride guard("KRKR2_GPU_MOTION_STENCIL", "1");
            REQUIRE(render_detail::MotionStencilEnabledBySwitch());
        }
        {
            ScopedEnvOverride guard("KRKR2_GPU_MOTION_STENCIL", "0");
            CHECK_FALSE(render_detail::MotionStencilEnabledBySwitch());
        }
        // 作用域结束后恢复进入用例前的状态（不把开关泄漏给同进程后续用例）。
        CHECK(render_detail::MotionStencilEnabledBySwitch() == entryState);
    }
}

TEST_CASE("direct motion masks require full target coverage",
          "[motionplayer][mask]") {
    using motion::internal::render_detail::coversMaskTarget;
    CHECK(coversMaskTarget(0, 0, 32, 16, 32, 16));
    CHECK(coversMaskTarget(-4, -2, 36, 18, 32, 16));
    CHECK_FALSE(coversMaskTarget(1, 0, 40, 20, 32, 16));
    CHECK_FALSE(coversMaskTarget(0, 1, 40, 20, 32, 16));
    CHECK_FALSE(coversMaskTarget(-5, -2, 36, 18, 32, 16));
    CHECK_FALSE(coversMaskTarget(-4, -3, 36, 18, 32, 16));
}
