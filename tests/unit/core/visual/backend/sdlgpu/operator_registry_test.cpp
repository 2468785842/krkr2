#include <catch2/catch_test_macros.hpp>

#include "GpuOperatorRegistry.h"

#include <set>
#include <string>
#include <vector>

using namespace krkr::sdl::gpu;

TEST_CASE("operator registry holds 62 unique methods and consistent metadata",
          "[sdlgpu][operator-registry]") {
    const std::size_t count = GpuOperatorCount();
    REQUIRE(count == 62u);
    const GpuOperatorSpec *rows = GpuOperatorTable();
    std::set<std::string> names;
    int supported = 0, blendMapped = 0, blendParams = 0;
    for(std::size_t i = 0; i < count; ++i) {
        const GpuOperatorSpec &row = rows[i];
        REQUIRE(row.name != nullptr);
        REQUIRE(std::string(row.name).size() > 0);
        CHECK(names.insert(row.name).second);
        CHECK(FindGpuOperator(row.name) == &row);
        CHECK(FindGpuOperator(std::string(row.name)) == &row);
        CHECK(GpuFamilyForOperator(row.name, false) == row.family);
        CHECK(GpuFamilyForOperator(row.name, true) == OpFamily::Warp);
        DstBlendOp op = DstBlendOp::Screen;
        const bool lookedUp = GpuDstBlendForOperator(row.name, op);
        CHECK(lookedUp == row.hasDstBlend);
        if(lookedUp)
            CHECK(op == row.dstBlend);
        CHECK(GpuOperatorSupported(row.name) == row.gpuSupported);
        CHECK(GpuOperatorNeedsBlendParams(row.name) ==
              (row.hasDstBlend || std::string(row.name) == "AlphaBlend" ||
               std::string(row.name) == "AdditiveAlphaBlend"));
        supported += row.gpuSupported ? 1 : 0;
        blendMapped += row.hasDstBlend ? 1 : 0;
        blendParams += GpuOperatorNeedsBlendParams(row.name) ? 1 : 0;
    }
    CHECK(names.size() == 62u);
    CHECK(supported == 59);
    CHECK(blendMapped == 33);
    CHECK(blendParams == 35);
    CHECK(FindGpuOperator("NoSuchOperator") == nullptr);
    CHECK(FindGpuOperator(static_cast<const char *>(nullptr)) == nullptr);
    CHECK(GpuFamilyForOperator("NoSuchOperator", false) ==
          OpFamily::AlphaBlend);
    CHECK(GpuFamilyForOperator("NoSuchOperator", true) == OpFamily::Warp);
    CHECK(!GpuOperatorSupported("NoSuchOperator"));
    CHECK(!GpuOperatorNeedsBlendParams("NoSuchOperator"));
}

TEST_CASE("operator registry spot checks schema profiles and families",
          "[sdlgpu][operator-registry]") {
    struct Expected {
        const char *name;
        OpFamily family;
        GpuParamProfile profile;
        GpuParamTransform transform;
        bool supported;
        bool hasBlend;
        DstBlendOp blend;
    };
    const Expected expected[] = {
        { "ApplyColorMap", OpFamily::ColorMap, GpuParamProfile::OPA_COLOR,
          GpuParamTransform::None, true, false, DstBlendOp::Screen },
        { "FillARGB", OpFamily::Fill, GpuParamProfile::COLOR0,
          GpuParamTransform::None, true, false, DstBlendOp::Screen },
        { "CopyMask", OpFamily::Copy, GpuParamProfile::NONE,
          GpuParamTransform::None, true, true, DstBlendOp::CopyMask },
        { "ConstAlphaBlend_SD_a", OpFamily::SD, GpuParamProfile::OPA0,
          GpuParamTransform::None, true, true, DstBlendOp::ConstAlphaBlendSdA },
        { "AdjustGamma", OpFamily::Filter, GpuParamProfile::GAMMA,
          GpuParamTransform::AdjustGamma, true, false, DstBlendOp::Screen },
        { "BoxBlur", OpFamily::Filter, GpuParamProfile::AREA,
          GpuParamTransform::None, true, false, DstBlendOp::Screen },
        { "UnivTransBlend_d", OpFamily::AlphaBlend, GpuParamProfile::UNIV,
          GpuParamTransform::UnivTransBlend_d, false, false,
          DstBlendOp::Screen },
        { "PsSoftLightBlend", OpFamily::Ps, GpuParamProfile::OPA0,
          GpuParamTransform::None, true, true, DstBlendOp::PsSoftLight },
        { "AlphaBlend_d", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
          GpuParamTransform::None, true, false, DstBlendOp::Screen },
        { "ConstAlphaBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
          GpuParamTransform::None, true, true, DstBlendOp::ConstAlphaBlend },
    };
    for(const auto &e : expected) {
        INFO("operator=" << e.name);
        const GpuOperatorSpec *row = FindGpuOperator(e.name);
        REQUIRE(row != nullptr);
        CHECK(row->family == e.family);
        CHECK(row->profile == e.profile);
        CHECK(row->transform == e.transform);
        CHECK(row->gpuSupported == e.supported);
        CHECK(row->hasDstBlend == e.hasBlend);
        if(e.hasBlend)
            CHECK(row->dstBlend == e.blend);
    }
}

TEST_CASE("41 destination blend ops map to unique shader opcodes",
          "[sdlgpu][operator-registry]") {
    // DstBlendOp ordinals are contiguous; names are exposed for diagnostics.
    REQUIRE(kDstBlendOpCount == 41);
    std::set<int> codes;
    for(int i = 0; i < kDstBlendOpCount; ++i) {
        const auto op = static_cast<DstBlendOp>(i);
        const int code = GpuDstBlendOpCode(op);
        INFO("op=" << GpuDstBlendOpName(op) << " code=" << code);
        CHECK(std::string(GpuDstBlendOpName(op)) != "unknown");
        CHECK(codes.insert(code).second);
        CHECK((code >= 0 && code <= 43));
    }
    CHECK(codes.size() == 41u);
    CHECK(GpuDstBlendOpCode(DstBlendOp::Screen) == 0);
    CHECK(GpuDstBlendOpCode(DstBlendOp::AlphaBlendD) == 23);
    CHECK(GpuDstBlendOpCode(DstBlendOp::ConstAlphaBlend) == 43);
}
