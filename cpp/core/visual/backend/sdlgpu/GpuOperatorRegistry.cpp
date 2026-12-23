#include "GpuOperatorRegistry.h"

#include <cstring>

namespace krkr::sdl::gpu {
    namespace {
        // 顺序与历史 kGpuMethodSchema 一致（RenderManager.cpp 注册表核对）。
        // 字段：name, family, profile, transform, gpuSupported, hasDstBlend,
        // dstBlend。
        const GpuOperatorSpec kGpuOperators[] = {
            { "ApplyColorMap", OpFamily::ColorMap, GpuParamProfile::OPA_COLOR,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "ApplyColorMap_d", OpFamily::ColorMap, GpuParamProfile::OPA_COLOR,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "ApplyColorMap_a", OpFamily::ColorMap, GpuParamProfile::OPA_COLOR,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "RemoveOpacity", OpFamily::ColorMap, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "FillARGB", OpFamily::Fill, GpuParamProfile::COLOR0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "FillColor", OpFamily::Fill, GpuParamProfile::COLOR0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "FillMask", OpFamily::Fill, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "ConstColorAlphaBlend", OpFamily::AlphaBlend,
              GpuParamProfile::COLOR_OPA1, GpuParamTransform::None, true, false,
              DstBlendOp::Screen },
            { "ConstColorAlphaBlend_d", OpFamily::AlphaBlend,
              GpuParamProfile::COLOR_OPA1, GpuParamTransform::None, true, false,
              DstBlendOp::Screen },
            { "ConstColorAlphaBlend_a", OpFamily::AlphaBlend,
              GpuParamProfile::COLOR_OPA1, GpuParamTransform::None, true, false,
              DstBlendOp::Screen },
            { "RemoveConstOpacity", OpFamily::Filter, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "Copy", OpFamily::Copy, GpuParamProfile::NONE,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "CopyColor", OpFamily::Copy, GpuParamProfile::NONE,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "CopyMask", OpFamily::Copy, GpuParamProfile::NONE,
              GpuParamTransform::None, true, true, DstBlendOp::CopyMask },
            { "CopyOpaqueImage", OpFamily::Copy, GpuParamProfile::NONE,
              GpuParamTransform::None, true, true, DstBlendOp::CopyOpaque },
            { "ConstAlphaBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true,
              DstBlendOp::ConstAlphaBlend },
            { "ConstAlphaBlend_a", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true,
              DstBlendOp::ConstAlphaBlendA },
            { "ConstAlphaBlend_d", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true,
              DstBlendOp::ConstAlphaBlendD },
            { "AdjustGamma", OpFamily::Filter, GpuParamProfile::GAMMA,
              GpuParamTransform::AdjustGamma, true, false, DstBlendOp::Screen },
            { "AdjustGamma_a", OpFamily::Filter, GpuParamProfile::GAMMA,
              GpuParamTransform::AdjustGamma, true, false, DstBlendOp::Screen },
            { "ConstAlphaBlend_SD", OpFamily::SD, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true,
              DstBlendOp::ConstAlphaBlendSd },
            { "ConstAlphaBlend_SD_a", OpFamily::SD, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true,
              DstBlendOp::ConstAlphaBlendSdA },
            { "ConstAlphaBlend_SD_d", OpFamily::SD, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true,
              DstBlendOp::ConstAlphaBlendSdD },
            { "AlphaBlend_SD", OpFamily::SD, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::AlphaBlendSd },
            { "UnivTransBlend_d", OpFamily::AlphaBlend, GpuParamProfile::UNIV,
              GpuParamTransform::UnivTransBlend_d, false, false,
              DstBlendOp::Screen },
            { "UnivTransBlend_a", OpFamily::AlphaBlend, GpuParamProfile::UNIV,
              GpuParamTransform::UnivTransBlend_a, false, false,
              DstBlendOp::Screen },
            { "UnivTransBlend", OpFamily::AlphaBlend, GpuParamProfile::UNIV,
              GpuParamTransform::UnivTransBlend, false, false,
              DstBlendOp::Screen },
            { "AlphaBlend_d", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "AlphaBlend_a", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::AlphaBlendA },
            { "PerspectiveAlphaBlend_a", OpFamily::AlphaBlend,
              GpuParamProfile::OPA0, GpuParamTransform::None, true, true,
              DstBlendOp::AlphaBlendA },
            { "AdditiveAlphaBlend_a", OpFamily::AlphaBlend,
              GpuParamProfile::OPA0, GpuParamTransform::None, true, true,
              DstBlendOp::AdditiveAlphaBlendA },
            { "AlphaToAdditiveAlpha", OpFamily::Filter, GpuParamProfile::NONE,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "AdditiveAlphaToAlpha", OpFamily::Filter, GpuParamProfile::NONE,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "DoGrayScale", OpFamily::Filter, GpuParamProfile::NONE,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "BoxBlur", OpFamily::Filter, GpuParamProfile::AREA,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "BoxBlurAlpha", OpFamily::Filter, GpuParamProfile::AREA,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "AlphaBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "AddBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "SubBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::SubBlend },
            { "MulBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::MulBlend },
            { "MulBlend_HDA", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::MulBlendHda },
            { "ColorDodgeBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true,
              DstBlendOp::ColorDodgeBlend },
            { "DarkenBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "LightenBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "ScreenBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::Screen },
            { "AdditiveAlphaBlend", OpFamily::AlphaBlend, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, false, DstBlendOp::Screen },
            { "PsAlphaBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsAlpha },
            { "PsAddBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsAdd },
            { "PsSubBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsSub },
            { "PsMulBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsMul },
            { "PsScreenBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsScreen },
            { "PsOverlayBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsOverlay },
            { "PsHardLightBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsHardLight },
            { "PsSoftLightBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsSoftLight },
            { "PsColorDodgeBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsColorDodge },
            { "PsColorDodge5Blend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsColorDodge5 },
            { "PsColorBurnBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsColorBurn },
            { "PsLightenBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsLighten },
            { "PsDarkenBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsDarken },
            { "PsDiffBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsDiff },
            { "PsDiff5Blend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsDiff5 },
            { "PsExclusionBlend", OpFamily::Ps, GpuParamProfile::OPA0,
              GpuParamTransform::None, true, true, DstBlendOp::PsExclusion },
        };

        const DstBlendOp kDstBlendOps[] = {
            DstBlendOp::Screen,
            DstBlendOp::MulBlend,
            DstBlendOp::MulBlendHda,
            DstBlendOp::SubBlend,
            DstBlendOp::ColorDodgeBlend,
            DstBlendOp::PsAlpha,
            DstBlendOp::PsAdd,
            DstBlendOp::PsSub,
            DstBlendOp::PsMul,
            DstBlendOp::PsScreen,
            DstBlendOp::PsLighten,
            DstBlendOp::PsDarken,
            DstBlendOp::PsDiff,
            DstBlendOp::PsSoftLight,
            DstBlendOp::PsColorDodge,
            DstBlendOp::PsColorBurn,
            DstBlendOp::PsOverlay,
            DstBlendOp::PsHardLight,
            DstBlendOp::PsColorDodge5,
            DstBlendOp::PsDiff5,
            DstBlendOp::PsExclusion,
            DstBlendOp::CopyOpaque,
            DstBlendOp::CopyMask,
            DstBlendOp::ConstAlphaBlendD,
            DstBlendOp::ConstAlphaBlendA,
            DstBlendOp::ConstAlphaBlendSd,
            DstBlendOp::ConstAlphaBlendSdA,
            DstBlendOp::ConstAlphaBlendSdD,
            DstBlendOp::AlphaBlendSd,
            DstBlendOp::AlphaBlendA,
            DstBlendOp::AdditiveAlphaBlendA,
            DstBlendOp::ConstColorAlphaBlend,
            DstBlendOp::ConstColorAlphaBlendD,
            DstBlendOp::ConstColorAlphaBlendA,
            DstBlendOp::AlphaBlend,
            DstBlendOp::AdditiveAlphaBlend,
            DstBlendOp::AlphaBlendD,
            DstBlendOp::AddBlendOpa,
            DstBlendOp::DarkenBlendOpa,
            DstBlendOp::LightenBlendOpa,
            DstBlendOp::ConstAlphaBlend,
        };
        static_assert(sizeof(kDstBlendOps) / sizeof(kDstBlendOps[0]) ==
                          kDstBlendOpCount,
                      "DstBlendOp count drifted from the shader opcode set");

        const char *const kDstBlendOpNames[] = {
            "Screen",
            "MulBlend",
            "MulBlendHda",
            "SubBlend",
            "ColorDodgeBlend",
            "PsAlpha",
            "PsAdd",
            "PsSub",
            "PsMul",
            "PsScreen",
            "PsLighten",
            "PsDarken",
            "PsDiff",
            "PsSoftLight",
            "PsColorDodge",
            "PsColorBurn",
            "PsOverlay",
            "PsHardLight",
            "PsColorDodge5",
            "PsDiff5",
            "PsExclusion",
            "CopyOpaque",
            "CopyMask",
            "ConstAlphaBlendD",
            "ConstAlphaBlendA",
            "ConstAlphaBlendSd",
            "ConstAlphaBlendSdA",
            "ConstAlphaBlendSdD",
            "AlphaBlendSd",
            "AlphaBlendA",
            "AdditiveAlphaBlendA",
            "ConstColorAlphaBlend",
            "ConstColorAlphaBlendD",
            "ConstColorAlphaBlendA",
            "AlphaBlend",
            "AdditiveAlphaBlend",
            "AlphaBlendD",
            "AddBlendOpa",
            "DarkenBlendOpa",
            "LightenBlendOpa",
            "ConstAlphaBlend",
        };
        static_assert(sizeof(kDstBlendOpNames) / sizeof(kDstBlendOpNames[0]) ==
                          kDstBlendOpCount,
                      "DstBlendOp name table drifted");
    } // namespace

    std::size_t GpuOperatorCount() {
        return sizeof(kGpuOperators) / sizeof(kGpuOperators[0]);
    }

    const GpuOperatorSpec *GpuOperatorTable() { return kGpuOperators; }

    const GpuOperatorSpec *FindGpuOperator(const char *name) {
        if(!name)
            return nullptr;
        for(const GpuOperatorSpec &row : kGpuOperators) {
            if(std::strcmp(row.name, name) == 0)
                return &row;
        }
        return nullptr;
    }

    const GpuOperatorSpec *FindGpuOperator(const std::string &name) {
        return FindGpuOperator(name.c_str());
    }

    OpFamily GpuFamilyForOperator(const std::string &name, bool warpPath) {
        if(warpPath)
            return OpFamily::Warp;
        if(const GpuOperatorSpec *row = FindGpuOperator(name))
            return row->family;
        // 未登记名字保持历史默认（混合未接管），不新造族。
        return OpFamily::AlphaBlend;
    }

    bool GpuDstBlendForOperator(const std::string &name, DstBlendOp &op) {
        const GpuOperatorSpec *row = FindGpuOperator(name);
        if(!row || !row->hasDstBlend)
            return false;
        op = row->dstBlend;
        return true;
    }

    bool GpuOperatorSupported(const std::string &name) {
        const GpuOperatorSpec *row = FindGpuOperator(name);
        return row && row->gpuSupported;
    }

    bool GpuOperatorNeedsBlendParams(const std::string &name) {
        const GpuOperatorSpec *row = FindGpuOperator(name);
        if(row && row->hasDstBlend)
            return true;
        return name == "AlphaBlend" || name == "AdditiveAlphaBlend";
    }

    int GpuDstBlendOpCode(DstBlendOp op) {
        switch(op) {
            case DstBlendOp::Screen:
                return 0;
            case DstBlendOp::MulBlend:
                return 1;
            case DstBlendOp::MulBlendHda:
                return 2;
            case DstBlendOp::SubBlend:
                return 19;
            case DstBlendOp::ColorDodgeBlend:
                return 20;
            case DstBlendOp::PsAlpha:
                return 3;
            case DstBlendOp::PsAdd:
                return 4;
            case DstBlendOp::PsSub:
                return 5;
            case DstBlendOp::PsMul:
                return 6;
            case DstBlendOp::PsScreen:
                return 7;
            case DstBlendOp::PsLighten:
                return 8;
            case DstBlendOp::PsDarken:
                return 9;
            case DstBlendOp::PsDiff:
                return 10;
            case DstBlendOp::PsSoftLight:
                return 11;
            case DstBlendOp::PsColorDodge:
                return 12;
            case DstBlendOp::PsColorBurn:
                return 13;
            case DstBlendOp::PsOverlay:
                return 14;
            case DstBlendOp::PsHardLight:
                return 15;
            case DstBlendOp::PsColorDodge5:
                return 16;
            case DstBlendOp::PsDiff5:
                return 17;
            case DstBlendOp::PsExclusion:
                return 18;
            case DstBlendOp::CopyOpaque:
                return 21;
            case DstBlendOp::CopyMask:
                return 22;
            case DstBlendOp::ConstAlphaBlendD:
                return 25;
            case DstBlendOp::ConstAlphaBlendA:
                return 26;
            case DstBlendOp::ConstAlphaBlendSd:
                return 27;
            case DstBlendOp::ConstAlphaBlendSdA:
                return 28;
            case DstBlendOp::ConstAlphaBlendSdD:
                return 29;
            case DstBlendOp::AlphaBlendSd:
                return 30;
            case DstBlendOp::AlphaBlendA:
                return 31;
            case DstBlendOp::AdditiveAlphaBlendA:
                return 32;
            case DstBlendOp::ConstColorAlphaBlend:
                return 33;
            case DstBlendOp::ConstColorAlphaBlendD:
                return 34;
            case DstBlendOp::ConstColorAlphaBlendA:
                return 35;
            case DstBlendOp::AlphaBlend:
                return 36;
            case DstBlendOp::AdditiveAlphaBlend:
                return 37;
            case DstBlendOp::AlphaBlendD:
                return 23;
            case DstBlendOp::AddBlendOpa:
                return 40;
            case DstBlendOp::DarkenBlendOpa:
                return 41;
            case DstBlendOp::LightenBlendOpa:
                return 42;
            case DstBlendOp::ConstAlphaBlend:
                return 43;
        }
        return 0;
    }

    const char *GpuDstBlendOpName(DstBlendOp op) {
        const int index = static_cast<int>(op);
        return index >= 0 && index < kDstBlendOpCount ? kDstBlendOpNames[index]
                                                      : "unknown";
    }
} // namespace krkr::sdl::gpu
