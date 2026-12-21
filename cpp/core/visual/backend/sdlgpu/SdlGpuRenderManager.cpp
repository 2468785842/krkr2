#include "SdlGpuRenderManager.h"

#include "RenderManager.h"

#include "ComplexRect.h"

#include "CpuTexture2D.h"
#include "EnvSwitch.h"
#include "Krkr2Profile.h"
#include "SdlGpu.h"
#include "RenderHost.h"
#include "imageops/ImageOps.h"
// tTVPGLGammaAdjustTempData：AdjustGamma* 的定点表按软件生成的原样上传。
#include "tvpgl.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <array>
#include <stdexcept>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace krkr::sdl::gpu {
    namespace {
        // GPU 唯一后端下的拒绝分类统计：几何/缩放四类 + 颜色/透明度/翻转
        // 三类 + Area 缩放一类（G3 之后它只在"Area 缩放的 GPU 重采样失败"时
        // 增长，正常为 0）+ 通用转场三类（switch 路径、_d/_a 变体、参数
        // 取不到）+ 设备/别名两类（t27/t30）。
        //
        // 只在"决定回退"的路径上记账：一次计数 + 按方法名指针去重（方法名
        // 是 iTVPRenderMethod::Name，进程内地址稳定，用指针集合避免每次
        // 比较/分配字符串），首次命中才格式化一行日志。热路径（成功接管）
        // 完全不碰这里。
        enum class FallbackKind : int {
            Scale = 0, // 源与目标尺寸不匹配（需要缩放）
            NotHybrid, // 目标/源纹理不是 HybridTexture
            MissingOver, // SD 方法拿不到 over 纹理（textures.size()!=2）
            Geometry, // MakeBlendRegion 的其他几何拒绝
            NoColor, // 取不到 color 参数
            NoOpacity, // 取不到 opacity 参数
            Flip, // 倒置 rect（翻转）
            AreaScale, // StretchType=1（Area）的缩放被 GPU 拒绝（G3 已接管，
                       // 正常情况下为 0）
            TransSwitch, // UnivTransBlend 的 vague < 512：switch 阈值分支
            TransVariant, // UnivTransBlend_d/_a：alpha 语义不同，只做 _c
            TransParam, // 取不到 UnivTransBlend 的 vague/BlendTable 参数
            FreeGeom, // 任意几何（三角形/透视）的 GPU 顶点绘制拒绝
            WarpAlpha, // 未启用非预乘 AlphaBlend 的两趟绘制
            BlendColorDropped, // 带 color/alpha_threshold
                               // 的一笔无法接管：软件侧
                               // 不认识这两个参数，回退会静默丢参数
            StencilUnavailable, // BeginStencil 拿不到模板附件（或尺寸未知）：
                                // 带模板的绘制不能装作有模板
            Device, // t27：GPU 设备/上传/快照/提交失败（不是几何或参数拒绝，
                    // 不能落到 kind=unspecified）
            Alias, // t30：SD 混合 dst==src1（读写的同一张纹理，需要额外源快照）
                   // 暂不支持，显式拒绝
            KindCount
        };
        static constexpr int kFallbackKindCount =
            static_cast<int>(FallbackKind::KindCount);

        const char *FallbackKindName(FallbackKind kind) {
            switch(kind) {
                case FallbackKind::Scale:
                    return "scale";
                case FallbackKind::NotHybrid:
                    return "notHybrid";
                case FallbackKind::MissingOver:
                    return "missingOver";
                case FallbackKind::Geometry:
                    return "geometry";
                case FallbackKind::NoColor:
                    return "noColor";
                case FallbackKind::NoOpacity:
                    return "noOpacity";
                case FallbackKind::Flip:
                    return "flip";
                case FallbackKind::AreaScale:
                    return "areaScale";
                case FallbackKind::TransSwitch:
                    return "transSwitch";
                case FallbackKind::TransVariant:
                    return "transVariant";
                case FallbackKind::TransParam:
                    return "transParam";
                case FallbackKind::FreeGeom:
                    return "freeGeom";
                case FallbackKind::WarpAlpha:
                    return "warpAlpha";
                case FallbackKind::BlendColorDropped:
                    return "blendColorDropped";
                case FallbackKind::StencilUnavailable:
                    return "stencilUnavailable";
                case FallbackKind::Device:
                    return "device";
                case FallbackKind::Alias:
                    return "alias";
                default:
                    return "?";
            }
        }
        const char *FallbackKindReason(FallbackKind kind) {
            switch(kind) {
                case FallbackKind::Scale:
                    return "源与目标尺寸不匹配（需要缩放）";
                case FallbackKind::NotHybrid:
                    return "目标或源纹理不是 HybridTexture";
                case FallbackKind::MissingOver:
                    return "SD 方法缺 over 纹理";
                case FallbackKind::Geometry:
                    return "几何条件不满足";
                case FallbackKind::NoColor:
                    return "取不到 color 参数，按软件路径";
                case FallbackKind::NoOpacity:
                    return "取不到 opacity 参数，按软件路径";
                case FallbackKind::Flip:
                    return "翻转绘制交给软件";
                case FallbackKind::AreaScale:
                    return "Area 缩放的 GPU 重采样失败，交回软件";
                case FallbackKind::TransSwitch:
                    return "通用转场的 vague < 512（switch 阈值分支）本轮仍走"
                           "软件";
                case FallbackKind::TransVariant:
                    return "UnivTransBlend_d/_a 的 alpha 语义不同，本轮只接管"
                           " UnivTransBlend";
                case FallbackKind::TransParam:
                    return "取不到通用转场的 vague/BlendTable 参数，按软件路径";
                case FallbackKind::FreeGeom:
                    return "任意几何（三角形/透视四边形）的 GPU 顶点绘制拒绝，"
                           "交回软件";
                case FallbackKind::WarpAlpha:
                    return "任意几何上的非预乘 AlphaBlend 需开启 "
                           "KRKR2_GPU_WARP_ALPHA";
                case FallbackKind::BlendColorDropped:
                    return "带 color/alpha_threshold 的一笔被拒：软件侧不认识"
                           "这两个参数，回退会丢参数（画面与带颜色的期望不同）";

                case FallbackKind::StencilUnavailable:
                    return "模板能力不可用（拿不到深度/模板附件或尺寸未知）："
                           "带模板的绘制不能装作有模板";
                case FallbackKind::Device:
                    return "GPU 设备操作失败（上传/快照/提交），不能接管";
                case FallbackKind::Alias:
                    return "SD 混合的 dst 与 src1 "
                           "是同一张纹理（需要额外源快照），"
                           "暂不支持";
                default:
                    return "未知原因";
            }
        }

        struct FallbackStats {
            long long counts[kFallbackKindCount] = {};
            // t8：真正走了 CPU 合成的次数（含严格模式被拒绝的次数）。与上面的
            // counts 的区别：counts 记的是"某个 Try* 拒绝了这一笔"，可能被别
            // 的 Try* 接管；compose 只在**确实要调软件管理器合成**时 +1。
            long long compositionTotal = 0;
            // 最近一条 CPU 合成记录（单测/诊断只读）。
            std::string compositionMethod;
            std::string compositionKind;
            int compositionRect[4] = { 0, 0, 0, 0 };
            // 按方法名**按值**去重并计数（原注释见下）。
            // 按方法名**按值**去重并计数。
            //
            // 曾经用 `std::map<const std::string *, long long>`（靠 Name 是
            // iTVPRenderMethod 的成员、地址稳定），但那个形状有内存安全陷阱：
            // NoteFallback 接受 const std::string&，任何传**字面量或临时值**的
            // 调用者都会把临时对象的地址存进来，退出时打印汇总就 use-after-free
            // （t10 实测：只在 atexit 打印 `… methods:` 时崩，随机种子顺序下才
            // 复现，正常跑完全部用例都不报错）。回退路径本来就不在热路径上，
            // 按值存一张 map 的代价可以忽略，换来"传什么都不会悬垂"。
            std::map<std::string, long long> methods[kFallbackKindCount];
        };
        FallbackStats &Fallbacks() {
            // 永不析构：退出汇总在 atexit 里读它。
            static FallbackStats *stats = new FallbackStats;
            return *stats;
        }

        void ArmFallbackSummary(); // 定义在文件后面（注册 atexit 汇总）


        // ---- t40：接管预判（WillTakeOver）的查询上下文 ----
        //
        // 预判**复用同一条派发路径**：把线程局部标记置上后照常跑 OperateRect，
        // 差别只有两处——(a) 每个 Try* 在真正调用 Device 之前就 return true（不
        // 落笔、不改状态）；(b) NoteFallback 只把类别记进这里，不计数、不打印。
        // 因此预判与真实行为用同一套前置条件，不会出现两套规则漂移。
        struct QueryState {
            bool active = false;
            bool taken = false;
            FallbackKind kind = FallbackKind::KindCount; // KindCount = 未记录
            std::string name;
        };
        QueryState &Query() {
            static thread_local QueryState state;
            return state;
        }

        // 每一笔 Operate* 开始时清空；Try* 拒绝时由 NoteFallback 记录，CPU 合成
        // 出口用它给出"为什么这一笔没被接管"。
        thread_local FallbackKind gLastRefusedKind = FallbackKind::KindCount;
        thread_local std::string gLastRefusedMethod;

        // t8：CPU 合成出口的统一处理。
        //   * 默认：计数 + 每个 (类别, 方法名) 首次打印一行（带矩形与原因），
        //     不再"静默走软件"；
        //   * KRKR2_GPU_STRICT=1：打印 [gpu-strict] 并抛错，让未接管算子成为
        //     显式失败（像素不会被 CPU 合成悄悄补齐）。
        // t14a：CPU 合成出口已关闭。三处出口统一走这里：
        //   * 预判（Query().active）只把类别记进
        //   Query()，不计数/不打印/不抛错；
        //   * 真实绘制打印五要素（method/kind/rect/site/reason）并抛
        //     std::runtime_error——未接管算子从此是显式失败，没有任何"可放开的
        //     CPU 合成模式"（旧 KRKR2_GPU_STRICT 开关的语义成为唯一行为）。
        // 计数与最近一条记录保留：SoftwareCompositionCount() 现在统计的是**被
        // 拒绝的 CPU 合成请求**，便于断言"回退为 0"。
        bool CpuCompositionRefusedProbe(iTVPRenderMethod *method) {
            if(!Query().active)
                return false;
            if(Query().kind == FallbackKind::KindCount) {
                Query().kind = gLastRefusedKind == FallbackKind::KindCount
                    ? FallbackKind::FreeGeom
                    : gLastRefusedKind;
            }
            if(Query().name.empty() && method)
                Query().name = method->GetName();
            return true;
        }

        // 与 GpuRenderManager::ClassifyOpFamily 同一份分类（那是 static
        // 成员， 自由函数这里需要一份等价实现；两处必须一致）。
        krkr::sdl::gpu::OpFamily
        ClassifyCompositionFamily(const std::string &name, bool warpPath) {
            using krkr::sdl::gpu::OpFamily;
            if(warpPath)
                return OpFamily::Warp;
            if(name.rfind("Ps", 0) == 0)
                return OpFamily::Ps;
            if(name == "FillARGB" || name == "FillColor" || name == "FillMask")
                return OpFamily::Fill;
            if(name == "Copy" || name == "CopyColor" || name == "CopyMask" ||
               name == "CopyOpaqueImage")
                return OpFamily::Copy;
            if(name.find("_SD") != std::string::npos)
                return OpFamily::SD;
            if(name == "ApplyColorMap" || name == "ApplyColorMap_d" ||
               name == "ApplyColorMap_a" || name == "RemoveOpacity")
                return OpFamily::ColorMap;
            if(name == "DoGrayScale" || name == "AdjustGamma" ||
               name == "AdjustGamma_a" || name == "AlphaToAdditiveAlpha" ||
               name == "AdditiveAlphaToAlpha" || name == "RemoveConstOpacity" ||
               name == "BoxBlur" || name == "BoxBlurAlpha")
                return OpFamily::Filter;
            return OpFamily::AlphaBlend;
        }

        [[noreturn]] void RefuseCpuComposition(iTVPRenderMethod *method,
                                               const tTVPRect &rect,
                                               const char *site) {
            FallbackStats &stats = Fallbacks();
            ++stats.compositionTotal;
            ArmFallbackSummary();
            const std::string name =
                method ? std::string(method->GetName()) : std::string("?");
            const FallbackKind kind = gLastRefusedKind;
            const char *kindName = kind == FallbackKind::KindCount
                ? "unspecified"
                : FallbackKindName(kind);
            const char *reason = kind == FallbackKind::KindCount
                ? "GPU take-over paths declined without recording a class"
                : FallbackKindReason(kind);
            krkr::sdl::gpu::NoteFallbackFamilyHit(ClassifyCompositionFamily(
                name, std::strcmp(site, "OperateRect") != 0));
            stats.compositionMethod = name;
            stats.compositionKind = kindName;
            stats.compositionRect[0] = static_cast<int>(rect.left);
            stats.compositionRect[1] = static_cast<int>(rect.top);
            stats.compositionRect[2] = static_cast<int>(rect.right);
            stats.compositionRect[3] = static_cast<int>(rect.bottom);
            std::fprintf(stderr,
                         "[gpu] refusing CPU composition: method=%s kind=%s "
                         "rect=(%d,%d,%d,%d) site=%s reason=%s\n",
                         name.c_str(), kindName, stats.compositionRect[0],
                         stats.compositionRect[1], stats.compositionRect[2],
                         stats.compositionRect[3], site, reason);
            throw std::runtime_error(
                std::string("GPU backend: refusing CPU composition for "
                            "method=") +
                name + " kind=" + std::string(kindName) + " rect=(" +
                std::to_string(stats.compositionRect[0]) + "," +
                std::to_string(stats.compositionRect[1]) + "," +
                std::to_string(stats.compositionRect[2]) + "," +
                std::to_string(stats.compositionRect[3]) + ") site=" + site +
                " reason=" + reason);
        }

        void PrintFallbackSummary() {
            FallbackStats &stats = Fallbacks();
            long long total = 0;
            for(int i = 0; i < kFallbackKindCount; ++i)
                total += stats.counts[i];
            std::fprintf(stderr,
                         "[gpu-fallback] summary total=%lld compose=%lld",
                         total, stats.compositionTotal);
            for(int i = 0; i < kFallbackKindCount; ++i) {
                const auto kind = static_cast<FallbackKind>(i);
                if(stats.counts[i] == 0 && stats.methods[i].empty())
                    continue;
                std::fprintf(stderr, " %s=%lld", FallbackKindName(kind),
                             stats.counts[i]);
            }
            std::fprintf(stderr, "\n");
            for(int i = 0; i < kFallbackKindCount; ++i) {
                const auto kind = static_cast<FallbackKind>(i);
                if(stats.methods[i].empty())
                    continue;
                std::fprintf(stderr, "[gpu-fallback] %s methods:",
                             FallbackKindName(kind));
                for(const auto &entry : stats.methods[i])
                    std::fprintf(stderr, " %s=%lld", entry.first.c_str(),
                                 entry.second);
                std::fprintf(stderr, "\n");
            }
        }

        void ArmFallbackSummary() {
            static bool armed = false;
            if(armed)
                return;
            armed = true;
            std::atexit(&PrintFallbackSummary);
        }

        // 记一次回退。首次命中（同类同方法）才格式化日志，其余只有计数
        // 与一次指针比较。汇总在进程退出时由 atexit 打印。
        // 与 RenderManager.cpp 的 isDoubleEqual 同一口径（1e-3 容差），
        // 用来判定四边形是否退化成轴对齐矩形。
        bool IsDoubleEqual(double a, double b) {
            a -= b;
            if(a < 0)
                a = -a;
            return a < 0.001;
        }

        // G4 顶点绘制的笔数（每个四边形一笔）。同样永不析构、进程内单调。
        long long &WarpDraws() {
            static long long count = 0;
            return count;
        }

        // 已在 GPU 上完成权重重采样的绘制次数。永不析构的静态量（与回退统计
        // 同一口径），进程内单调递增；单测用它确认这条路真的跑过。
        long long &ResampleDraws() {
            static long long count = 0;
            return count;
        }

        // 已在 GPU 上完成的 8bit 覆盖率（ApplyColorMap 族 / RemoveOpacity）合成
        // 次数。与 WarpDraws 同理：单测用它区分"真的接管了"与"其实两边都走了
        // 软件"——只比像素的话，回退软件也会相等。
        long long &ColorMapDraws() {
            static long long count = 0;
            return count;
        }

        // 已经在 GPU 上接管过、并打过一次性「[gpu] 接管 <方法>」日志的方法名。
        // 与日志同源：只要接管成功就记一次，验收和单测据此确认某个名字真的
        // 接了线，而不是静默回退软件。进程内只增不清。
        std::set<std::string> &TakenOver() {
            static std::set<std::string> *names = new std::set<std::string>;
            return *names;
        }
        void NoteTakeover(const std::string &name) { TakenOver().insert(name); }

        // 本次进程里 hardware 管理器建立时的 KRKR2_GPU_COPY 状态。1:1 绘制
        // 是否会被接管由它决定，单测据此判断"接管断言"是否适用（聚合运行下
        // 管理器可能是在开关被别的用例改过之后才构造的）。
        bool &CopyTakeover() {
            static bool enabled = false;
            return enabled;
        }

        // name 会被**按值**存进统计表，所以传字面量/临时值都安全（曾经按

        // name 会被**按值**存进统计表，所以传字面量/临时值都安全（曾经按
        // 指针存，传字面量会在退出打印汇总时 use-after-free）。
        void NoteFallback(FallbackKind kind, const std::string &name) {
            if(Query().active) {
                // 预判：只记录"会走哪个回退类别"，不计数——否则预判本身会污染
                // [gpu-fallback] 汇总。
                if(Query().kind == FallbackKind::KindCount) {
                    Query().kind = kind;
                    Query().name = name;
                }
                return;
            }
            gLastRefusedKind = kind;
            gLastRefusedMethod = name;
            FallbackStats &stats = Fallbacks();
            ArmFallbackSummary();
            const int i = static_cast<int>(kind);
            ++stats.counts[i];
            auto it = stats.methods[i].find(name);
            if(it == stats.methods[i].end()) {
                stats.methods[i].emplace(name, 1);
                std::fprintf(stderr, "[gpu] 回退 %s：%s\n", name.c_str(),
                             FallbackKindReason(kind));
            } else {
                ++it->second;
            }
        }

        // t27：设备类失败的统一记录——类别为 device（不再落到 unspecified），
        // 并按方法名首次打印设备 LastError 便于定位（[gpu] 回退 行只有类别
        // 原因，不含具体设备错误文本）。
        void ReportDeviceFallback(const std::string &name,
                                  const std::string &detail) {
            NoteFallback(FallbackKind::Device, name);
            if(Query().active)
                return;
            static std::set<std::string> detailed;
            if(detailed.insert(name).second)
                std::fprintf(stderr, "[gpu] 设备失败 %s：%s\n", name.c_str(),
                             detail.empty() ? "unknown device error"
                                            : detail.c_str());
        }

        // ---- G7b 前置：Alpha*/Ps* 混合的可选参数 color / alpha_threshold ----
        //
        // 全仓库没有 *_color* / *_AlphaTest 方法名的软件实现，所以不注册新名字
        // （2026-12-12-motionplayer-render-manager-migration.md 的已定决策
        // 2）： 给现有走双采样混合的方法对象挂两个**可选参数**，插件按
        // EnumParameterID("color")/("alpha_threshold") 是否 >= 0 判断这一笔能否
        // 带颜色参数，不再看 IsSoftware()。
        //
        // 既有取值（opacity、以及 ConstColorAlphaBlend 之类本来就有的 color
        // 参数）由 GpuRenderMethod/GpuMethodPrototype 自持，不受这两个可选参数
        // 影响。
        constexpr int kBlendColorParamId = 0x474B0001; // 'GK'+1
        constexpr int kAlphaThresholdParamId = 0x474B0002;

        // t11：GPU 管理器自持的渲染方法对象与参数存储。
        //
        // 与旧 BlendParamsMethod 的差别：
        //   * 所有方法都包一层 GpuRenderMethod（旧实现只有走双采样混合的
        //     家族才包），参数**值**由本对象持有；
        //   * 结构（哪些参数存在、id 是多少）由 GPU 侧 schema 回答
        //     （GpuMethodPrototype，t18），与软件方法类逐名一致：引擎多处
        //     `static int id = method->EnumParameterID(...)` 会把 id 跨方法
        //     对象缓存，id 不一致会让回退/接管两边对不上；
        //   * 参数值写入时同时镜像给原型（GpuMethodPrototype）：AdjustGamma
        //     的定点表、UnivTrans 的混合表等变换由原型完成，查询拿到转换后的
        //     值；color/alpha_threshold 是 GPU 专有参数，按旧语义不镜像。
        //   * 管理器级参数（StretchType）不再委托软件管理器，见
        //     GpuRenderManager 的 ManagerParamId。

        // ---- t18：GPU 侧方法原型/参数 schema ----
        //
        // 软件管理器的 tTVPRenderMethod_* 类同时回答两件事：方法结构（哪些参数
        // 存在、id 是多少）与参数值（含 AdjustGamma 的定点表、UnivTrans 的
        // 混合表等变换）。t18 把这两件事搬到 GPU 侧：下面这张表按
        // RenderManager.cpp 的注册表（42 处 RegisterRenderMethod + 25 处
        // REGISER_BLEND_4，去重后 62 个名字）逐名列出 profile/transform，
        // GpuMethodPrototype 按软件方法类的语义自持参数值，不再向软件管理器
        // 取原型。
        //
        // id 必须逐类与软件实现一致：引擎多处 `static int id =
        // method->EnumParameterID(...)` 会把 id 跨方法对象缓存（t12 的
        // StretchType 镜像问题就是同一类陷阱）。
        enum class GpuParamProfile {
            NONE, // 无参数：Copy/CopyColor/CopyMask/DirectCopy/ConstAlphaBlend_SD*
            OPA0, // opacity=0：RemoveOpacity/FillMask/RemoveConstOpacity/Blt
                  // 全族
            COLOR0, // color=0：FillARGB/FillColor
            COLOR_OPA1, // color=0、opacity=1：ConstColorAlphaBlend 全族
            OPA_COLOR, // opacity=0、color=1：ApplyColorMap 全族
            UNIV, // phase=0、vague=1、blendTable=2：UnivTransBlend 全族
            GAMMA, // gammaAdjustData=0：AdjustGamma 全族
            AREA, // area_left/top/right/bottom=0..3：BoxBlur 全族
        };
        enum class GpuParamTransform {
            None,
            AdjustGamma, // SetParameterPtr 走 TVPInitGammaAdjustTempData
            UnivTransBlend, // phase 写入时 TVPInitUnivTransBlendTable*
            UnivTransBlend_d,
            UnivTransBlend_a,
        };
        struct GpuMethodSchemaRow {
            const char *name;
            GpuParamProfile profile;
            GpuParamTransform transform;
        };
        const GpuMethodSchemaRow kGpuMethodSchema[] = {
            { "ApplyColorMap", GpuParamProfile::OPA_COLOR,
              GpuParamTransform::None },
            { "ApplyColorMap_d", GpuParamProfile::OPA_COLOR,
              GpuParamTransform::None },
            { "ApplyColorMap_a", GpuParamProfile::OPA_COLOR,
              GpuParamTransform::None },
            { "RemoveOpacity", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "FillARGB", GpuParamProfile::COLOR0, GpuParamTransform::None },
            { "FillColor", GpuParamProfile::COLOR0, GpuParamTransform::None },
            { "FillMask", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "ConstColorAlphaBlend", GpuParamProfile::COLOR_OPA1,
              GpuParamTransform::None },
            { "ConstColorAlphaBlend_d", GpuParamProfile::COLOR_OPA1,
              GpuParamTransform::None },
            { "ConstColorAlphaBlend_a", GpuParamProfile::COLOR_OPA1,
              GpuParamTransform::None },
            { "RemoveConstOpacity", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "Copy", GpuParamProfile::NONE, GpuParamTransform::None },
            { "CopyColor", GpuParamProfile::NONE, GpuParamTransform::None },
            { "CopyMask", GpuParamProfile::NONE, GpuParamTransform::None },
            { "CopyOpaqueImage", GpuParamProfile::NONE,
              GpuParamTransform::None },
            { "ConstAlphaBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "ConstAlphaBlend_a", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "ConstAlphaBlend_d", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "AdjustGamma", GpuParamProfile::GAMMA,
              GpuParamTransform::AdjustGamma },
            { "AdjustGamma_a", GpuParamProfile::GAMMA,
              GpuParamTransform::AdjustGamma },
            { "ConstAlphaBlend_SD", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "ConstAlphaBlend_SD_a", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "ConstAlphaBlend_SD_d", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "AlphaBlend_SD", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "UnivTransBlend_d", GpuParamProfile::UNIV,
              GpuParamTransform::UnivTransBlend_d },
            { "UnivTransBlend_a", GpuParamProfile::UNIV,
              GpuParamTransform::UnivTransBlend_a },
            { "UnivTransBlend", GpuParamProfile::UNIV,
              GpuParamTransform::UnivTransBlend },
            { "AlphaBlend_d", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "AlphaBlend_a", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PerspectiveAlphaBlend_a", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "AdditiveAlphaBlend_a", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "AlphaToAdditiveAlpha", GpuParamProfile::NONE,
              GpuParamTransform::None },
            { "AdditiveAlphaToAlpha", GpuParamProfile::NONE,
              GpuParamTransform::None },
            { "DoGrayScale", GpuParamProfile::NONE, GpuParamTransform::None },
            { "BoxBlur", GpuParamProfile::AREA, GpuParamTransform::None },
            { "BoxBlurAlpha", GpuParamProfile::AREA, GpuParamTransform::None },
            { "AlphaBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "AddBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "SubBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "MulBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "MulBlend_HDA", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "ColorDodgeBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "DarkenBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "LightenBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "ScreenBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "AdditiveAlphaBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsAlphaBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsAddBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsSubBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsMulBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsScreenBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsOverlayBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsHardLightBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsSoftLightBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsColorDodgeBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsColorDodge5Blend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsColorBurnBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsLightenBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
            { "PsDarkenBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsDiffBlend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsDiff5Blend", GpuParamProfile::OPA0, GpuParamTransform::None },
            { "PsExclusionBlend", GpuParamProfile::OPA0,
              GpuParamTransform::None },
        };

        const GpuMethodSchemaRow *FindMethodSchema(const char *name) {
            if(!name)
                return nullptr;
            for(const GpuMethodSchemaRow &row : kGpuMethodSchema) {
                if(std::strcmp(row.name, name) == 0)
                    return &row;
            }
            return nullptr;
        }

        // 软件方法原型的 GPU 侧替代：只有结构（EnumParameterID）与参数值，
        // 不再持有软件方法对象。参数语义逐类对齐 RenderManager.cpp：
        //   * opa/color 的默认值与"忽略 id 写入"的行为同 tTVPRenderMethod_*；
        //   * AdjustGamma 在 SetParameterPtr 时生成定点表，查询返回转换后的表；
        //   * UnivTransBlend 的 blendTable 由 phase 写入时按 transform 选表函数
        //     生成（vague 不重算，与软件一致），查询返回该表。
        class GpuMethodPrototype final : public iTVPRenderMethod {
        public:
            explicit GpuMethodPrototype(const GpuMethodSchemaRow *row) :
                profile(row->profile), transform(row->transform) {
                SetName(row->name);
            }

            int EnumParameterID(const char *name) override {
                if(!name)
                    return -1;
                switch(profile) {
                    case GpuParamProfile::NONE:
                        return -1;
                    case GpuParamProfile::OPA0:
                        return std::strcmp(name, "opacity") == 0 ? 0 : -1;
                    case GpuParamProfile::COLOR0:
                        return std::strcmp(name, "color") == 0 ? 0 : -1;
                    case GpuParamProfile::COLOR_OPA1:
                        if(std::strcmp(name, "color") == 0)
                            return 0;
                        if(std::strcmp(name, "opacity") == 0)
                            return 1;
                        return -1;
                    case GpuParamProfile::OPA_COLOR:
                        if(std::strcmp(name, "opacity") == 0)
                            return 0;
                        if(std::strcmp(name, "color") == 0)
                            return 1;
                        return -1;
                    case GpuParamProfile::UNIV:
                        if(std::strcmp(name, "phase") == 0)
                            return 0;
                        if(std::strcmp(name, "vague") == 0)
                            return 1;
                        if(std::strcmp(name, "blendTable") == 0)
                            return 2;
                        return -1;
                    case GpuParamProfile::GAMMA:
                        return std::strcmp(name, "gammaAdjustData") == 0 ? 0
                                                                         : -1;
                    case GpuParamProfile::AREA:
                        if(std::strcmp(name, "area_left") == 0)
                            return 0;
                        if(std::strcmp(name, "area_top") == 0)
                            return 1;
                        if(std::strcmp(name, "area_right") == 0)
                            return 2;
                        if(std::strcmp(name, "area_bottom") == 0)
                            return 3;
                        return -1;
                }
                return -1;
            }

            void SetParameterOpa(int id, int value) override {
                if(OpacityId() >= 0)
                    opa = value;
                else
                    ints[id] = value;
            }
            bool QueryParameterOpa(int id, int &value) override {
                if(id != OpacityId())
                    return false;
                value = opa;
                return true;
            }
            void SetParameterColor4B(int id, unsigned int clr) override {
                if(ColorId() >= 0)
                    color = clr;
            }
            bool QueryParameterColor4B(int id, unsigned int &clr) override {
                if(id != ColorId())
                    return false;
                clr = color;
                return true;
            }
            void SetParameterInt(int id, int value) override {
                if(profile == GpuParamProfile::UNIV) {
                    if(id == 0) {
                        phase = value;
                        InitUnivTransTable();
                    } else if(id == 1) {
                        vague = value;
                    }
                    return;
                }
                if(profile == GpuParamProfile::AREA) {
                    switch(id) {
                        case 0:
                            areaLeft = value;
                            return;
                        case 1:
                            areaTop = value;
                            return;
                        case 2:
                            areaRight = value;
                            return;
                        case 3:
                            areaBottom = value;
                            return;
                        default:
                            return;
                    }
                }
                ints[id] = value;
            }
            bool QueryParameterInt(int id, int &value) override {
                if(profile == GpuParamProfile::UNIV) {
                    if(id == 0) {
                        value = phase;
                        return true;
                    }
                    if(id == 1) {
                        value = vague;
                        return true;
                    }
                    return false;
                }
                if(profile == GpuParamProfile::AREA) {
                    switch(id) {
                        case 0:
                            value = areaLeft;
                            return true;
                        case 1:
                            value = areaTop;
                            return true;
                        case 2:
                            value = areaRight;
                            return true;
                        case 3:
                            value = areaBottom;
                            return true;
                        default:
                            return false;
                    }
                }
                const auto it = ints.find(id);
                if(it == ints.end())
                    return false;
                value = it->second;
                return true;
            }
            void SetParameterPtr(int id, const void *value) override {
                if(transform == GpuParamTransform::AdjustGamma) {
                    TVPInitGammaAdjustTempData(
                        &gammaTemp,
                        static_cast<tTVPGLGammaAdjustData *>(
                            const_cast<void *>(value)));
                    hasGamma = true;
                    return;
                }
                ptrs[id] = value;
            }
            bool QueryParameterPtr(int id, const void *&value) override {
                if(transform == GpuParamTransform::AdjustGamma) {
                    if(id != 0)
                        return false;
                    value = &gammaTemp;
                    return true;
                }
                if(profile == GpuParamProfile::UNIV) {
                    if(id != 2)
                        return false;
                    value = blendTable.data();
                    return true;
                }
                const auto it = ptrs.find(id);
                if(it == ptrs.end())
                    return false;
                value = it->second;
                return true;
            }
            void SetParameterUInt(int, unsigned int) override {}
            void SetParameterFloat(int, float) override {}
            void SetParameterFloatArray(int, float *, int) override {}
            bool IsBlendTarget() override { return true; }

        private:
            int OpacityId() const {
                switch(profile) {
                    case GpuParamProfile::OPA0:
                    case GpuParamProfile::OPA_COLOR:
                        return 0;
                    case GpuParamProfile::COLOR_OPA1:
                        return 1;
                    default:
                        return -1;
                }
            }
            int ColorId() const {
                switch(profile) {
                    case GpuParamProfile::COLOR0:
                    case GpuParamProfile::COLOR_OPA1:
                        return 0;
                    case GpuParamProfile::OPA_COLOR:
                        return 1;
                    default:
                        return -1;
                }
            }
            void InitUnivTransTable() {
                tjs_uint32 *table = blendTable.data();
                switch(transform) {
                    case GpuParamTransform::UnivTransBlend_d:
                        TVPInitUnivTransBlendTable_d(table, phase, vague);
                        break;
                    case GpuParamTransform::UnivTransBlend_a:
                        TVPInitUnivTransBlendTable_a(table, phase, vague);
                        break;
                    default:
                        TVPInitUnivTransBlendTable(table, phase, vague);
                        break;
                }
            }

            const GpuParamProfile profile;
            const GpuParamTransform transform;
            int opa = 255;
            unsigned int color = 0;
            int phase = 0;
            int vague = 0;
            int areaLeft = 0, areaTop = 0, areaRight = 0, areaBottom = 0;
            std::array<tjs_uint32, 256> blendTable{};
            tTVPGLGammaAdjustTempData gammaTemp{};
            bool hasGamma = false;
            std::map<int, int> ints;
            std::map<int, const void *> ptrs;
        };

        class GpuRenderMethod final : public iTVPRenderMethod {
        public:
            GpuRenderMethod(iTVPRenderMethod *prototype, bool blendParams) :
                prototype(prototype), blendParams(blendParams) {
                SetName(prototype->GetName());
            }
            // t18：原型是 GPU 侧的 GpuMethodPrototype（不再是软件方法对象）。
            iTVPRenderMethod *Inner() const { return prototype; }
            bool BlendParamsEnabled() const { return blendParams; }
            // 未设置时返回 0 / -1，调用方据此走"不带参数"的旧路径。
            uint32_t SourceColor() const { return color; }
            int AlphaThreshold() const { return hasThreshold ? threshold : -1; }

            int EnumParameterID(const char *name) override {
                if(blendParams && name) {
                    if(std::strcmp(name, "color") == 0)
                        return kBlendColorParamId;
                    if(std::strcmp(name, "alpha_threshold") == 0)
                        return kAlphaThresholdParamId;
                }
                return prototype->EnumParameterID(name);
            }
            void SetParameterColor4B(int id, unsigned int clr) override {
                if(id == kBlendColorParamId) {
                    color = clr;
                    return;
                }
                colors[id] = clr;
                prototype->SetParameterColor4B(id, clr);
            }
            bool QueryParameterColor4B(int id, unsigned int &clr) override {
                if(id == kBlendColorParamId) {
                    clr = color;
                    return true;
                }
                // 先问原型：软件方法可能在 SetParameter 时对值做过变换
                // （例如 AdjustGamma 在 SetParameterPtr 里生成定点表），
                // 本地镜像只作为取不到时的兜底。
                if(prototype->QueryParameterColor4B(id, clr))
                    return true;
                const auto it = colors.find(id);
                if(it != colors.end()) {
                    clr = it->second;
                    return true;
                }
                return false;
            }
            void SetParameterInt(int id, int value) override {
                if(id == kAlphaThresholdParamId) {
                    // 阈值按 8 位 alpha 比较，越界值夹到 [0,255]；否则推到
                    // 着色器时会被 0xff 掩码静默折返成别的阈值。
                    threshold = value < 0 ? 0 : (value > 255 ? 255 : value);
                    hasThreshold = true;
                    return;
                }
                ints[id] = value;
                prototype->SetParameterInt(id, value);
            }
            bool QueryParameterInt(int id, int &value) override {
                if(id == kAlphaThresholdParamId) {
                    if(!hasThreshold)
                        return false;
                    value = threshold;
                    return true;
                }
                if(prototype->QueryParameterInt(id, value))
                    return true;
                const auto it = ints.find(id);
                if(it != ints.end()) {
                    value = it->second;
                    return true;
                }
                return false;
            }
            void SetParameterUInt(int id, unsigned int value) override {
                uints[id] = value;
                prototype->SetParameterUInt(id, value);
            }
            void SetParameterPtr(int id, const void *value) override {
                ptrs[id] = value;
                prototype->SetParameterPtr(id, value);
            }
            void SetParameterFloat(int id, float value) override {
                floats[id] = value;
                prototype->SetParameterFloat(id, value);
            }
            void SetParameterOpa(int id, int value) override {
                ints[id] = value;
                prototype->SetParameterOpa(id, value);
            }
            bool QueryParameterOpa(int id, int &value) override {
                if(prototype->QueryParameterOpa(id, value))
                    return true;
                const auto it = ints.find(id);
                if(it != ints.end()) {
                    value = it->second;
                    return true;
                }
                return false;
            }
            bool QueryParameterPtr(int id, const void *&value) override {
                // 指针参数尤其要问原型：AdjustGamma 的 SetParameterPtr 会
                // 把调用方的表转换成内部定点表，查询必须拿到转换后的那份。
                if(prototype->QueryParameterPtr(id, value))
                    return true;
                const auto it = ptrs.find(id);
                if(it != ptrs.end()) {
                    value = it->second;
                    return true;
                }
                return false;
            }
            void SetParameterFloatArray(int id, float *value, int n) override {
                prototype->SetParameterFloatArray(id, value, n);
            }
            iTVPRenderMethod *SetBlendFuncSeparate(int func, int srcRGB,
                                                   int dstRGB, int srcAlpha,
                                                   int dstAlpha) override {
                prototype->SetBlendFuncSeparate(func, srcRGB, dstRGB, srcAlpha,
                                                dstAlpha);
                return this;
            }
            bool IsBlendTarget() override { return prototype->IsBlendTarget(); }

        private:
            iTVPRenderMethod *prototype;
            const bool blendParams;
            std::map<int, int> ints;
            std::map<int, unsigned int> uints;
            std::map<int, float> floats;
            std::map<int, const void *> ptrs;
            std::map<int, unsigned int> colors;
            // 0 = 未设置（不缩放源颜色）；这不是"透明黑"的快捷方式——
            // 插件要传 0x00000000 时本来就没有可见像素。
            uint32_t color = 0;
            int threshold = 0;
            bool hasThreshold = false;
        };

        GpuRenderMethod *AsBlendParams(iTVPRenderMethod *method) {
            auto *gpuMethod = dynamic_cast<GpuRenderMethod *>(method);
            return gpuMethod && gpuMethod->BlendParamsEnabled() ? gpuMethod
                                                                : nullptr;
        }
        iTVPRenderMethod *InnerOf(iTVPRenderMethod *method) {
            if(auto *gpuMethod = dynamic_cast<GpuRenderMethod *>(method))
                return gpuMethod->Inner();
            return method;
        }

        class GpuRenderManager final : public iTVPRenderManager,
                                       public StencilCapability {
        public:
            GpuRenderManager() {
                // t5：GPU 是唯一渲染后端。合成路径的 GPU 归属（哪些笔必须先
                // 问 GPU）与 1:1 绘制的接管都是**唯一行为**，不再由
                // KRKR2_GPU_COPY / KRKR2_GPU_AUTHORITY 选择——那两个开关过去
                // 用来把权威放回 CPU（=CPU 合成旁路），现在读取即被忽略，只
                // 记一行提示。未接管的算子显式拒绝并记账（见
                // RefuseCpuComposition）。
                gpuCopy = true;
                gpuAuthority = true;
                CopyTakeover() = true;
                if(krkr::sdl::ReadEnvSwitch("KRKR2_GPU_COPY") !=
                       krkr::sdl::EnvSwitchState::Unset ||
                   krkr::sdl::ReadEnvSwitch("KRKR2_GPU_AUTHORITY") !=
                       krkr::sdl::EnvSwitchState::Unset) {
                    static bool warned = false;
                    if(!warned) {
                        warned = true;
                        std::fprintf(
                            stderr,
                            "[gpu] KRKR2_GPU_COPY / KRKR2_GPU_AUTHORITY are "
                            "obsolete and ignored: GPU compositing and GPU "
                            "pixel authority are the only mode (t5).\n");
                    }
                }
                // t20：GPU 是唯一像素权威——CPU 镜像按需物化、可释放、按需
                // 重建是默认行为；KRKR2_GPU_DROP_CPU 旧开关作废（读取即忽略）。
                dropCpuPixels = true;
                if(krkr::sdl::ReadEnvSwitch("KRKR2_GPU_DROP_CPU") !=
                   krkr::sdl::EnvSwitchState::Unset) {
                    static bool warnedDrop = false;
                    if(!warnedDrop) {
                        warnedDrop = true;
                        std::fprintf(
                            stderr,
                            "[gpu] KRKR2_GPU_DROP_CPU is obsolete and ignored: "
                            "CPU mirror drop-on-GPU-write is the default "
                            "(t20).\n");
                    }
                }
                // 改尺寸的 keepimage 写时复制默认走 GPU 重叠区拷贝；
                // KRKR2_GPU_RESIZE_COPY=0 仅保留作诊断对照（会退回 CPU
                // 行拷贝）。
                resizeCopy =
                    krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_RESIZE_COPY", true);
                // 设了 KRKR2_GPU_STATS 就无条件注册回退汇总：即使一条回退都
                // 没有，也要打出 total=0，否则"没有输出"和"没跑到"分不清。
                if(krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false))
                    ArmFallbackSummary();
            }

            iTVPTexture2D *CreateTexture2D(const void *pixel, int pitch,
                                           unsigned int w, unsigned int h,
                                           TVPTextureFormat::e format,
                                           int flags) override {
                // t10：CPU 镜像由本后端自持（CpuTexture2D），不再委托软件
                // 渲染管理器。pixel 非空保持"静态像素引用"语义（不拷贝）。
                if(pixel) {
                    return Wrap(
                        CpuTexture2D::CreateStatic(pixel, pitch, w, h, format));
                }
                return Wrap(new CpuTexture2D(w, h, format), flags);
            }
            iTVPTexture2D *CreateTexture2D(tTVPBitmap *bmp) override {
                // 默认存储（SoftwareTexture=None）下旧实现两条分支都是"共享
                // 位图（AddRef、不拷贝）"；半行/LZ4/TLG5 只是压缩存储，像素
                // 不变，这里统一走共享位图。
                if(!bmp)
                    return nullptr;
                return Wrap(CpuTexture2D::CreateFromBitmap(bmp));
            }
            iTVPTexture2D *CreateTexture2D(TJS::tTJSBinaryStream *s) override {
                // 解码不在这里做（软件侧同样返回 nullptr）：保持同一返回值，
                // 调用方按既有路径走 GraphicsLoader/LayerBitmap。
                (void)s;
                return nullptr;
            }
            iTVPTexture2D *CreateTexture2D(unsigned int neww, unsigned int newh,
                                           iTVPTexture2D *tex) override {
                // 写时复制：等尺寸且双方都是双驻留纹理时在 GPU 上完成拷贝，
                // 避免把源纹理整幅拉回 CPU 再上传。镜像标记为陈旧，只有真正
                // 需要 CPU 像素时才回读。
                auto *src = AsHybrid(tex);
                const bool sameSize =
                    src && neww == src->GetWidth() && newh == src->GetHeight();
                // keepimage 只保留重叠部分。新纹理未覆盖区域由调用方补齐。
                // 用 copy pass 避免逐笔创建管线，也避免上传会被覆盖的目标镜像。
                if(gpu && src && (sameSize || resizeCopy) && neww && newh &&
                   src->GetWidth() && src->GetHeight() &&
                   src->GetFormat() == TVPTextureFormat::RGBA) {
                    if(auto *base = new CpuTexture2D(neww, newh,
                                                     TVPTextureFormat::RGBA)) {
                        auto copy =
                            std::make_unique<krkr::sdl::gpu::HybridTexture>(
                                *gpu, base);
                        base->Release();
                        copy->SetGpuAuthority(dropCpuPixels);
                        if(copy->EnsureGpuAllocated() && src->EnsureGpu() &&
                           gpu->CopyOverlap(*copy->Gpu(), *src->Gpu())) {
                            copy->MarkGpuModified();
                            return copy.release();
                        }
                    }
                }
                return Wrap(new CpuTexture2D(tex, neww, newh));
            }

            iTVPRenderMethod *GetRenderMethod(const char *name,
                                              uint32_t *hint) override {
                (void)hint;
                if(!name)
                    return nullptr;
                // 同一个名字只建一个 GpuRenderMethod（参数值跨调用保留），
                // 缓存命中时不能再 new 原型对象。
                const auto it = gpuMethods.find(std::string(name));
                if(it != gpuMethods.end())
                    return it->second;
                const GpuMethodSchemaRow *row = FindMethodSchema(name);
                if(!row) {
                    // 与软件实现同语义：未注册的名字报一行并返回 nullptr。
                    krkr::render::ReportUnsupportedOperation(name, GetName());
                    return nullptr;
                }
                // t18：方法原型由 GPU 侧 schema 自持，不再向软件管理器取。
                return WithBlendParams(name, new GpuMethodPrototype(row));
            }

            // 给走双采样混合的方法对象挂上 color / alpha_threshold 两个可选参数
            // （见 BlendParamsMethod 的注释）。同一个名字只建一个装饰器，参数值
            // 才能在多次 GetRenderMethod 之间保留（插件每帧先写参数再绘制）。
            iTVPRenderMethod *WithBlendParams(const char *name,
                                              iTVPRenderMethod *method) {
                if(!method || !name)
                    return method;
                const std::string key(name);
                krkr::sdl::gpu::DstBlendOp op;
                // 只有"能被双采样着色器接管"的家族才有意义：Ps* 全族（含
                // AlphaBlend_a 等 _a 变体、ConstAlphaBlend 系列）由
                // LookupDstBlend 决定；AlphaBlend / AdditiveAlphaBlend 在
                // TryGpuCopy 里也会切到双采样。
                // Add/Darken/Lighten 在 opa==255 走固定管线、没有对应算子，
                // 不注册这两个参数（EnumParameterID 如实返回 -1）。
                const bool blendParams = LookupDstBlend(key, op) ||
                    key == "AlphaBlend" || key == "AdditiveAlphaBlend";
                // 同一个名字只建一个 GpuRenderMethod：参数值要在多次
                // GetRenderMethod 之间保留（插件每帧先写参数再绘制）。
                const auto it = gpuMethods.find(key);
                if(it != gpuMethods.end())
                    return it->second;
                auto *gpuMethod = new GpuRenderMethod(method, blendParams);
                gpuMethods.emplace(key, gpuMethod);
                return gpuMethod;
            }

            // ---- t11：管理器级参数由本管理器自持 ----
            //
            // 旧实现把这些转发给软件管理器；软件管理器只登记 "StretchType"
            // 一个名字（其它名字如实返回 -1），语义是 0..3 的夹取。这里逐条
            // 复刻：UInt/Ptr/Float 原本就是空操作（软件侧只覆写了 Int 存取）。
            static constexpr int kStretchTypeParamId = 0x474D0001;
            int EnumParameterID(const char *name) override {
                return name && std::strcmp(name, "StretchType") == 0
                    ? kStretchTypeParamId
                    : -1;
            }
            void SetParameterUInt(int, unsigned int) override {}
            void SetParameterInt(int id, int value) override {
                if(id != kStretchTypeParamId)
                    return;
                stretchType = std::clamp(value, 0, 3);
            }
            void SetParameterPtr(int, const void *) override {}
            void SetParameterFloat(int, float) override {}
            bool QueryParameterInt(int id, int &value) override {
                if(id != kStretchTypeParamId)
                    return false;
                value = stretchType;
                return true;
            }

            // t17：CPU 读是否同步且权威——GPU 管理器恒为 true（CPU 镜像由
            // 本管理器持有并同步），不再向软件管理器转发。
            bool IsSoftware() override { return true; }

            // 能力查询（与 IsSoftware() 分离，见 RenderManager.h 的注释）：
            // 混合/文字算子在 SDL_GPU 上自己算，所以“这一笔能交给 GPU 合成”。
            // 这里恒为 true；LayerIntf 的 IsGPU 分支、9-patch、motionplayer
            // 不依赖后端选择。
            bool IsGpuComposited() override { return true; }

            // 管理器级的原始 StretchType（软件 SetParameterInt 已把它截断到
            // 0..3）：0=Nearest、1=Area、2=Linear、3=Cubic。取不到时按 0 处理，
            // 与既有 NearestStretch() 的口径一致。
            int StretchTypeValue() { return stretchType; }

            // 当前插值模式是否为最近邻：只有它与 GPU 的固定采样器一致，
            // 1:1 之外的缩放才能交给既有最近邻路径；Linear/Cubic 走权重重采样，
            // Area 仍回退软件（见 TryGpuWeightedResample）。
            bool NearestStretch() { return StretchTypeValue() == 0; }
            const char *GetName() override { return "hardware"; }
            // t19：软件渲染管理器删除后，这三项按 GPU 管理器的实际存储回答。
            // 纹理存储是 CpuTexture2D 的自持位图/静态引用（Normal），尺寸上限
            // 沿用基类默认 0（软件管理器也只是基类默认）；渲染统计没有消费者，
            // 如实返回 false。
            krkr::render::TextureStorage GetTextureStorage() const override {
                return krkr::render::TextureStorage::Normal;
            }
            unsigned GetTextureSizeLimit() const override { return 0; }
            bool GetRenderStat(unsigned int &drawCount,
                               uint64_t &vmemsize) override {
                (void)drawCount;
                (void)vmemsize;
                return false;
            }
            bool GetTextureStat(iTVPTexture2D *texture,
                                uint64_t &vmemsize) override {
                if(!texture) {
                    vmemsize = 0;
                    return false;
                }
                // t15a：Bitmap 现在可能是 HybridTexture（GPU 常驻 + CPU
                // 镜像）， 软件管理器的 GetTextureStat 会 static_cast 到
                // iTVPSoftwareTexture2D——对 HybridTexture
                // 是未定义行为。这里先按 双驻留纹理的 CPU
                // 镜像尺寸记账，其余（真正的软件纹理）才转发。
                if(auto *hybrid =
                       dynamic_cast<krkr::sdl::gpu::HybridTexture *>(texture)) {
                    const uint64_t bpp =
                        hybrid->GetFormat() == TVPTextureFormat::Gray ? 1 : 4;
                    vmemsize = static_cast<uint64_t>(hybrid->GetWidth()) *
                        hybrid->GetHeight() * bpp;
                    return true;
                }
                // 既不是双驻留纹理、也没有软件纹理家族了：无法记账。
                return false;
            }

            // ---- G7b：模板与渲染目标 ----
            //
            // 有 GPU 设备时模板是真的生效的（D24S8 附件 + 每笔绘制绑附件），
            // 没有设备/着色器或设备自检不通过时 HasStencil() 为 false，调用方
            // 走不依赖模板的路径——绝不能"假装有模板"却画出未被遮罩的像素。
            bool HasStencil() const override {
                // 设备是进程级共享的、且是懒创建的（管理器构造时并不建）：这里
                // 直接问共享设备，避免"还没 Wrap
                // 过任何纹理"时误报没有模板能力。
                // 设备侧再做一次一次性自检（深度/模板附件是否真的生效）：SDL
                // 3.4.x + Vulkan 实测存在"状态全对但 ds 附件惰性"的情况，那种
                // 平台必须如实报 false，否则插件会画出未被遮罩的像素。
                auto *device = krkr::sdl::gpu::AcquireSharedDevice();
                return device != nullptr && device->StencilCapable();
            }

            void SetStencilState(int compare, int ref, int writeMask) override {
                if(gpu)
                    gpu->SetStencilState(compare, ref, writeMask);
            }

            void BeginStencil(iTVPTexture2D *reftex) override {
                if(!gpu) {
                    // 没有设备时没有可绑定的模板附件（启动期已强制要求 GPU
                    // 后端，这里只是防御性分支）。
                    static const std::string kBeginStencil("BeginStencil");
                    NoteFallback(FallbackKind::StencilUnavailable,
                                 kBeginStencil);
                    return;
                }
                // 尺寸取参考纹理（插件传它的遮罩/渲染目标）；没有 reftex 时退回
                // SetRenderTarget 记下的目标。两处都取不到就无法确定附件尺寸，
                // 如实记一次回退而不是猜。
                int width = 0, height = 0;
                iTVPTexture2D *reference =
                    reftex ? reftex : currentRenderTarget;
                if(reference) {
                    width = static_cast<int>(reference->GetWidth());
                    height = static_cast<int>(reference->GetHeight());
                }
                if(width <= 0 || height <= 0 ||
                   !gpu->BeginStencil(width, height)) {
                    // 方法名必须活得比进程短不了：NoteFallback 存的是
                    // const std::string*，传字面量会先构造临时对象、地址立刻
                    // 悬垂（退出时打印汇总会访问已释放内存）。
                    static const std::string kBeginStencil("BeginStencil");
                    NoteFallback(FallbackKind::StencilUnavailable,
                                 kBeginStencil);
                    return;
                }
            }
            void EndStencil() override {
                if(gpu)
                    gpu->EndStencil();
            }
            // SetRenderTarget 的 GPU 实现：记录当前目标（BeginStencil 在 reftex
            // 为空时用它定尺寸）。绘制方法自带 dst 参数，所以这里不需要切换
            // 渲染通道；软件侧仍如实转发，保持像素权威语义不变。
            void SetRenderTarget(iTVPTexture2D *target) override {
                currentRenderTarget = target;
            }

            // 轴对齐的三角形/透视四边形：软件路径把它们退化成一次
            // OperateRect（先按裁剪把源矩形按比例收缩），这里做同样的换算后
            // 走本管理器的矩形接管——能接管就上 GPU，接不了也是同一条软件
            // 路径，结果不变。旋转、任意四边形仍整条回退软件。
            static bool SameRectQuad(const tTVPPointD *pt) {
                return IsDoubleEqual(pt[1].x, pt[3].x) &&
                    IsDoubleEqual(pt[1].y, pt[3].y) &&
                    IsDoubleEqual(pt[2].x, pt[4].x) &&
                    IsDoubleEqual(pt[2].y, pt[4].y);
            }

            // 把 (dstrect, refrect) 收敛到裁剪矩形并派发矩形算子。
            // 返回 false 表示这组矩形不成立，调用方应走通用（软件）路径。
            bool DispatchRectQuad(iTVPRenderMethod *method, iTVPTexture2D *src,
                                  iTVPTexture2D *target, iTVPTexture2D *reftar,
                                  const tTVPRect &rcclip, tTVPRect dstrect,
                                  tTVPRect refrect) {
                if(dstrect.left > dstrect.right ||
                   dstrect.top > dstrect.bottom ||
                   refrect.left > refrect.right || refrect.top > refrect.bottom)
                    return false;
                const tTVPRect &cr = rcclip;
                // 翻转：源与目标同时倒置时交换两端，与软件一致。
                if(refrect.right < refrect.left &&
                   dstrect.right < dstrect.left) {
                    std::swap(refrect.left, refrect.right);
                    std::swap(dstrect.left, dstrect.right);
                }
                if(refrect.bottom < refrect.top &&
                   dstrect.bottom < dstrect.top) {
                    std::swap(refrect.bottom, refrect.top);
                    std::swap(dstrect.bottom, dstrect.top);
                }
                tTVPRect rcdest;
                if(!TVPIntersectRect(&rcdest, cr, dstrect))
                    return true; // 完全落在裁剪区外：什么也不画
                const tjs_int dw = dstrect.get_width();
                const tjs_int dh = dstrect.get_height();
                const tjs_int rw = refrect.get_width();
                const tjs_int rh = refrect.get_height();
                if(dw && dh) {
                    if(rcdest.left > dstrect.left)
                        refrect.left += static_cast<float>(rw) / dw *
                            (rcdest.left - dstrect.left);
                    if(rcdest.right < dstrect.right)
                        refrect.right -= static_cast<float>(rw) / dw *
                            (dstrect.right - rcdest.right);
                    if(rcdest.top > dstrect.top)
                        refrect.top += static_cast<float>(rh) / dh *
                            (rcdest.top - dstrect.top);
                    if(rcdest.bottom < dstrect.bottom)
                        refrect.bottom -= static_cast<float>(rh) / dh *
                            (dstrect.bottom - rcdest.bottom);
                }
                std::pair<iTVPTexture2D *, tTVPRect> one[1] = { { src,
                                                                  refrect } };
                OperateRect(method, target, reftar, rcdest,
                            tRenderTexRectArray(one));
                return true;
            }

            bool TryRectTriangles(iTVPRenderMethod *method, int nTriangles,
                                  iTVPTexture2D *target, iTVPTexture2D *reftar,
                                  const tTVPRect &rcclip,
                                  const tTVPPointD *pttar,
                                  const tRenderTexQuadArray &textures) {
                if(!method || nTriangles != 2 || textures.size() != 1)
                    return false;
                const tTVPPointD *dstpt = pttar;
                const tTVPPointD *srcpt = textures[0].second;
                if(!SameRectQuad(dstpt) || !SameRectQuad(srcpt))
                    return false;
                const bool srcRect = IsDoubleEqual(srcpt[0].y, srcpt[1].y) &&
                    IsDoubleEqual(srcpt[1].x, srcpt[5].x) &&
                    IsDoubleEqual(srcpt[0].x, srcpt[2].x) &&
                    IsDoubleEqual(srcpt[2].y, srcpt[5].y);
                const bool dstRect = IsDoubleEqual(dstpt[0].y, dstpt[1].y) &&
                    IsDoubleEqual(dstpt[1].x, dstpt[5].x) &&
                    IsDoubleEqual(dstpt[0].x, dstpt[2].x) &&
                    IsDoubleEqual(dstpt[2].y, dstpt[5].y);
                if(!srcRect || !dstRect)
                    return false;
                return DispatchRectQuad(
                    method, textures[0].first, target, reftar, rcclip,
                    tTVPRect(dstpt[0].x, dstpt[0].y, dstpt[5].x, dstpt[5].y),
                    tTVPRect(srcpt[0].x, srcpt[0].y, srcpt[5].x, srcpt[5].y));
            }

            // ---- G4：任意四边形的透视顶点绘制 ---------------------------
            //
            // 软件在"四边形不是轴对齐矩形"时走
            // krkr::imageops::WarpPerspective： 解出源四边形 →
            // 目标四边形的单应映射并求逆，对 clip 内每个像素用 double
            // 反投影求源位置再采样（四边形外继续外推，越界采到 0）， 最后把整块
            // clip 交给渲染方法做 1:1 合成。
            //
            // GPU 侧用同一张单应映射：顶点是 clip 矩形的四角，每个顶点带源像素
            // 索引空间的齐次坐标 (u*d, v*d, d)，片元做透视除法并按软件的 1/32
            // 量化双线性采样（见 gpu_warp.frag）。float 与 double 的差别就是本
            // 任务声明的几何容差。

            struct Mat3 {
                double m[9]; // 行优先
            };

            static bool Mat3Inverse(const Mat3 &a, Mat3 &out) {
                const double *m = a.m;
                const double c00 = m[4] * m[8] - m[5] * m[7];
                const double c01 = m[5] * m[6] - m[3] * m[8];
                const double c02 = m[3] * m[7] - m[4] * m[6];
                const double det = m[0] * c00 + m[1] * c01 + m[2] * c02;
                if(!std::isfinite(det) || std::fabs(det) < 1e-12)
                    return false;
                const double inv = 1.0 / det;
                out.m[0] = c00 * inv;
                out.m[1] = (m[2] * m[7] - m[1] * m[8]) * inv;
                out.m[2] = (m[1] * m[5] - m[2] * m[4]) * inv;
                out.m[3] = c01 * inv;
                out.m[4] = (m[0] * m[8] - m[2] * m[6]) * inv;
                out.m[5] = (m[2] * m[3] - m[0] * m[5]) * inv;
                out.m[6] = c02 * inv;
                out.m[7] = (m[1] * m[6] - m[0] * m[7]) * inv;
                out.m[8] = (m[0] * m[4] - m[1] * m[3]) * inv;
                return true;
            }

            // 复用软件路径的 Point2f 精度和求解顺序。先把坐标移到
            // 局部空间再转 float，避免大偏移改变 1/32 像素量化的结果。
            static bool BuildWarpCorners(const tTVPPointD dst[4],
                                         const tTVPPointD src[4],
                                         const tTVPRect &clip,
                                         const tTVPRect &original, int sampleX,
                                         int sampleY,
                                         krkr::sdl::gpu::WarpCorner corners[4],
                                         krkr::sdl::gpu::WarpTransform &fixed) {
                auto local = [](const tTVPPointD *points, int x, int y) {
                    auto point = [&](int i) {
                        return krkr::imageops::Point(
                            static_cast<float>(points[i].x - x),
                            static_cast<float>(points[i].y - y));
                    };
                    return krkr::imageops::Quad{ point(0), point(1), point(2),
                                                 point(3) };
                };
                const auto from = local(src, sampleX, sampleY);
                const auto to = local(dst, original.left, original.top);
                for(const auto &points : { from, to })
                    for(const auto &pt : points)
                        if(!std::isfinite(pt.x) || !std::isfinite(pt.y))
                            return false;
                const auto forward =
                    krkr::imageops::PerspectiveTransform(from, to);
                Mat3 transform{}, map{};
                std::copy(forward.begin(), forward.end(), transform.m);
                if(!Mat3Inverse(transform, map))
                    return false;
                // 在量化边界附近不能依赖插值后的 float。把局部坐标的
                // 逆矩阵共同缩放到 49 位，片元可以用整数比较半格的两侧。
                double bound = 0;
                for(int row = 0; row < 3; ++row) {
                    auto *m = map.m + row * 3;
                    m[2] += m[0] * (clip.left - original.left) +
                        m[1] * (clip.top - original.top);
                    if(!std::isfinite(m[0]) || !std::isfinite(m[1]) ||
                       !std::isfinite(m[2]))
                        return false;
                    bound = std::max(bound,
                                     std::abs(m[0]) * clip.get_width() +
                                         std::abs(m[1]) * clip.get_height() +
                                         std::abs(m[2]));
                }
                if(!std::isfinite(bound) || bound <= 0)
                    return false;
                const double factor =
                    std::ldexp(1., 49 - std::ilogb(bound) - 1);
                if(!std::isfinite(factor))
                    return false;
                for(int row = 0; row < 3; ++row)
                    for(int col = 0; col < 3; ++col) {
                        auto n = std::llround(map.m[3 * row + col] * factor);
                        for(auto &digit : fixed.columns) {
                            digit[col][row] = static_cast<int32_t>(n % 1024);
                            n /= 1024;
                        }
                    }
                const double xs[4] = { static_cast<double>(clip.left),
                                       static_cast<double>(clip.right),
                                       static_cast<double>(clip.right),
                                       static_cast<double>(clip.left) };
                const double ys[4] = { static_cast<double>(clip.top),
                                       static_cast<double>(clip.top),
                                       static_cast<double>(clip.bottom),
                                       static_cast<double>(clip.bottom) };
                for(int i = 0; i < 4; ++i) {
                    const double x = xs[i] - clip.left - 0.5;
                    const double y = ys[i] - clip.top - 0.5;
                    const double hw = map.m[6] * x + map.m[7] * y + map.m[8];
                    const double hx =
                        map.m[0] * x + map.m[1] * y + map.m[2] + sampleX * hw;
                    const double hy =
                        map.m[3] * x + map.m[4] * y + map.m[5] + sampleY * hw;
                    if(!std::isfinite(hx) || !std::isfinite(hy) ||
                       !std::isfinite(hw))
                        return false;
                    corners[i].x = static_cast<float>(xs[i]);
                    corners[i].y = static_cast<float>(ys[i]);
                    corners[i].u = static_cast<float>(hx);
                    corners[i].v = static_cast<float>(hy);
                    corners[i].d = static_cast<float>(hw);
                }
                return true;
            }

            // 渲染方法 → 顶点绘制语义。
            //   Copy / CopyColor：纯写入（写 RGBA / 只写 RGB），逐字节可对齐。
            //   AlphaBlend_a / PerspectiveAlphaBlend_a：预乘 alpha 合成，着色器
            //     读目标快照后按软件同一组整数运算算完覆写，也逐字节可对齐。
            //   非预乘的 AlphaBlend（软件 hda_translucent_op）的公式与 _a
            //   的预乘
            //     空间不同，需要目标像素参与，走下面的"先 warp 到暂存纹理、再用
            //     双采样整数混合合成"两趟路径（见 WarpCompositeOf）。
            static bool FallbackAlphaName(const std::string &name) {
                return name == "AlphaBlend" || name == "AlphaBlend_d";
            }

            // 任意几何上的非预乘 AlphaBlend：软件（RenderManager.cpp 的
            // OperateTriangles/OperatePerspective）本来就把这一笔拆成两趟——
            // 先用 krkr::imageops::WarpPerspective 把源 warp 成一张 clip 尺寸的
            // 临时图，再让渲染方法把临时图 1:1 合成到目标。这里复刻同一条
            // 流水线：warp 用已有的 Copy 语义（逐字节复刻的 1/32 量化双线性），
            // 合成用 gpu_blend2.frag 的 AlphaBlend 分支（与 hda_translucent_op
            // 逐位相同的整数公式，TryGpuCopy 的矩形路径已在用）。
            //
            // 为什么不往 gpu_warp.frag 里加一个混合分支：那要把同一套整数公式
            // 在第二个着色器里再维护一份，而且 WarpQuad 只对 PremulAlphaA 拍
            // 目标快照（设备侧的事，不在本任务范围）。两趟路径复用现有逐位
            // 实现，像素口径反而更硬。
            //
            // 所有 opacity 复用双采样整数混合，按 (sa * opa) >> 8 缩放。
            static bool WarpCompositeOf(const std::string &name,
                                        krkr::sdl::gpu::DstBlendOp &op) {
                // t12：默认放行（此前由 KRKR2_GPU_WARP_ALPHA 选开）。两趟路径
                // 的合成用的是 gpu_blend2.frag 里与 hda_translucent_op 逐位相同
                // 的整数公式，takeover_triangle_test 已按 opacity
                // 0/1/128/254/255
                // 钉住逐字节相等；motion/步骤场景的像素门限同样是逐字节口径。
                // 保留环境变量只作诊断（=0 可强制退回旧行为）。
                if(krkr::sdl::ReadEnvSwitch("KRKR2_GPU_WARP_ALPHA") ==
                   krkr::sdl::EnvSwitchState::Off)
                    return false;
                // 透明画布需要同时写回目标 alpha，复用矩形路径的合成算子。
                if(name == "AlphaBlend_d") {
                    op = krkr::sdl::gpu::DstBlendOp::AlphaBlendD;
                    return true;
                }
                if(name == "AlphaBlend") {
                    op = krkr::sdl::gpu::DstBlendOp::AlphaBlend;
                    return true;
                }
                return false;
            }

            static bool WarpBlendOf(const std::string &name,
                                    krkr::sdl::gpu::WarpBlend &blend) {
                if(name == "Copy")
                    blend = krkr::sdl::gpu::WarpBlend::Copy;
                else if(name == "CopyColor")
                    blend = krkr::sdl::gpu::WarpBlend::CopyRgb;
                else if(name == "AlphaBlend_a" ||
                        name == "PerspectiveAlphaBlend_a")
                    blend = krkr::sdl::gpu::WarpBlend::PremulAlphaA;
                else
                    return false;
                return true;
            }

            // 一个已经校验通过、可以直接提交的四边形绘制。
            struct PreparedWarp {
                std::string name;
                krkr::sdl::gpu::WarpFilter filter =
                    krkr::sdl::gpu::WarpFilter::Linear;
                krkr::sdl::gpu::WarpBlend blend =
                    krkr::sdl::gpu::WarpBlend::Copy;
                // 两趟路径（非预乘 AlphaBlend）：先 warp 到暂存纹理，再用这个
                // 双采样算子把暂存纹理合成到目标。Oneshot=false 时 blend 只是
                // 第一趟的写入语义（Copy）。
                bool composite = false;
                krkr::sdl::gpu::DstBlendOp compositeOp =
                    krkr::sdl::gpu::DstBlendOp::AlphaBlend;
                int opacity = 255;
                tTVPRect clip;
                krkr::sdl::gpu::WarpCorner corners[4] = {};
                krkr::sdl::gpu::WarpTransform transform;
                int sampleX = 0, sampleY = 0, sampleW = 1, sampleH = 1;
                krkr::sdl::gpu::HybridTexture *src = nullptr;
                krkr::sdl::gpu::HybridTexture *dst = nullptr;
            };

            // 校验并准备一个四边形（不落笔）。返回 false 表示要回退软件，
            // 回退类别已经记过账。
            bool PrepareWarpQuad(iTVPRenderMethod *method,
                                 iTVPTexture2D *target, iTVPTexture2D *srcTex,
                                 const tTVPRect &rcclip,
                                 const tTVPPointD dst[4],
                                 const tTVPPointD src[4], int sampleX,
                                 int sampleY, int sampleW, int sampleH,
                                 PreparedWarp &out) {
                const std::string &name = method->GetName();
                out.name = name;
                krkr::sdl::gpu::WarpBlend blend;
                krkr::sdl::gpu::DstBlendOp compositeOp;
                if(WarpCompositeOf(name, compositeOp)) {
                    // 两趟：先 warp（纯写入语义）到暂存纹理，再双采样合成。
                    // opacity 由混合算子消费，必须先取到（取不到不能按 255
                    // 猜）。
                    if(!MethodOpacity(method, out.opacity)) {
                        NoteFallback(FallbackKind::NoOpacity, name);
                        return false;
                    }
                    out.composite = true;
                    out.compositeOp = compositeOp;
                    blend = krkr::sdl::gpu::WarpBlend::Copy;
                } else if(!WarpBlendOf(name, blend)) {
                    // 非预乘的 AlphaBlend：软件公式是
                    // hda_translucent_op<alpha_blend_func>（按 (sa*opa)>>8 缩源
                    // alpha 后 d+((s-d)*a)>>8，目标 alpha 保留），与 _a 的预乘
                    // 空间完全不同。两趟路径默认关（见 WarpCompositeOf），关着
                    // 的时候整条回退软件并计 warpAlpha。
                    if(FallbackAlphaName(name)) {
                        int opa = 255;
                        if(!MethodOpacity(method, opa)) {
                            NoteFallback(FallbackKind::NoOpacity, name);
                            return false;
                        }
                        NoteFallback(FallbackKind::WarpAlpha, name);
                        return false;
                    }
                    NoteFallback(FallbackKind::FreeGeom, name);
                    return false;
                }
                out.blend = blend;
                // 预乘 alpha 合成要按渲染方法的 opacity 先缩源 alpha。
                if(blend == krkr::sdl::gpu::WarpBlend::PremulAlphaA &&
                   !MethodOpacity(method, out.opacity)) {
                    NoteFallback(FallbackKind::NoOpacity, name);
                    return false;
                }
                // StretchType → 采样方式。软件 dispatchWarp 把 Area(1)
                // 当双线性，Cubic(3) 复用软件 4×4 系数表。
                const int stretch = StretchTypeValue();
                if(stretch == 0)
                    out.filter = krkr::sdl::gpu::WarpFilter::Nearest;
                else if(stretch == 1 || stretch == 2)
                    out.filter = krkr::sdl::gpu::WarpFilter::Linear;
                else if(stretch == 3)
                    out.filter = krkr::sdl::gpu::WarpFilter::Cubic;
                else {
                    NoteFallback(FallbackKind::FreeGeom, name);
                    return false;
                }
                out.blend = blend;
                auto *dstTex = AsHybrid(target);
                auto *srcHybrid = AsHybrid(srcTex);
                if(!dstTex || !srcHybrid ||
                   dstTex->GetFormat() != TVPTextureFormat::RGBA ||
                   srcHybrid->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                // 裁剪：软件渲染的是 rcclip 大小的临时图，只有它与目标相交的
                // 部分真正写进去。
                const int dstW = static_cast<int>(dstTex->GetWidth());
                const int dstH = static_cast<int>(dstTex->GetHeight());
                tTVPRect clip = rcclip;
                clip.left = std::max(clip.left, 0);
                clip.top = std::max(clip.top, 0);
                clip.right = std::min(clip.right, dstW);
                clip.bottom = std::min(clip.bottom, dstH);
                if(clip.right < clip.left || clip.bottom < clip.top) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                out.clip = clip;
                out.sampleX = sampleX;
                out.sampleY = sampleY;
                out.sampleW = sampleW;
                out.sampleH = sampleH;
                out.src = srcHybrid;
                if(clip.right == clip.left || clip.bottom == clip.top) {
                    out.dst = nullptr; // 与软件一致：没有像素可画
                    return true;
                }
                out.dst = dstTex;
                if(!BuildWarpCorners(dst, src, clip, rcclip, sampleX, sampleY,
                                     out.corners, out.transform)) {
                    NoteFallback(FallbackKind::FreeGeom, name);
                    return false;
                }
                return true;
            }

            // 落笔一个已经校验过的四边形。
            bool DrawPreparedQuad(PreparedWarp &p) {
                if(!p.dst)
                    return true; // 没有像素可画
                // 顶点管线支持三种语义：Copy 写 RGBA / CopyColor 只写 RGB /
                // 预乘 alpha 合成（读目标快照后整数覆写）。走到这里的其它值
                // 属于上游分类错误，直接判失败而不是静默画错。
                if(p.blend != krkr::sdl::gpu::WarpBlend::Copy &&
                   p.blend != krkr::sdl::gpu::WarpBlend::CopyRgb &&
                   p.blend != krkr::sdl::gpu::WarpBlend::PremulAlphaA) {
                    NoteFallback(FallbackKind::FreeGeom, p.name);
                    return false;
                }
                if(!p.dst->EnsureGpu() || !p.src->EnsureGpu()) {
                    ReportDeviceFallback(p.name, gpu->LastError());
                    return false;
                }
                if(p.composite)
                    return DrawCompositeQuad(p);
                {
                    KRKR2_ZONE("render.gpu.warp");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    } // 预判
                    if(!gpu->WarpQuad(*p.dst->Gpu(), *p.src->Gpu(), p.filter,
                                      p.blend, p.clip.left, p.clip.top,
                                      p.clip.right - p.clip.left,
                                      p.clip.bottom - p.clip.top, p.corners,
                                      p.transform, p.sampleX, p.sampleY,
                                      p.sampleW, p.sampleH, p.opacity)) {
                        ReportDeviceFallback(p.name, gpu->LastError());
                        return false;
                    }
                }
                MarkGpuDrawRect(p.dst, p.clip);
                ++WarpDraws();
                NoteTakeover(p.name);
                static std::set<std::string> announced;
                if(announced.insert(p.name).second)
                    std::fprintf(stderr,
                                 "[gpu] 接管 %s（任意几何：顶点透视绘制）\n",
                                 p.name.c_str());
                return true;
            }

            // 两趟落笔（非预乘 AlphaBlend）：warp 到设备暂存纹理后再用双采样
            // 整数混合合成到目标，对应软件"warp 到临时图 + DoRender"。
            bool DrawCompositeQuad(PreparedWarp &p) {
                const int w = p.clip.right - p.clip.left;
                const int h = p.clip.bottom - p.clip.top;
                if(w <= 0 || h <= 0)
                    return true; // 与软件一致：没有像素可画
                if(Query().active) {
                    Query().taken = true;
                    return true;
                } // 预判
                auto *scratch = gpu->ResampleScratch(w, h);
                if(!scratch) {
                    ReportDeviceFallback(p.name, gpu->LastError());
                    return false;
                }
                // 暂存纹理只在 GPU 上被写：直接建纹理并标"GPU 侧最新"，避免
                // WarpQuad 内部的 Upload() 把未初始化的镜像整张传上去（那既是
                // 一次白搬，也会进 [gpu-stats] 的 uploads）。
                if(!scratch->EnsureAllocated()) {
                    ReportDeviceFallback(p.name, gpu->LastError());
                    return false;
                }
                scratch->MarkGpuModified();
                // 顶点坐标平移到暂存纹理坐标系：单应映射本身仍按绝对窗口坐标
                // 求值（corners 里的 u/v 是映射在 clip 四角上的取值，不能动），
                // 只把顶点位置减掉 clip 原点。
                krkr::sdl::gpu::WarpCorner shifted[4];
                for(int i = 0; i < 4; ++i) {
                    shifted[i] = p.corners[i];
                    shifted[i].x -= static_cast<float>(p.clip.left);
                    shifted[i].y -= static_cast<float>(p.clip.top);
                }
                {
                    KRKR2_ZONE("render.gpu.warp");
                    if(!gpu->WarpQuad(*scratch, *p.src->Gpu(), p.filter,
                                      krkr::sdl::gpu::WarpBlend::Copy, 0, 0, w,
                                      h, shifted, p.transform, p.sampleX,
                                      p.sampleY, p.sampleW, p.sampleH, 255,
                                      false)) {
                        ReportDeviceFallback(p.name, gpu->LastError());
                        return false;
                    }
                }
                krkr::sdl::gpu::BlendRegion region;
                if(!krkr::sdl::gpu::MakeBlendRegion(
                       p.clip, tTVPRect(0, 0, w, h), region)) {
                    NoteFallback(FallbackKind::FreeGeom, p.name);
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.blend2");
                    if(!gpu->BlendWithDst(*p.dst->Gpu(), *scratch,
                                          p.compositeOp, p.opacity, 0, nullptr,
                                          region)) {
                        ReportDeviceFallback(p.name, gpu->LastError());
                        return false;
                    }
                }
                MarkGpuDrawRect(p.dst, p.clip);
                ++WarpDraws();
                NoteTakeover(p.name);
                static std::set<std::string> announcedComposite;
                if(announcedComposite.insert(p.name).second)
                    std::fprintf(
                        stderr,
                        "[gpu] 接管 %s（任意几何：warp 至暂存纹理 + 逐位整数"
                        "混合）\n",
                        p.name.c_str());
                return true;
            }

            // 只读诊断（t15 单测用）：把 `IsPureOverwrite` 的判定原样暴露出来，
            // 好让"FillARGB 该不该跳过目标物化"这件事被断言钉住。只做字符串/
            // 指针比较，不落笔、不改状态，也不进任何生产路径。
            static bool WouldSkipTargetRead(iTVPRenderMethod *method,
                                            iTVPTexture2D *target,
                                            iTVPTexture2D *source) {
                if(!source)
                    return IsPureOverwrite(method, target,
                                           tRenderTexRectArray());
                tRenderTexRectArray::Element tex[1] = {
                    tRenderTexRectArray::Element(source, tTVPRect())
                };
                return IsPureOverwrite(method, target,
                                       tRenderTexRectArray(tex));
            }

            // 软件 rcsrc 的口径：外接矩形按 (min, max+1) 取再钳到纹理尺寸。
            static void SampleBounds(const tTVPPointD quad[4], int texW,
                                     int texH, int &x, int &y, int &w, int &h) {
                int left = 0x7FFFFFFF, top = 0x7FFFFFFF, right = -0x7FFFFFFF,
                    bottom = -0x7FFFFFFF;
                for(int i = 0; i < 4; ++i) {
                    const int px = static_cast<int>(quad[i].x);
                    const int py = static_cast<int>(quad[i].y);
                    left = std::min(left, px);
                    top = std::min(top, py);
                    right = std::max(right, px + 1);
                    bottom = std::max(bottom, py + 1);
                }
                left = std::max(left, 0);
                top = std::max(top, 0);
                right = std::min(right, texW);
                bottom = std::min(bottom, texH);
                x = left;
                y = top;
                w = std::max(right - left, 1);
                h = std::max(bottom - top, 1);
            }

            // 四边形布局检查：6 点（LT,RT,LB | RT,LB,RB）。
            static bool SameQuadLayout(const tTVPPointD *pt) {
                return IsDoubleEqual(pt[1].x, pt[3].x) &&
                    IsDoubleEqual(pt[1].y, pt[3].y) &&
                    IsDoubleEqual(pt[2].x, pt[4].x) &&
                    IsDoubleEqual(pt[2].y, pt[4].y);
            }

            // 任意几何的三角形入口：只在"两个三角形构成一个四边形"时接（软件
            // 的任意三角形列表走逐三角形 stretch，语义不同，如实回退并计数）。
            // 任意几何的三角形入口：只在"两个三角形构成一个四边形"时接（软件
            // 的任意三角形列表走逐三角形 stretch，语义不同，如实回退并计数）。
            bool TryGpuWarpTriangles(iTVPRenderMethod *method, int nTriangles,
                                     iTVPTexture2D *target,
                                     iTVPTexture2D *reftar,
                                     const tTVPRect &rcclip,
                                     const tTVPPointD *pttar,
                                     const tRenderTexQuadArray &textures) {
                if(!method)
                    return false;
                const std::string &name = method->GetName();
                if(textures.size() != 1 || nTriangles != 2) {
                    NoteFallback(FallbackKind::FreeGeom, name);
                    return false;
                }
                const tTVPPointD *d = pttar;
                const tTVPPointD *s = textures[0].second;
                if(!d || !s || !SameQuadLayout(d) || !SameQuadLayout(s)) {
                    NoteFallback(FallbackKind::FreeGeom, name);
                    return false;
                }
                // 与软件同一角点约定：LT/RT(+1,0)/RB(+1,+1)/LB(0,+1)。
                const tTVPPointD dstQuad[4] = { d[0], d[1], d[5], d[2] };
                const tTVPPointD srcQuad[4] = { s[0],
                                                { s[1].x + 1.0, s[1].y },
                                                { s[5].x + 1.0, s[5].y + 1.0 },
                                                { s[2].x, s[2].y + 1.0 } };
                // 源裁剪：软件在源四边形是矩形时裁到外接矩形并在里面采样
                // （裁掉的部分采样为 0）；否则用整张源纹理。
                int sampleX = 0, sampleY = 0;
                int sampleW = static_cast<int>(textures[0].first->GetWidth());
                int sampleH = static_cast<int>(textures[0].first->GetHeight());
                const bool srcRect = IsDoubleEqual(s[0].y, s[1].y) &&
                    IsDoubleEqual(s[1].x, s[5].x) &&
                    IsDoubleEqual(s[0].x, s[2].x) &&
                    IsDoubleEqual(s[2].y, s[5].y);
                if(srcRect)
                    SampleBounds(srcQuad, sampleW, sampleH, sampleX, sampleY,
                                 sampleW, sampleH);
                PreparedWarp prepared;
                if(!PrepareWarpQuad(method, target, textures[0].first, rcclip,
                                    dstQuad, srcQuad, sampleX, sampleY, sampleW,
                                    sampleH, prepared))
                    return false;
                return DrawPreparedQuad(prepared);
            }

            bool TryGpuWarpPerspective(iTVPRenderMethod *method, int nQuads,
                                       iTVPTexture2D *target,
                                       const tTVPRect &rcclip,
                                       const tTVPPointD *pttar,
                                       const tRenderTexQuadArray &textures) {
                if(!method)
                    return false;
                const std::string &name = method->GetName();
                if(textures.size() != 1 || nQuads < 1) {
                    NoteFallback(FallbackKind::FreeGeom, name);
                    return false;
                }
                const tTVPPointD *dstpt = pttar;
                const tTVPPointD *srcpt = textures[0].second;
                if(!dstpt || !srcpt) {
                    NoteFallback(FallbackKind::FreeGeom, name);
                    return false;
                }
                // 先把所有四边形都校验并构造好，全部通过再统一落笔：只要有一个
                // 奇异/不支持，整条回退软件；否则已经画好的四边形会和软件的整幅
                // 重画叠在一起（双重混合）。
                const int texW =
                    static_cast<int>(textures[0].first->GetWidth());
                const int texH =
                    static_cast<int>(textures[0].first->GetHeight());
                std::vector<PreparedWarp> prepared(static_cast<size_t>(nQuads));
                for(int i = 0; i < nQuads; ++i) {
                    const tTVPPointD *d = dstpt + i * 4;
                    const tTVPPointD *s = srcpt + i * 4;
                    // 与软件同一角点约定（数组顺序是 LT,RT,LB,RB）：
                    const tTVPPointD dstQuad[4] = { d[0], d[1], d[3], d[2] };
                    const tTVPPointD srcQuad[4] = { s[0],
                                                    { s[1].x + 1.0, s[1].y },
                                                    { s[3].x + 1.0,
                                                      s[3].y + 1.0 },
                                                    { s[2].x, s[2].y + 1.0 } };
                    // 软件这条路径始终用整张源纹理（不裁剪）。
                    if(!PrepareWarpQuad(method, target, textures[0].first,
                                        rcclip, dstQuad, srcQuad, 0, 0, texW,
                                        texH, prepared[static_cast<size_t>(i)]))
                        return false;
                }
                for(auto &p : prepared)
                    if(!DrawPreparedQuad(p))
                        return false;
                return true;
            }

            void OperateRect(iTVPRenderMethod *method, iTVPTexture2D *tar,
                             iTVPTexture2D *reftar, const tTVPRect &rctar,
                             const tRenderTexRectArray &textures) override {
                gLastRefusedKind = FallbackKind::KindCount;
                gLastRefusedMethod.clear();
                // 哪些笔必须先问 GPU：
                //   * gpuAuthority（默认跟随 GPU_COPY）：完成路径已经是 GPU
                //   权威，图层
                //     像素常驻 GPU、CPU 侧只按需物化。此时 AlphaBlend / Copy /
                //     CopyColor / Fill* 这一族是**完成路径本身**，不是"可选
                //     加速"——漏给软件就要为每一笔回读目标、上传结果，CPU
                //     镜像也永远物化不完。
                //   * KRKR2_GPU_COPY：显式的旧开关，单独打开时覆盖范围与
                //     gpuAuthority 相同（保留给"权威关掉、只想要加速"的配置）。
                //   * 缩放请求不受两者限制：Linear/Cubic 的权重重采样与
                //     AlphaBlend_d、文字合成同类，属于一致性能力（不接管就得
                //     整条丢给软件 Resize）。
                const bool tryCopy =
                    gpuCopy || gpuAuthority || WantsScaledBlit(rctar, textures);
                if(tryCopy &&
                   (TryGpuFill(method, tar, rctar) ||
                    TryGpuCopy(method, tar, rctar, textures)))
                    return;
                if(TryGpuAlphaD(method, tar, rctar, textures))
                    return;
                // 通用转场（UnivTransBlend 的 lerp 路径）：三纹理 + 规则掩码，
                // 目标是纯写。与 AlphaBlend_d 一样属于一致性能力，不受
                // KRKR2_GPU_COPY 开关限制。
                if(TryGpuUnivTrans(method, tar, rctar, textures))
                    return;
                // 单纹理整数算子（RemoveConstOpacity / AdjustGamma* /
                // AlphaToAdditiveAlpha / AdditiveAlphaToAlpha / DoGrayScale /
                // BoxBlur*）：与 AlphaBlend_d 一样是一致性能力，不受
                // KRKR2_GPU_COPY 开关限制。
                if(TryGpuFilter(method, tar, reftar, rctar, textures))
                    return;
                // 文字合成（ApplyColorMap 族 / RemoveOpacity）：源是 8bit
                // 覆盖率纹理，不受 KRKR2_GPU_COPY 开关限制（和 AlphaBlend_d
                // 一样 是一致性修正，不是可选加速）。
                if(TryGpuColorMap(method, tar, rctar, textures))
                    return;
                // 未接管的双源调用缺少合适的算子形状。保留各路径已记录的
                // 具体拒绝类别，例如 SD 的别名或着色器的参数错误。
                if(method && textures.size() == 2 &&
                   IsSupportedName(method->GetName()) &&
                   gLastRefusedKind == FallbackKind::KindCount) {
                    NoteFallback(FallbackKind::Geometry, method->GetName());
                }
                // 走到这里说明这一笔没能接管。如果它是带 color/alpha_threshold
                // 的一笔，软件侧不认识这两个参数、回退会**静默丢掉**它们（画面
                // 与"带颜色的期望"不同），必须记一类回退让它可见。
                if(auto *params = AsBlendParams(method); params &&
                   (params->SourceColor() != 0 ||
                    params->AlphaThreshold() >= 0))
                    NoteFallback(FallbackKind::BlendColorDropped,
                                 method->GetName());
                if(Query().active)
                    return; // 预判：不会接管（类别已由 NoteFallback 记进
                            // Query）
                {
                    // 落笔前只物化这次要读的矩形，落笔后只标这块脏。
                    // "Copy" 是裸 memcpy（tTVPRenderMethod_DirectCopy）：目标
                    // 旧内容会被整块盖掉，不必先回读。目标同时出现在源里的
                    // 自拷贝不能走这条捷径。
                    if(CpuCompositionRefusedProbe(method))
                        return; // 预判：不落笔
                    RefuseCpuComposition(method, rctar, "OperateRect");
                }
            }
            bool ApplyLightContrast(iTVPTexture2D *target,
                                    const uint8_t table[256]) override {
                auto *dst = AsHybrid(target);
                if(!dst || dst->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, "ApplyLightContrast");
                    return false;
                }
                if(!gpu) {
                    ReportDeviceFallback("ApplyLightContrast", "no GPU device");
                    return false;
                }
                if(!dst->EnsureGpu()) {
                    ReportDeviceFallback("ApplyLightContrast",
                                         gpu->LastError());
                    return false;
                }
                uint8_t tables[768];
                for(int i = 0; i < 256; ++i) {
                    tables[i] = table[i];
                    tables[256 + i] = table[i];
                    tables[512 + i] = table[i];
                }
                const int w = dst->GetWidth();
                const int h = dst->GetHeight();
                if(!gpu->Filter(*dst->Gpu(),
                                krkr::sdl::gpu::FilterOp::LightContrast, 0, 0,
                                w, h, tables, 0)) {
                    ReportDeviceFallback("ApplyLightContrast",
                                         gpu->LastError());
                    return false;
                }
                MarkGpuDrawRect(dst, tTVPRect(0, 0, w, h));
                NoteTakeover("ApplyLightContrast");
                return true;
            }

            bool ApplyGaussianBlur(iTVPTexture2D *target, int radius,
                                   const float *weights) override {
                auto *dst = AsHybrid(target);
                if(!dst || dst->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, "ApplyGaussianBlur");
                    return false;
                }
                if(!gpu) {
                    ReportDeviceFallback("ApplyGaussianBlur", "no GPU device");
                    return false;
                }
                if(!dst->EnsureGpu()) {
                    ReportDeviceFallback("ApplyGaussianBlur", gpu->LastError());
                    return false;
                }
                if(!gpu->GaussianBlur(*dst->Gpu(), radius, weights)) {
                    ReportDeviceFallback("ApplyGaussianBlur", gpu->LastError());
                    return false;
                }
                MarkGpuDrawRect(
                    dst, tTVPRect(0, 0, dst->GetWidth(), dst->GetHeight()));
                NoteTakeover("ApplyGaussianBlur");
                return true;
            }

            bool MeshCopy(iTVPTexture2D *dstTex, iTVPTexture2D *srcTex,
                          const tTVPRect &dstClip, const tTVPRect &srcRect,
                          const tTVPPointD *points, int divX, int divY,
                          bool linear) override {
                auto *dst = AsHybrid(dstTex);
                auto *src = AsHybrid(srcTex);
                if(!dst || !src || dst->GetFormat() != TVPTextureFormat::RGBA ||
                   src->GetFormat() != TVPTextureFormat::RGBA || !gpu) {
                    return false;
                }
                if(!dst->EnsureGpu() || !src->EnsureGpu()) {
                    return false;
                }
                if(!gpu->WarpMeshCopy(*dst->Gpu(), *src->Gpu(), dstClip,
                                      srcRect, points, divX, divY, linear)) {
                    return false;
                }
                MarkGpuDrawRect(dst, dstClip);
                NoteTakeover("MotionMeshCopy");
                return true;
            }

            bool MaskAlpha(iTVPTexture2D *dstTex, iTVPTexture2D *srcTex,
                           const tTVPRect &dstRect, const tTVPRect &srcRect,
                           int threshold, int flags, int stencilType) override {
                auto *dst = AsHybrid(dstTex);
                auto *src = AsHybrid(srcTex);
                if(!dst || !src || dst->GetFormat() != TVPTextureFormat::RGBA ||
                   src->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, "MotionAlphaMask");
                    return false;
                }
                if(!gpu) {
                    ReportDeviceFallback("MotionAlphaMask", "no GPU device");
                    return false;
                }
                if(!dst->EnsureGpu() || !src->EnsureGpu()) {
                    ReportDeviceFallback("MotionAlphaMask", gpu->LastError());
                    return false;
                }
                const int width = dstRect.get_width();
                const int height = dstRect.get_height();
                if(width <= 0 || height <= 0)
                    return true;
                if(!gpu->MaskAlpha(*dst->Gpu(), *src->Gpu(), dstRect.left,
                                   dstRect.top, srcRect.left, srcRect.top,
                                   width, height, threshold, flags,
                                   stencilType)) {
                    ReportDeviceFallback("MotionAlphaMask", gpu->LastError());
                    return false;
                }
                MarkGpuDrawRect(dst, dstRect);
                NoteTakeover("MotionAlphaMask");
                return true;
            }

            // 9-patch：九区拉伸/拷贝全部在 GPU 上完成（见 Device::Patch9）。
            bool Copy9Patch(iTVPTexture2D *dstTex, iTVPTexture2D *srcTex,
                            tjs_int srcWidth, tjs_int srcHeight,
                            tjs_int dstWidth, tjs_int dstHeight,
                            const tTVPRect &scale) override {
                auto *dst = AsHybrid(dstTex);
                auto *src = AsHybrid(srcTex);
                if(!dst || !src || dst->GetFormat() != TVPTextureFormat::RGBA ||
                   src->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, "Copy9Patch");
                    return false;
                }
                if(!gpu) {
                    ReportDeviceFallback("Copy9Patch", "no GPU device");
                    return false;
                }
                if(!dst->EnsureGpu() || !src->EnsureGpu()) {
                    ReportDeviceFallback("Copy9Patch", gpu->LastError());
                    return false;
                }
                krkr::sdl::gpu::Patch9Geometry geometry;
                geometry.SrcWidth = static_cast<int>(srcWidth);
                geometry.SrcHeight = static_cast<int>(srcHeight);
                geometry.DstWidth = static_cast<int>(dstWidth);
                geometry.DstHeight = static_cast<int>(dstHeight);
                geometry.ScaleLeft = static_cast<int>(scale.left);
                geometry.ScaleTop = static_cast<int>(scale.top);
                geometry.ScaleRight = static_cast<int>(scale.right);
                geometry.ScaleBottom = static_cast<int>(scale.bottom);
                if(!gpu->Patch9(*dst->Gpu(), *src->Gpu(), geometry)) {
                    ReportDeviceFallback("Copy9Patch", gpu->LastError());
                    return false;
                }
                MarkGpuDrawRect(dst, tTVPRect(0, 0, dstWidth, dstHeight));
                NoteTakeover("Copy9Patch");
                return true;
            }

            // t40：预判一次 OperateRect。**复用同一份派发**：把查询标记打开后
            // 调自己的 OperateRect，Try* 会在落笔前 return true、软件出口直接
            // 返回；回退类别由 NoteFallback 记进 Query()。
            krkr::sdl::gpu::TakeOverProbe ProbeRect(iTVPRenderMethod *method,
                                                    iTVPTexture2D *target,
                                                    const tTVPRect &rctar,
                                                    iTVPTexture2D *src,
                                                    const tTVPRect &rcsrc) {
                krkr::sdl::gpu::TakeOverProbe result;
                // 输入硬化：这些形状一律安全返回 false，绝不落到下游（历史
                // 上"目标 640x480 + 源 120x80"会让硬件进程直接退出——预判在
                // 查询模式下仍走到了真实的重采样路径）。
                if(!method || !target || !src)
                    return result;
                if(target->GetFormat() != TVPTextureFormat::RGBA)
                    return result;
                if(rcsrc.get_width() <= 0 || rcsrc.get_height() <= 0 ||
                   rctar.get_width() <= 0 || rctar.get_height() <= 0)
                    return result;
                if(rcsrc.left < 0 || rcsrc.top < 0 ||
                   rcsrc.right > static_cast<tjs_int>(src->GetWidth()) ||
                   rcsrc.bottom > static_cast<tjs_int>(src->GetHeight()))
                    return result;
                QueryState &query = Query();
                if(query.active) // 嵌套查询：不支持，原样返回
                    return result;
                query.active = true;
                query.taken = false;
                query.kind = FallbackKind::KindCount;
                query.name.clear();
                // 预判绝不能把引擎异常（如矩形的 "Out of
                // Rectangle"）抛给调用方： 公共查询接口必须"安全返回
                // false"，否则插件侧就是进程退出。
                try {
                    std::pair<iTVPTexture2D *, tTVPRect> textures[1] = {
                        { src, rcsrc }
                    };
                    OperateRect(method, target, target, rctar,
                                tRenderTexRectArray(textures));
                } catch(...) {
                    std::fprintf(stderr,
                                 "[probe] 引擎异常已捕获，按不接管返回\n");
                    query.active = false;
                    query.kind = FallbackKind::KindCount;
                    query.name.clear();
                    return krkr::sdl::gpu::TakeOverProbe{};
                }
                result.willTakeOver = query.taken;
                if(!result.willTakeOver &&
                   query.kind != FallbackKind::KindCount)
                    result.fallback = FallbackKindName(query.kind);
                query.active = false;
                query.kind = FallbackKind::KindCount;
                query.name.clear();
                return result;
            }

            // t42：三角/透视形状的预判。与 ProbeRect 同一套机制（查询模式 +
            // NoteFallback 只记不计数），只是跑的是 OperateTriangles 那条派发
            // （TryRectTriangles →
            // TryGpuWarpTriangles），判据与真实三角绘制一致。
            krkr::sdl::gpu::TakeOverProbe
            ProbeTriangles(iTVPRenderMethod *method, iTVPTexture2D *target,
                           const tTVPRect &rcclip, const tTVPPointD *pttar,
                           iTVPTexture2D *src, const tTVPRect &rcsrc) {
                krkr::sdl::gpu::TakeOverProbe result;
                if(!method || !target || !src || !pttar)
                    return result;
                if(target->GetFormat() != TVPTextureFormat::RGBA)
                    return result;
                if(rcsrc.get_width() <= 0 || rcsrc.get_height() <= 0 ||
                   rcclip.get_width() <= 0 || rcclip.get_height() <= 0)
                    return result;
                if(rcsrc.left < 0 || rcsrc.top < 0 ||
                   rcsrc.right > static_cast<tjs_int>(src->GetWidth()) ||
                   rcsrc.bottom > static_cast<tjs_int>(src->GetHeight()))
                    return result;
                QueryState &query = Query();
                if(query.active)
                    return result;
                query.active = true;
                query.taken = false;
                query.kind = FallbackKind::KindCount;
                query.name.clear();
                try {
                    tRenderTexQuadArray::Element tex[1] = {
                        tRenderTexQuadArray::Element(src, pttar)
                    };
                    OperateTriangles(method, 1, target, target, rcclip, pttar,
                                     tRenderTexQuadArray(tex));
                } catch(...) {
                    std::fprintf(stderr,
                                 "[probe] 引擎异常已捕获，按不接管返回\n");
                    query.active = false;
                    query.kind = FallbackKind::KindCount;
                    query.name.clear();
                    return krkr::sdl::gpu::TakeOverProbe{};
                }
                result.willTakeOver = query.taken;
                if(!result.willTakeOver &&
                   query.kind != FallbackKind::KindCount)
                    result.fallback = FallbackKindName(query.kind);
                query.active = false;
                query.kind = FallbackKind::KindCount;
                query.name.clear();
                return result;
            }

            void
            OperateTriangles(iTVPRenderMethod *method, int nTriangles,
                             iTVPTexture2D *target, iTVPTexture2D *reftar,
                             const tTVPRect &rcclip, const tTVPPointD *pttar,
                             const tRenderTexQuadArray &textures) override {
                gLastRefusedKind = FallbackKind::KindCount;
                gLastRefusedMethod.clear();
                if(TryRectTriangles(method, nTriangles, target, reftar, rcclip,
                                    pttar, textures))
                    return;
                if(TryGpuWarpTriangles(method, nTriangles, target, reftar,
                                       rcclip, pttar, textures))
                    return;
                {
                    // 三角形/透视的源被软件整张读走（GetPixelData），只有目标
                    // 能按矩形收敛：落笔只在 rcclip 内。
                    //
                    // Copy 例外：它不读目标。软件把源 warp 成一张 rcclip 尺寸
                    // 的临时图再整块 memcpy 到目标（WarpPerspective 覆盖整个
                    // clip，四边形外按同一映射外推、越界采 0），目标旧内容从不
                    // 参与运算。所以那块不必先回读——与 OperateRect 的
                    // overwritesTarget 同一口径。E-mote 的顶点 Copy 每帧上万
                    // 笔，整块回读是 [gpu-stats] readbacks 的大头。
                    if(CpuCompositionRefusedProbe(method))
                        return; // 预判：不落笔
                    RefuseCpuComposition(method, rcclip, "OperateTriangles");
                }
            }
            void
            OperatePerspective(iTVPRenderMethod *method, int nQuads,
                               iTVPTexture2D *target, iTVPTexture2D *reftar,
                               const tTVPRect &rcclip, const tTVPPointD *pttar,
                               const tRenderTexQuadArray &textures) override {
                gLastRefusedKind = FallbackKind::KindCount;
                gLastRefusedMethod.clear();
                // 不再有"轴对齐矩形快路径"：软件自己的矩形分支对四点布局
                // 会算出零宽矩形、TVPIntersectRect 失败后照样落到
                // WarpPerspective，所以顶点管线才是与软件同一条路（1:1 与
                // 缩放都对）。
                if(TryGpuWarpPerspective(method, nQuads, target, rcclip, pttar,
                                         textures))
                    return;
                {
                    if(CpuCompositionRefusedProbe(method))
                        return; // 预判：不落笔
                    RefuseCpuComposition(method, rcclip, "OperatePerspective");
                }
            }

        private:
            iTVPTexture2D *Wrap(iTVPTexture2D *base,
                                int flags = RENDER_CREATE_TEXTURE_FLAG_ANY) {
                // RGBA 图层会被 GPU 合成；Gray(8bpp) 是文字覆盖率纹理，
                // 由 ApplyColorMap 族在 GPU 上采样。其他格式继续走软件。
                if(!base) {
                    return base;
                }
                if(base->GetFormat() != TVPTextureFormat::RGBA &&
                   base->GetFormat() != TVPTextureFormat::Gray)
                    return base;
                if(!deviceTried) {
                    deviceTried = true;
                    if(!SDL_WasInit(SDL_INIT_VIDEO))
                        SDL_InitSubSystem(SDL_INIT_VIDEO);
                    // 与窗口呈现共用同一台设备：宿主会拿这台设备的命令缓冲
                    // 采样这里创建的纹理，跨设备采样是 SDL 未定义行为。
                    gpu = krkr::sdl::gpu::AcquireSharedDevice();
                    if(gpu)
                        std::fprintf(stderr,
                                     "[gpu] compositor uses shared device "
                                     "handle=%p\n",
                                     gpu->Handle());
                }
                if(gpu) {
                    auto *hybrid =
                        new krkr::sdl::gpu::HybridTexture(*gpu, base);
                    base->Release(); // HybridTexture 已取得自己的引用。
                    hybrid->SetGpuAuthority(
                        dropCpuPixels &&
                        !(flags & RENDER_CREATE_TEXTURE_FLAG_KEEP_CPU));
                    return hybrid;
                }
                return base;
            }

            static krkr::sdl::gpu::HybridTexture *AsHybrid(iTVPTexture2D *t) {
                return dynamic_cast<krkr::sdl::gpu::HybridTexture *>(t);
            }

            // 算子族分类（t27 §3.5 的八族；t28 的按族计数用同一份判据）。
            //
            // Warp 不看方法名：整条顶点管线（OperateTriangles/Perspective）都算
            // Warp 族——它回退的原因是"几何路径没搬到 GPU"，不是某个混合算子。
            // 其余按方法名归类；认不出来的混合一律归 AlphaBlend（回退类别里
            // 也确实是混合没接管），不新造族。
            static krkr::sdl::gpu::OpFamily
            ClassifyOpFamily(const std::string &name, bool warpPath) {
                using krkr::sdl::gpu::OpFamily;
                if(warpPath)
                    return OpFamily::Warp;
                if(name.rfind("Ps", 0) == 0)
                    return OpFamily::Ps;
                if(name == "FillARGB" || name == "FillColor" ||
                   name == "FillMask")
                    return OpFamily::Fill;
                if(name == "Copy" || name == "CopyColor" ||
                   name == "CopyMask" || name == "CopyOpaqueImage")
                    return OpFamily::Copy;
                if(name.find("_SD") != std::string::npos)
                    return OpFamily::SD;
                if(name == "ApplyColorMap" || name == "ApplyColorMap_d" ||
                   name == "ApplyColorMap_a" || name == "RemoveOpacity")
                    return OpFamily::ColorMap;
                if(name == "DoGrayScale" || name == "AdjustGamma" ||
                   name == "AdjustGamma_a" || name == "AlphaToAdditiveAlpha" ||
                   name == "AdditiveAlphaToAlpha" ||
                   name == "RemoveConstOpacity" || name == "BoxBlur" ||
                   name == "BoxBlurAlpha")
                    return OpFamily::Filter;
                return OpFamily::AlphaBlend;
            }

            // GPU 绘制落笔之后标脏：只标这次真正写到的矩形。
            //
            // 整层标脏是"整层回读 + 整层重传"的源头：一笔 32x32 的字形绘制会
            // 让整张 1280x720 图层（3.5MB）被当成全脏。这里按实际矩形记账，
            // 回读与上传都只搬那块。矩形覆盖整张时走 MarkGpuModified——那条
            // 路径还会按 GPU 权威策略释放 CPU 镜像。
            static void MarkGpuDrawRect(krkr::sdl::gpu::HybridTexture *dst,
                                        const tTVPRect &rc) {
                if(!dst)
                    return;
                const int left = std::min(rc.left, rc.right);
                const int top = std::min(rc.top, rc.bottom);
                const int right = std::max(rc.left, rc.right);
                const int bottom = std::max(rc.top, rc.bottom);
                if(left <= 0 && top <= 0 &&
                   right >= static_cast<int>(dst->GetWidth()) &&
                   bottom >= static_cast<int>(dst->GetHeight()))
                    dst->MarkGpuModified();
                else
                    dst->MarkGpuModifiedRect(rc);
            }
            // 同上，入参是双采样混合的绘制区域（w/h 为 0 表示整张）。
            static void
            MarkGpuDrawRegion(krkr::sdl::gpu::HybridTexture *dst,
                              const krkr::sdl::gpu::BlendRegion &region) {
                if(!dst)
                    return;
                if(region.w <= 0 || region.h <= 0) {
                    dst->MarkGpuModified();
                    return;
                }
                MarkGpuDrawRect(dst,
                                tTVPRect(region.x, region.y,
                                         region.x + region.w,
                                         region.y + region.h));
            }

            // 软件回退落笔的括号（RAII）：把"这一笔会读/写哪些矩形"告诉双驻留
            // 纹理，让它只物化这几块、只把这几个矩形标脏。没有这个括号，
            // 一次 40x12 的字形落笔会整层回读（3.5MB）+ 整层重传（3.5MB）。
            //
            // 只在真正落到软件的那三个出口处开：OperateRect 带目标矩形与每个
            // 源矩形；三角形/透视的源会被软件整张读走（GetPixelData），所以只
            // 括目标（源的整层物化由纹理自己兜底）。
            //
            // 矩形外扩 2 像素：软件采样（Linear/Cubic）在矩形边缘会读相邻像素，
            // 外扩后这些邻居也是新值；写只会落在矩形内，外扩只是多标一点脏。
            // 这一笔是否**只写目标、从不读它**（纯覆写）：回读目标纯属白搬。
            //
            // 软件实现里只有一个：bmCopy 的
            // `Copy`（`tTVPRenderMethod_DirectCopy`） ——裸
            // memcpy，整块盖掉目标含 alpha，从不读目标。目标同时出现在源里的
            // 自拷贝不算（软件会读到它）。
            //
            // "FillARGB" **不算**：`TVPFillARGB` 本身确实四通道全写、不读目标，
            // 但 `tTVPBaseBitmap::Fill` 那条路径先走 `GetTextureForRender` →
            // `Independ()` 把 CPU 镜像**整幅拷贝**成新纹理，跳过
            // `EnsureCpuRect` 后镜像里"待回读"的矩形还是陈旧值，会被这条拷贝
            // 变成新纹理的权威内容——于是目标矩形之外变陈。t8 试过、t12 撤回：
            // 默认档无头截帧 `shot-9-opening-late` 与 software 稳定差 57 px /
            // max_delta 181（bbox x355-1034 y270-284），撤回后两跑均 0 px；
            // 回归钉子见
            // `tests/unit/core/visual/backend/sdlgpu/fill_materialize_test.cpp`。
            // （函数体内还有一份同样内容的就地说明，判据本身以代码为准。）
            //
            // 矩形数组（tRenderTexRectArray）与四边形数组（tRenderTexQuadArray）
            // 都是 .first = 纹理，用一个模板吃两种。
            template <typename TexArray>
            static bool IsPureOverwrite(iTVPRenderMethod *method,
                                        iTVPTexture2D *target,
                                        const TexArray &textures) {
                if(!method)
                    return false;
                // 只收 bmCopy 的 "Copy"；FillARGB 为什么不算见函数上方注释块。
                const std::string &name = method->GetName();
                if(name != "Copy")
                    return false;
                // Copy 的目标同时出现在源里时软件会读到它，不能算纯覆写。
                for(size_t i = 0; i < textures.size(); ++i)
                    if(textures[i].first == target)
                        return false;
                return true;
            }


            // 渲染方法名到 GPU 双采样算子的映射。名字全部取自
            // cpp/core/visual/RenderManager.cpp 里真实注册的方法表：注册用
            // REGISER_BLEND_4 时非 _o 路径用的是 *_HDA 那一支，因此这里对应
            // 的算子都按"保目标 alpha"的软件语义实现。
            static bool LookupDstBlend(const std::string &name,
                                       krkr::sdl::gpu::DstBlendOp &op) {
                using krkr::sdl::gpu::DstBlendOp;
                static const struct {
                    const char *name;
                    DstBlendOp op;
                } kTable[] = {
                    { "ScreenBlend", DstBlendOp::Screen },
                    { "MulBlend", DstBlendOp::MulBlend },
                    { "MulBlend_HDA", DstBlendOp::MulBlendHda },
                    { "SubBlend", DstBlendOp::SubBlend },
                    { "ColorDodgeBlend", DstBlendOp::ColorDodgeBlend },
                    { "PsAlphaBlend", DstBlendOp::PsAlpha },
                    { "PsAddBlend", DstBlendOp::PsAdd },
                    { "PsSubBlend", DstBlendOp::PsSub },
                    { "PsMulBlend", DstBlendOp::PsMul },
                    { "PsScreenBlend", DstBlendOp::PsScreen },
                    { "PsLightenBlend", DstBlendOp::PsLighten },
                    { "PsDarkenBlend", DstBlendOp::PsDarken },
                    { "PsDiffBlend", DstBlendOp::PsDiff },
                    { "PsSoftLightBlend", DstBlendOp::PsSoftLight },
                    { "PsColorDodgeBlend", DstBlendOp::PsColorDodge },
                    { "PsColorBurnBlend", DstBlendOp::PsColorBurn },
                    { "PsOverlayBlend", DstBlendOp::PsOverlay },
                    { "PsHardLightBlend", DstBlendOp::PsHardLight },
                    { "PsColorDodge5Blend", DstBlendOp::PsColorDodge5 },
                    { "PsDiff5Blend", DstBlendOp::PsDiff5 },
                    { "PsExclusionBlend", DstBlendOp::PsExclusion },
                    { "CopyOpaqueImage", DstBlendOp::CopyOpaque },
                    { "CopyMask", DstBlendOp::CopyMask },
                    // 目标 alpha 修正类（sopa 表 + 改写目标 alpha）
                    { "ConstAlphaBlend_d", DstBlendOp::ConstAlphaBlendD },
                    { "ConstAlphaBlend_a", DstBlendOp::ConstAlphaBlendA },
                    { "ConstAlphaBlend_SD", DstBlendOp::ConstAlphaBlendSd },
                    { "ConstAlphaBlend_SD_a", DstBlendOp::ConstAlphaBlendSdA },
                    { "ConstAlphaBlend_SD_d", DstBlendOp::ConstAlphaBlendSdD },
                    // AlphaBlend_SD：软件侧是 tTVPRenderMethod_BltWithOpa_SD
                    // （RenderManager.cpp 注册于 "AlphaBlend_SD"），即
                    // **单纹理 Blt**：PartialFill 调
                    // FuncWithOpa(dst, dst, src, w, opa)，也就是拿目标行当
                    // src1、传入纹理当 src2，走 TVPConstAlphaBlend_SD —— 与
                    // ConstAlphaBlend_SD*（TransBlt，拿两个纹理）不是一套 ABI。
                    // 因此这里归到"读目标的单源单采样算子"（与 AlphaBlend_d
                    // 同类），由 TryGpuCopy 的 dstBlend 分支用目标快照实现；
                    // 不能进 IsSdBlend，否则会把 textures[1] 当成目标操作数，
                    // 与软件（忽略 textures[1]、读目标）结果不同，
                    // 而且软件侧那一路还会踩 BaseBlt 的 _tar==_dst 断言。
                    { "AlphaBlend_SD", DstBlendOp::AlphaBlendSd },
                    { "AlphaBlend_a", DstBlendOp::AlphaBlendA },
                    { "PerspectiveAlphaBlend_a", DstBlendOp::AlphaBlendA },
                    { "AdditiveAlphaBlend_a", DstBlendOp::AdditiveAlphaBlendA },
                    // bmCopy 带不透明度（opa<255）时引擎选的名字。opa==255 走
                    // Copy/CopyColor，不会落到这里，所以不需要额外分支。
                    { "ConstAlphaBlend", DstBlendOp::ConstAlphaBlend },
                };
                for(const auto &e : kTable) {
                    if(name == e.name) {
                        op = e.op;
                        return true;
                    }
                }
                return false;
            }

            // SD 类方法（TransBlt + ConstAlphaBlend_SD*）在软件侧拿两个纹理：
            // textures[0]=src1、textures[1]=dst，输出只由这两个决定。
            static bool IsSdBlend(krkr::sdl::gpu::DstBlendOp op) {
                using krkr::sdl::gpu::DstBlendOp;
                return op == DstBlendOp::ConstAlphaBlendSd ||
                    op == DstBlendOp::ConstAlphaBlendSdA ||
                    op == DstBlendOp::ConstAlphaBlendSdD;
            }

            // GPU 侧"打算接管"的方法名集合：只有这些名字的几何/参数拒绝才计入
            // 回退统计。完全没实现的算子（UnivTransBlend、FillARGB 之外的
            // 填充等）不算回退——那是"未支持"，由 scene_matrix 如实标注，
            // 混进回退统计只会掩盖真正的阻断点。
            static bool IsSupportedName(const std::string &name) {
                if(name == "AlphaBlend_d" || name == "FillARGB" ||
                   name == "FillColor" || name == "ConstAlphaBlend" ||
                   name == "FillMask" || name == "ConstColorAlphaBlend" ||
                   name == "ConstColorAlphaBlend_d" ||
                   name == "ConstColorAlphaBlend_a" || name == "Copy" ||
                   name == "CopyColor" || name == "AlphaBlend" ||
                   name == "AdditiveAlphaBlend" || name == "AddBlend" ||
                   name == "DarkenBlend" || name == "LightenBlend" ||
                   name == "ScreenBlend" || name == "ApplyColorMap" ||
                   name == "ApplyColorMap_d" || name == "ApplyColorMap_a" ||
                   name == "RemoveOpacity" || name == "RemoveConstOpacity" ||
                   name == "AdjustGamma" || name == "AdjustGamma_a" ||
                   name == "AlphaToAdditiveAlpha" ||
                   name == "AdditiveAlphaToAlpha" || name == "DoGrayScale" ||
                   name == "BoxBlur" || name == "BoxBlurAlpha")
                    return true;
                krkr::sdl::gpu::DstBlendOp op;
                return LookupDstBlend(name, op);
            }

            // 取渲染方法的 opacity。各方法类的参数 id 不统一，必须走
            // EnumParameterID；取不到就返回 false，调用方按参数缺失回退
            // （不能静默按 255 处理，否则 opa<255 会被画成不透明）。
            static bool MethodOpacity(iTVPRenderMethod *method, int &opa) {
                if(!method)
                    return false;
                const int id = method->EnumParameterID("opacity");
                if(id < 0)
                    return false;
                return method->QueryParameterOpa(id, opa);
            }

            static void ReportOpacityFallback(const std::string &name) {
                NoteFallback(FallbackKind::NoOpacity, name);
            }

            // ---- 权重重采样（StretchType=2 Linear / 3 Cubic）--------------
            //
            // 软件基准是 RenderManager.cpp 的软件 OperateRect：先把目标矩形裁到
            // 目标纹理范围、按比例收缩源矩形，再 krkr::imageops::Resize
            // 到一张目标 尺寸的临时纹理，最后用同一个渲染方法
            // DoRender。这里复刻同一条流水
            // 线：裁剪与软件逐算式相同，重采样用软件同一份系数生成（Q11
            // 定点）， 之后再走既有的 1:1 混合/拷贝路径。

            // 是否需要按权重表重采样：源/目标尺寸不同、矩形正向，且 StretchType
            // 是 Area/Linear/Cubic。0（最近邻）继续走既有路径，1:1 不缩放。
            bool NeedsWeightedScale(const tTVPRect &rctar,
                                    const tTVPRect &rcsrc) {
                if(rcsrc.right <= rcsrc.left || rcsrc.bottom <= rcsrc.top)
                    return false; // 倒置矩形=翻转：软件不进缩放分支
                const int sw = rcsrc.right - rcsrc.left;
                const int sh = rcsrc.bottom - rcsrc.top;
                const int dw = rctar.right - rctar.left;
                const int dh = rctar.bottom - rctar.top;
                if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
                    return false;
                if(sw == dw && sh == dh)
                    return false;
                const int mode = StretchTypeValue();
                return mode >= 1 && mode <= 3;
            }

            // 本次 OperateRect 是否是一次单纹理缩放请求（决定是否绕过
            // KRKR2_GPU_COPY 去尝试接管）。
            bool WantsScaledBlit(const tTVPRect &rctar,
                                 const tRenderTexRectArray &textures) {
                return textures.size() == 1 &&
                    NeedsWeightedScale(rctar, textures[0].second);
            }

            // 复制软件 OperateRect 的裁剪换算。注意软件的实现细节：左/上用的是
            // 进入函数时算出的 sw/dw、sh/dh，右/下用的是已修改过的
            // get_width()/get_height()，且每一步都是"float 运算后截断赋给
            // tjs_int"。这里逐行照抄，保证收缩后的源矩形与软件完全一致。
            static void CropScaledRects(iTVPTexture2D *tar, tTVPRect &rctar,
                                        tTVPRect &rcsrc) {
                const int sw = rcsrc.get_width(), sh = rcsrc.get_height(),
                          dw = rctar.get_width(), dh = rctar.get_height();
                const tTVPRect cr(0, 0, static_cast<tjs_int>(tar->GetWidth()),
                                  static_cast<tjs_int>(tar->GetHeight()));
                if(cr.left > rctar.left) {
                    rcsrc.left +=
                        static_cast<float>(sw) / dw * (cr.left - rctar.left);
                    rctar.left = cr.left;
                }
                if(cr.right < rctar.right) {
                    rcsrc.right -= static_cast<float>(rcsrc.get_width()) /
                        rctar.get_width() * (rctar.right - cr.right);
                    rctar.right = cr.right;
                }
                if(cr.top > rctar.top) {
                    rcsrc.top +=
                        static_cast<float>(sh) / dh * (cr.top - rctar.top);
                    rctar.top = cr.top;
                }
                if(cr.bottom < rctar.bottom) {
                    rcsrc.bottom -= static_cast<float>(rcsrc.get_height()) /
                        rctar.get_height() * (rctar.bottom - cr.bottom);
                    rctar.bottom = cr.bottom;
                }
            }

            // 重采样的提交信息。计数与「[gpu] 接管 …（权重重采样 …）」日志
            // 都推迟到**整条绘制确认接管之后**（见 NoteResampleCommitted）：
            // 重采样跑成功但随后的 1:1 合成仍可能回退软件，那时不该对外声称
            // 接管。
            struct ResampledSource {
                krkr::sdl::gpu::Texture *texture = nullptr;
                int srcW = 0;
                int srcH = 0;
                int dstW = 0;
                int dstH = 0;
                // 日志用：Area / Linear / Cubic（StretchType=1 且两个方向都
                // 缩小时是 Area，否则按软件语义退化成 Linear）。
                const char *filter = "Linear";
                bool Active() const { return texture != nullptr; }
            };

            // 整条绘制确实在 GPU 上完成后再计数/打日志（一次一个方法名）。
            void NoteResampleCommitted(iTVPRenderMethod *method,
                                       const ResampledSource &resampled) {
                if(!resampled.Active())
                    return;
                ++ResampleDraws();
                const std::string &name = method->GetName();
                NoteTakeover(name);
                static std::set<std::string> announced;
                if(announced.insert(name + "/" + resampled.filter).second)
                    std::fprintf(
                        stderr, "[gpu] 接管 %s（重采样 %s %dx%d→%dx%d）\n",
                        name.c_str(), resampled.filter, resampled.srcW,
                        resampled.srcH, resampled.dstW, resampled.dstH);
            }

            enum class ResampleOutcome {
                Resampled, // 已经重采样，rcsrc 变成 (0,0,dw,dh)
                CroppedOnly, // 裁剪后尺寸恰好相等：不重采样，按 1:1 走既有路径
                NothingToDraw, // 裁剪后尺寸为 0：软件同样什么也不画
                Fallback // 不能接管，已按类别记账
            };

            // 裁剪 + GPU 重采样。成功时 rctar/rcsrc 被就地改写成 1:1 的矩形，
            // resampled 记录重采样结果（Device 持有的暂存纹理，调用方不得释放）
            // 与本次的源/目标尺寸，供整条绘制成功后计数/打日志使用。
            ResampleOutcome TryGpuWeightedResample(iTVPRenderMethod *method,
                                                   iTVPTexture2D *tar,
                                                   iTVPTexture2D *srcTex,
                                                   tTVPRect &rctar,
                                                   tTVPRect &rcsrc,
                                                   ResampledSource &resampled) {
                const std::string &name = method->GetName();
                const int mode = StretchTypeValue();
                if(mode < 0 || mode > 3) {
                    NoteFallback(FallbackKind::Scale, name);
                    return ResampleOutcome::Fallback;
                }
                auto *dst = AsHybrid(tar);
                auto *src = AsHybrid(srcTex);
                // dst == src 的自拷贝缩放是合法操作（软件侧同样是先 Resize 到
                // 临时纹理再画回），这里也支持：重采样写的是独立 scratch，采样
                // 阶段读到的仍是绘制前的源纹理，随后的 1:1 合成再写目标，不存在
                // 边采样边写同一张纹理的问题。只有"不是双驻留纹理 / 格式不对"
                // 才记 NotHybrid。
                if(!dst || !src || src->GetFormat() != TVPTextureFormat::RGBA ||
                   dst->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return ResampleOutcome::Fallback;
                }
                CropScaledRects(tar, rctar, rcsrc);
                const int sw = rcsrc.get_width(), sh = rcsrc.get_height();
                const int dw = rctar.get_width(), dh = rctar.get_height();
                if(sw <= 0 || sh <= 0 || dw <= 0 || dh <= 0)
                    return ResampleOutcome::NothingToDraw;
                if(sw == dw && sh == dh)
                    return ResampleOutcome::CroppedOnly;
                // 软件会按 rctar/rcsrc 直接读源像素；源矩形越出纹理时软件读到
                // 的是缓冲区外（引擎保证不会发生），这里如实回退而不是猜。
                if(rcsrc.left < 0 || rcsrc.top < 0 ||
                   rcsrc.right > static_cast<tjs_int>(src->GetWidth()) ||
                   rcsrc.bottom > static_cast<tjs_int>(src->GetHeight())) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return ResampleOutcome::Fallback;
                }
                if(!dst->EnsureGpu() || !src->EnsureGpu()) {
                    ReportDeviceFallback(name, gpu->LastError());
                    return ResampleOutcome::Fallback;
                }
                auto *result = gpu->ResampleScratch(dw, dh);
                if(!result) {
                    ReportDeviceFallback(name, gpu->LastError());
                    return ResampleOutcome::Fallback;
                }
                // Area（stFastLinear）：软件只有"两个方向都不放大"才走
                // resizeArea 的面积平均；只要有一个方向放大就退化成 Linear
                // 的 FilterAxis（ImageOps_native.cpp 的 ResizeFiltered）。两条
                // 路都要复刻，所以这里按同一判据分流。
                const bool areaDown = mode == 1 && sw >= dw && sh >= dh;
                {
                    KRKR2_ZONE("render.gpu.resample");
                    // 查询模式：重采样这一笔会真的发生，直接标记"会接管"并让调用方
                    // 收尾（不真做，避免预判产生 GPU 工作）。
                    if(Query().active) {
                        Query().taken = true;
                        return ResampleOutcome::Fallback;
                    }
                    const bool ok = areaDown
                        ? gpu->ResampleArea(*result, *src->Gpu(), rcsrc.left,
                                            rcsrc.top, sw, sh, dw, dh)
                        : gpu->ResampleWeighted(
                              *result, *src->Gpu(), rcsrc.left, rcsrc.top, sw,
                              sh, dw, dh,
                              mode == 3
                                  ? krkr::sdl::gpu::ResampleMode::Cubic
                                  : (mode == 1
                                         ? krkr::sdl::gpu::ResampleMode::
                                               AreaUpscale
                                         : (mode == 0
                                                ? krkr::sdl::gpu::ResampleMode::
                                                      Nearest
                                                : krkr::sdl::gpu::ResampleMode::
                                                      Linear)));
                    if(!ok) {
                        // Area 的失败单列一类：汇总里 areaScale=0 就等价于
                        // "Area 缩放全部在 GPU 上完成"，失败会立刻变得可见。
                        NoteFallback(areaDown ? FallbackKind::AreaScale
                                              : FallbackKind::Scale,
                                     name);
                        return ResampleOutcome::Fallback;
                    }
                }
                resampled.texture = result;
                resampled.srcW = sw;
                resampled.srcH = sh;
                resampled.dstW = dw;
                resampled.dstH = dh;
                resampled.filter = areaDown
                    ? "Area"
                    : (mode == 3
                           ? "Cubic"
                           : (mode == 1 ? "Area/upLinear"
                                        : (mode == 0 ? "Nearest" : "Linear")));
                rcsrc = tTVPRect(0, 0, dw, dh);
                return ResampleOutcome::Resampled;
            }

            // bmCopy 在软件侧分两种实现：Copy 是裸 memcpy（含 alpha），
            // CopyColor 只写 RGB 并保留目标 alpha。两者都只在"无翻转、
            // 整张同尺寸、源目标不同"时等价，其余交给软件路径。
            // AlphaBlend_d 需要读目标 alpha 并把新的 alpha 写回，只有整张
            // 同尺寸、无翻转、无缩放时才与软件等价。
            bool TryGpuAlphaD(iTVPRenderMethod *method, iTVPTexture2D *tar,
                              const tTVPRect &rctar,
                              const tRenderTexRectArray &textures) {
                if(!method || method->GetName() != "AlphaBlend_d")
                    return false;
                if(textures.size() != 1) {
                    NoteFallback(FallbackKind::Geometry, method->GetName());
                    return false;
                }
                // 缩放：先按软件语义裁剪，再用同源权重表在 GPU 上重采样，之后
                // 的目标矩形/源矩形都是 1:1 的。
                tTVPRect rcsrc = textures[0].second;
                tTVPRect rdst = rctar;
                ResampledSource resampled;
                if(NeedsWeightedScale(rdst, rcsrc)) {
                    const ResampleOutcome outcome = TryGpuWeightedResample(
                        method, tar, textures[0].first, rdst, rcsrc, resampled);
                    if(outcome == ResampleOutcome::NothingToDraw)
                        return true; // 与软件一致：裁完没有像素可画
                    if(outcome == ResampleOutcome::Fallback)
                        return Query().active; // 预判：会接管（taken 已置位）
                }
                auto *dst = AsHybrid(tar);
                auto *src = AsHybrid(textures[0].first);
                if(!dst || !src || (!resampled.Active() && dst == src)) {
                    NoteFallback(FallbackKind::NotHybrid, method->GetName());
                    return false;
                }
                krkr::sdl::gpu::BlendRegion region;
                if(!krkr::sdl::gpu::MakeBlendRegion(rdst, rcsrc, region,
                                                    NearestStretch(), true)) {
                    if(rcsrc.right <= rcsrc.left || rcsrc.bottom <= rcsrc.top)
                        NoteFallback(FallbackKind::Flip, method->GetName());
                    else if(rcsrc.right - rcsrc.left !=
                                rdst.right - rdst.left ||
                            rcsrc.bottom - rcsrc.top != rdst.bottom - rdst.top)
                        NoteFallback(FallbackKind::Scale, method->GetName());
                    else
                        NoteFallback(FallbackKind::Geometry, method->GetName());
                    return false;
                }
                const int srcWidth = resampled.Active()
                    ? resampled.texture->GetWidth()
                    : src->GetWidth();
                const int srcHeight = resampled.Active()
                    ? resampled.texture->GetHeight()
                    : src->GetHeight();
                if(region.x < 0 || region.y < 0 ||
                   region.x + region.w > static_cast<int>(dst->GetWidth()) ||
                   region.y + region.h > static_cast<int>(dst->GetHeight()) ||
                   region.srcX < 0 || region.srcY < 0 ||
                   region.srcX + region.srcW > srcWidth ||
                   region.srcY + region.srcH > srcHeight) {
                    NoteFallback(FallbackKind::Geometry, method->GetName());
                    return false;
                }
                if(!dst->EnsureGpu() ||
                   (!resampled.Active() && !src->EnsureGpu())) {
                    ReportDeviceFallback(method->GetName(), gpu->LastError());
                    return false;
                }
                krkr::sdl::gpu::Texture &srcGpu =
                    resampled.Active() ? *resampled.texture : *src->Gpu();
                int opa = 255;
                if(!MethodOpacity(method, opa)) {
                    ReportOpacityFallback("AlphaBlend_d");
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.blend2");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    } // 预判：前置条件都过了，会接管
                    if(!gpu->BlendAlphaD(*dst->Gpu(), srcGpu, opa, region)) {
                        ReportDeviceFallback(method->GetName(),
                                             gpu->LastError());
                        return false;
                    }
                }
                MarkGpuDrawRegion(dst, region);
                NoteTakeover(method->GetName());
                NoteResampleCommitted(method, resampled);
                static std::set<int> announcedAlphaD;
                if(announcedAlphaD.insert(opa).second)
                    std::fprintf(stderr,
                                 "[gpu] 接管 AlphaBlend_d opa=%d"
                                 "（sopa 表 + 目标 alpha 修正）\n",
                                 opa);
                return true;
            }

            // 纯色类算子不需要读目标像素，可以整块交给 GPU：
            //   FillARGB     写 RGB 与 alpha
            //   FillColor    只写 RGB，保留目标 alpha
            //   ConstAlphaBlend 常量色按 opa 混合，保留目标 alpha（淡入淡出）
            bool TryGpuFill(iTVPRenderMethod *method, iTVPTexture2D *tar,
                            const tTVPRect &rctar) {
                if(!method)
                    return false;
                const std::string &name = method->GetName();
                const bool argbFill = name == "FillARGB";
                const bool colorFill = name == "FillColor";
                // FillMask：只把矩形内的目标 alpha 写成 opacity 参数值，
                // RGB 保持不变（软件实现是 const_alpha_copy_functor）。
                const bool maskFill = name == "FillMask";
                // ConstColorAlphaBlend 系列：常量色 + opacity，且要读目标像素
                // （_d/_a 还要改目标 alpha），由下面的分支用双采样着色器算。
                // 注意守卫必须放行这三个名字，否则分支不可达（t18 实测的
                // 死代码：日志里从来没有 ConstColorAlphaBlend* 的接管行）。
                const bool colorBlend = name == "ConstColorAlphaBlend" ||
                    name == "ConstColorAlphaBlend_d" ||
                    name == "ConstColorAlphaBlend_a";
                // 注意 "ConstAlphaBlend" 不在这里：它是 bmCopy 带不透明度时的
                // **blt** 方法（需要读源像素），由 TryGpuCopy
                // 的双采样路径接管； 早期把它当成填充分支，会让每次 bmCopy+opa
                // 先记一条 "取不到 color 参数" 的假回退（t31/R8 修正）。
                if(!argbFill && !colorFill && !maskFill && !colorBlend)
                    return false;
                auto *dst = AsHybrid(tar);
                if(!dst) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                // Gray（8bpp 覆盖率）目标：唯一通道按覆盖率/alpha 解释。
                // FillARGB/FillColor 写覆盖率；FillMask 把覆盖率设成 opacity；
                // ConstColorAlphaBlend* 按 alpha 语义改覆盖率（_c 保持、_d 向
                // 255 混合、_a 饱和加算），都由 GPU 管线完成。
                const bool grayTarget =
                    dst->GetFormat() == TVPTextureFormat::Gray;
                if(maskFill) {
                    int maskValue = 0;
                    const int opaId = method->EnumParameterID("opacity");
                    if(opaId < 0 ||
                       !method->QueryParameterOpa(opaId, maskValue)) {
                        NoteFallback(FallbackKind::NoOpacity, name);
                        return false;
                    }
                    const int w = rctar.right - rctar.left;
                    const int h = rctar.bottom - rctar.top;
                    if(w == 0 || h == 0) {
                        NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                    if(w < 0 || h < 0) {
                        NoteFallback(FallbackKind::Flip, name);
                        return false;
                    }
                    if(!dst->EnsureGpu()) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    }
                    if(grayTarget) {
                        // R8 没有独立的 alpha 通道：整个字节就是覆盖率，等价于
                        // 用 maskValue 填满该通道（与 FillARGB 的 R8
                        // 管线一致）。
                        if(!gpu->FillRect(
                               *dst->Gpu(), rctar.left, rctar.top, w, h,
                               static_cast<uint32_t>(maskValue & 0xff), true,
                               0)) {
                            ReportDeviceFallback(name, gpu->LastError());
                            return false;
                        }
                    } else if(!gpu->FillAlphaRect(*dst->Gpu(), rctar.left,
                                                  rctar.top, w, h, maskValue)) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                    MarkGpuDrawRect(dst, rctar);
                    NoteTakeover(name);
                    static std::set<std::string> announcedMask;
                    if(announcedMask.insert(name).second)
                        std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                    return true;
                }
                if(colorBlend) {
                    // t30：颜色与不透明度分开检查（缺 color → NoColor，缺
                    // opacity → NoOpacity），不能把 opacity 失败记成 NoColor。
                    const int colorId = method->EnumParameterID("color");
                    if(colorId < 0) {
                        NoteFallback(FallbackKind::NoColor, name);
                        return false;
                    }
                    unsigned int clr = 0;
                    if(!method->QueryParameterColor4B(colorId, clr)) {
                        NoteFallback(FallbackKind::NoColor, name);
                        return false;
                    }
                    const int opaId = method->EnumParameterID("opacity");
                    if(opaId < 0) {
                        NoteFallback(FallbackKind::NoOpacity, name);
                        return false;
                    }
                    int opa = 255;
                    if(!method->QueryParameterOpa(opaId, opa)) {
                        NoteFallback(FallbackKind::NoOpacity, name);
                        return false;
                    }
                    const int w = rctar.right - rctar.left;
                    const int h = rctar.bottom - rctar.top;
                    if(w == 0 || h == 0) {
                        NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                    if(w < 0 || h < 0) {
                        NoteFallback(FallbackKind::Flip, name);
                        return false;
                    }
                    if(!dst->EnsureGpu()) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                    if(grayTarget) {
                        // R8 上只有覆盖率（alpha）语义，不参与 RGB 混合。
                        krkr::sdl::gpu::FilterOp grayOp =
                            krkr::sdl::gpu::FilterOp::GrayConstColorAlphaBlend;
                        if(name == "ConstColorAlphaBlend_d")
                            grayOp = krkr::sdl::gpu::FilterOp::
                                GrayConstColorAlphaBlendD;
                        else if(name == "ConstColorAlphaBlend_a")
                            grayOp = krkr::sdl::gpu::FilterOp::
                                GrayConstColorAlphaBlendA;
                        KRKR2_ZONE("render.gpu.filter");
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        }
                        if(!gpu->Filter(*dst->Gpu(), grayOp, rctar.left,
                                        rctar.top, w, h, nullptr, opa)) {
                            ReportDeviceFallback(name, gpu->LastError());
                            return false;
                        }
                    } else {
                        krkr::sdl::gpu::DstBlendOp op =
                            krkr::sdl::gpu::DstBlendOp::ConstColorAlphaBlend;
                        if(name == "ConstColorAlphaBlend_d")
                            op = krkr::sdl::gpu::DstBlendOp::
                                ConstColorAlphaBlendD;
                        else if(name == "ConstColorAlphaBlend_a")
                            op = krkr::sdl::gpu::DstBlendOp::
                                ConstColorAlphaBlendA;
                        {
                            KRKR2_ZONE("render.gpu.blend2");
                            if(Query().active) {
                                Query().taken = true;
                                return true;
                            }
                            if(!gpu->FillWithDstBlend(*dst->Gpu(), rctar.left,
                                                      rctar.top, w, h, op, clr,
                                                      opa)) {
                                ReportDeviceFallback(name, gpu->LastError());
                                return false;
                            }
                        }
                    }
                    MarkGpuDrawRect(dst, rctar);
                    NoteTakeover(name);
                    static std::set<std::string> announcedColor;
                    if(announcedColor.insert(name).second)
                        std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                    return true;
                }
                const int colorId = method->EnumParameterID("color");
                if(colorId < 0) {
                    NoteFallback(FallbackKind::NoColor, name);
                    return false;
                }
                unsigned int colour = 0;
                if(!method->QueryParameterColor4B(colorId, colour)) {
                    // 方法类没实现 QueryParameterColor4B 时取不到颜色，
                    // 只能回退软件（t24 之前 FillColor 就是这样静默回退的）。
                    NoteFallback(FallbackKind::NoColor, name);
                    return false;
                }
                const int w = rctar.right - rctar.left;
                const int h = rctar.bottom - rctar.top;
                if(w == 0 || h == 0) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                if(w < 0 || h < 0) {
                    NoteFallback(FallbackKind::Flip, name);
                    return false;
                }
                const bool whole = argbFill && !gpu->StencilActive() &&
                    rctar.left == 0 && rctar.top == 0 &&
                    w == static_cast<int>(dst->GetWidth()) &&
                    h == static_cast<int>(dst->GetHeight());
                if(Query().active) {
                    Query().taken = true;
                    return true;
                }
                if(whole) {
                    if(!dst->FillWhole(colour)) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                } else {
                    if(!dst->EnsureGpu() ||
                       !gpu->FillRect(*dst->Gpu(), rctar.left, rctar.top, w, h,
                                      colour, argbFill, 0)) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                    MarkGpuDrawRect(dst, rctar);
                }
                NoteTakeover(name);
                static std::set<std::string> announced;
                if(announced.insert(name).second)
                    std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                return true;
            }

            // ConstAlphaBlend_SD/_SD_a/_SD_d：软件侧 OperateRect 收到两个纹理，
            // 结果只由 (src1, src2)
            // 决定，与目标原内容无关（TransBlt::DoRender： 读 src1@rc1、读
            // src2@rc2、写 dst@rctar，三个矩形必须等尺寸、正向
            // 步进，不做缩放/翻转）。三张纹理的**纹理尺寸**可以互不相同，各按
            // 自己的 rect 取源（t27：tslm 标题 crossfade 的 dst=1280x720、
            // src1/src2=1280x960、三个 rect 都是 1280x720）。
            bool TryGpuSdBlend(iTVPRenderMethod *method, iTVPTexture2D *tar,
                               const tTVPRect &rctar,
                               const tRenderTexRectArray &textures) {
                const std::string &name = method->GetName();
                krkr::sdl::gpu::DstBlendOp op;
                if(!LookupDstBlend(name, op) || !IsSdBlend(op))
                    return false;
                if(textures.size() != 2) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                auto *dst = AsHybrid(tar);
                auto *src1 = AsHybrid(textures[0].first);
                auto *src2 = AsHybrid(textures[1].first);
                if(!dst || !src1 || !src2) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                // 格式：SD 是 32bpp RGBA 混合；Gray(R8) 目标/源进 RGBA 双采样
                // 管线会得到错误像素或设备失败，按 NotHybrid
                // 拒绝（不能进设备）。
                if(dst->GetFormat() != TVPTextureFormat::RGBA ||
                   src1->GetFormat() != TVPTextureFormat::RGBA ||
                   src2->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                // 别名（t30）：over(src2) 在混合前已被快照成独立纹理，所以
                // dst==src2（读写目标本身）和 src1==src2（两源同图）都能按软件
                // 语义接管；dst==src1
                // 需要先给源做快照（不能采样正在绘制的纹理）， 暂按 alias
                // 显式拒绝（已知边界，见 t30 报告）。
                if(dst == src1) {
                    NoteFallback(FallbackKind::Alias, name);
                    return false;
                }
                const tTVPRect &rc1 = textures[0].second;
                const tTVPRect &rc2 = textures[1].second;
                const int dw = rctar.right - rctar.left;
                const int dh = rctar.bottom - rctar.top;
                const int w1 = rc1.right - rc1.left;
                const int h1 = rc1.bottom - rc1.top;
                const int w2 = rc2.right - rc2.left;
                const int h2 = rc2.bottom - rc2.top;
                // 零尺寸矩形（空矩形）→ Geometry；仅倒置矩形 → Flip（软件
                // TransBlt 正向步进读 src1/src2，不支持翻转）。
                if(dw == 0 || dh == 0 || w1 == 0 || h1 == 0 || w2 == 0 ||
                   h2 == 0) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                if(dw < 0 || dh < 0 || w1 < 0 || h1 < 0 || w2 < 0 || h2 < 0) {
                    NoteFallback(FallbackKind::Flip, name);
                    return false;
                }
                // 两个源矩形必须等尺寸（软件 DoRender 的 assert：w/h 取 src1
                // 尺寸，over 按同一 w/h
                // 取），目标矩形必须与源同尺寸（不缩放）。
                if(w1 != w2 || h1 != h2) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                if(w1 != dw || h1 != dh) {
                    NoteFallback(FallbackKind::Scale, name);
                    return false;
                }
                krkr::sdl::gpu::BlendRegion region;
                if(!krkr::sdl::gpu::MakeBlendRegion(rctar, rc1, region, false,
                                                    false)) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                if(region.x < 0 || region.y < 0 ||
                   region.x + region.w > static_cast<int>(dst->GetWidth()) ||
                   region.y + region.h > static_cast<int>(dst->GetHeight()) ||
                   region.srcX < 0 || region.srcY < 0 ||
                   region.srcX + region.srcW >
                       static_cast<int>(src1->GetWidth()) ||
                   region.srcY + region.srcH >
                       static_cast<int>(src1->GetHeight()) ||
                   rc2.left < 0 || rc2.top < 0 ||
                   rc2.left + w2 > static_cast<int>(src2->GetWidth()) ||
                   rc2.top + h2 > static_cast<int>(src2->GetHeight())) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.upload");
                    if(!dst->EnsureGpu() || !src1->EnsureGpu() ||
                       !src2->EnsureGpu()) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                }
                int opa = 255;
                if(!MethodOpacity(method, opa)) {
                    ReportOpacityFallback(name);
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.blend2");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    }
                    if(!gpu->BlendWithOverRect(*dst->Gpu(), *src1->Gpu(), op,
                                               opa, 0, *src2->Gpu(), rc2.left,
                                               rc2.top, region)) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                }
                MarkGpuDrawRegion(dst, region);
                NoteTakeover(name);
                static std::set<std::string> announcedSd;
                if(announcedSd.insert(name).second)
                    std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                return true;
            }

            // 文字合成：ApplyColorMap / ApplyColorMap_d / ApplyColorMap_a /
            // RemoveOpacity。源必须是 Gray（8bpp 覆盖率），目标是 RGBA 图层；
            // 源矩形允许带偏移（字形被裁剪时 srect.left/top 非 0），不做缩放、
            // 不做翻转。颜色/opacity 都经 EnumParameterID 取（RemoveOpacity
            // 没有 color 参数）。
            bool TryGpuColorMap(iTVPRenderMethod *method, iTVPTexture2D *tar,
                                const tTVPRect &rctar,
                                const tRenderTexRectArray &textures) {
                if(!method)
                    return false;
                const std::string &name = method->GetName();
                // 文字合成需要恰好一张 Gray 覆盖率源；数量不对（0 或 >1）按几何
                // 条件不满足拒绝。只在方法名属于 ColorMap 族、且本次派发还没有
                // 更具体类别时记录：SD 等 2 纹理方法、TryGpuFill 已记过的
                // NoColor/NoOpacity、TryGpuFilter 已记过的 Flip 都不能被这里的
                // Geometry 覆盖。
                const bool colorMapName = name == "ApplyColorMap" ||
                    name == "ApplyColorMap_d" || name == "ApplyColorMap_a" ||
                    name == "RemoveOpacity";
                if(textures.size() != 1) {
                    if(colorMapName &&
                       gLastRefusedKind == FallbackKind::KindCount)
                        NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                krkr::sdl::gpu::ColorMapOp op;
                bool hasColor = true;
                if(name == "ApplyColorMap")
                    op = krkr::sdl::gpu::ColorMapOp::ApplyColorMap;
                else if(name == "ApplyColorMap_d")
                    op = krkr::sdl::gpu::ColorMapOp::ApplyColorMapD;
                else if(name == "ApplyColorMap_a")
                    op = krkr::sdl::gpu::ColorMapOp::ApplyColorMapA;
                else if(name == "RemoveOpacity") {
                    op = krkr::sdl::gpu::ColorMapOp::RemoveOpacity;
                    hasColor = false;
                } else
                    return false;
                auto *dst = AsHybrid(tar);
                auto *mask = AsHybrid(textures[0].first);
                if(!dst || !mask || dst == mask ||
                   mask->GetFormat() != TVPTextureFormat::Gray ||
                   dst->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                const tTVPRect &rcsrc = textures[0].second;
                // 文字路径尺寸不一致表示"裁剪"而不是缩放（字形被行首/行尾
                // 裁掉一部分），必须保持 1:1 契约：尺寸不同就回退软件，否则
                // 会把整幅字形缩进裁剪框。翻转对字形也无意义，同样不接管。
                krkr::sdl::gpu::BlendRegion region;
                if(!krkr::sdl::gpu::MakeBlendRegion(rctar, rcsrc, region)) {
                    if(rcsrc.right <= rcsrc.left || rcsrc.bottom <= rcsrc.top)
                        NoteFallback(FallbackKind::Flip, name);
                    else if(rcsrc.right - rcsrc.left !=
                                rctar.right - rctar.left ||
                            rcsrc.bottom - rcsrc.top !=
                                rctar.bottom - rctar.top)
                        NoteFallback(FallbackKind::Scale, name);
                    else
                        NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                if(region.srcX + region.srcW >
                       static_cast<int>(mask->GetWidth()) ||
                   region.srcY + region.srcH >
                       static_cast<int>(mask->GetHeight())) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                int color = 0;
                if(hasColor) {
                    const int colorId = method->EnumParameterID("color");
                    unsigned int clr = 0;
                    if(colorId < 0 ||
                       !method->QueryParameterColor4B(colorId, clr)) {
                        NoteFallback(FallbackKind::NoColor, name);
                        return false;
                    }
                    color = static_cast<int>(clr);
                }
                int opa = 255;
                if(!MethodOpacity(method, opa)) {
                    ReportOpacityFallback(name);
                    return false;
                }
                if(!dst->EnsureGpu() || !mask->EnsureGpu()) {
                    ReportDeviceFallback(name, gpu->LastError());
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.colormap");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    }
                    if(!gpu->ColorMap(*dst->Gpu(), *mask->Gpu(), op,
                                      static_cast<uint32_t>(color), opa,
                                      region)) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                }
                MarkGpuDrawRegion(dst, region);
                ++ColorMapDraws();
                NoteTakeover(name);
                static std::set<std::string> announced;
                if(announced.insert(name).second) {
                    if(opa != 255)
                        std::fprintf(
                            stderr,
                            "[gpu] 接管 %s opa=%d（8bit 覆盖率查表合成）\n",
                            name.c_str(), opa);
                    else
                        std::fprintf(stderr,
                                     "[gpu] 接管 %s（8bit 覆盖率查表合成）\n",
                                     name.c_str());
                }
                return true;
            }

            // 通用转场（UnivTransBlend）的 lerp 路径。软件侧（RenderManager.cpp
            // 的 tTVPRenderMethod_UnivTransBlt::DoRender）拿三个纹理：
            //   textures[0] = src1、textures[1] = src2（只读）、
            //   textures[2] = 8bit 规则掩码
            // 目标是纯写，所以不需要目标快照（比 AlphaBlend_d 简单）。
            // 只接管 vague >= 512 的逐像素 lerp；vague < 512 走
            // TVPUnivTransBlend_switch 的阈值分支（约 207 行），按 TransSwitch
            // 计数后交回软件——做成可见的缺口，不静默回退。_d/_a 的 alpha 语义
            // 与 _c 不同，本轮只做 UnivTransBlend 一个名字。
            bool TryGpuUnivTrans(iTVPRenderMethod *method, iTVPTexture2D *tar,
                                 const tTVPRect &rctar,
                                 const tRenderTexRectArray &textures) {
                if(!method)
                    return false;
                const std::string &name = method->GetName();
                // 三个名字共用同一个渲染方法类，只是混合函数不同：
                //   UnivTransBlend   = _c（alpha 位按掩码丢弃）
                //   UnivTransBlend_d = _d（sopa 表求强度 + alpha 位插值）
                //   UnivTransBlend_a = _a（TVPBlendARGB 四通道 lerp）
                int variant = 0;
                if(name == "UnivTransBlend")
                    variant = 0;
                else if(name == "UnivTransBlend_d")
                    variant = 1;
                else if(name == "UnivTransBlend_a")
                    variant = 2;
                else
                    return false;
                // vague 决定走哪条路：>= 512 是逐像素 lerp，< 512 是
                // switch 的阈值分支（src1lv = phase、src2lv = phase - vague）。
                int vague = 0, phase = 0;
                const int vagueId = method->EnumParameterID("vague");
                const int phaseId = method->EnumParameterID("phase");
                if(vagueId < 0 || phaseId < 0 ||
                   !method->QueryParameterInt(vagueId, vague) ||
                   !method->QueryParameterInt(phaseId, phase)) {
                    NoteFallback(FallbackKind::TransParam, name);
                    return false;
                }
                const bool switchPath = vague < 512;
                const int src1lv = phase;
                const int src2lv = phase - vague;
                // 表必须是软件方法类里的那一张：它在写 phase 时由
                // TVPInitUnivTransBlendTable 生成，写 vague 不重算。按
                // (phase, vague) 在这里重算会在"写完 phase 又改 vague"的帧上
                // 拿到另一张表（首版 G2 在着色器里重算，实测差 236 级）。
                const int tableId = method->EnumParameterID("blendTable");
                const void *tablePtr = nullptr;
                if(tableId < 0 ||
                   !method->QueryParameterPtr(tableId, tablePtr) || !tablePtr) {
                    NoteFallback(FallbackKind::TransParam, name);
                    return false;
                }
                if(textures.size() != 3) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                auto *dst = AsHybrid(tar);
                auto *src1 = AsHybrid(textures[0].first);
                auto *src2 = AsHybrid(textures[1].first);
                auto *rule = AsHybrid(textures[2].first);
                if(!dst || !src1 || !src2 || !rule ||
                   dst->GetFormat() != TVPTextureFormat::RGBA ||
                   src1->GetFormat() != TVPTextureFormat::RGBA ||
                   src2->GetFormat() != TVPTextureFormat::RGBA ||
                   rule->GetFormat() != TVPTextureFormat::Gray) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                // 同一张纹理既当采样源又当渲染目标在 Vulkan/Metal 上是未定义
                // 行为（软件逐行读写可以）：交回软件并记几何回退。
                if(dst == src1 || dst == src2 || dst == rule) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                const tTVPRect rc1 = textures[0].second;
                const tTVPRect rc2 = textures[1].second;
                const tTVPRect rcr = textures[2].second;
                const int dw = rctar.right - rctar.left;
                const int dh = rctar.bottom - rctar.top;
                if(dw <= 0 || dh <= 0 || rc1.right <= rc1.left ||
                   rc1.bottom <= rc1.top || rc2.right <= rc2.left ||
                   rc2.bottom <= rc2.top || rcr.right <= rcr.left ||
                   rcr.bottom <= rcr.top) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                // 软件 DoRender 断言四个矩形同尺寸（它既不缩放也不翻转）。
                if(rc1.right - rc1.left != dw || rc1.bottom - rc1.top != dh ||
                   rc2.right - rc2.left != dw || rc2.bottom - rc2.top != dh ||
                   rcr.right - rcr.left != dw || rcr.bottom - rcr.top != dh) {
                    NoteFallback(FallbackKind::Scale, name);
                    return false;
                }
                if(rctar.left < 0 || rctar.top < 0 ||
                   rctar.right > static_cast<int>(dst->GetWidth()) ||
                   rctar.bottom > static_cast<int>(dst->GetHeight()) ||
                   rc1.left < 0 || rc1.top < 0 ||
                   rc1.right > static_cast<int>(src1->GetWidth()) ||
                   rc1.bottom > static_cast<int>(src1->GetHeight()) ||
                   rc2.left < 0 || rc2.top < 0 ||
                   rc2.right > static_cast<int>(src2->GetWidth()) ||
                   rc2.bottom > static_cast<int>(src2->GetHeight()) ||
                   rcr.left < 0 || rcr.top < 0 ||
                   rcr.right > static_cast<int>(rule->GetWidth()) ||
                   rcr.bottom > static_cast<int>(rule->GetHeight())) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                // 软件的表是 256 个 tjs_uint32、取值 0..255；R8 纹理按字节原样
                // 上传，所以先摘成 256 字节（不能直接把 uint32 数组当字节数组
                // 传：那会变成"每 4 字节里只有 1 个有效值"）。
                const tjs_uint32 *table32 =
                    static_cast<const tjs_uint32 *>(tablePtr);
                tjs_uint8 table[256];
                for(int i = 0; i < 256; ++i)
                    table[i] = static_cast<tjs_uint8>(table32[i]);
                if(!dst->EnsureGpu() || !src1->EnsureGpu() ||
                   !src2->EnsureGpu() || !rule->EnsureGpu()) {
                    ReportDeviceFallback(name, gpu->LastError());
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.univtrans");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    }
                    if(!gpu->UnivTransBlend(
                           *dst->Gpu(), *src1->Gpu(), *src2->Gpu(),
                           *rule->Gpu(), table, variant, switchPath, src1lv,
                           src2lv, rctar.left, rctar.top, rc1.left, rc1.top,
                           rc2.left, rc2.top, rcr.left, rcr.top, dw, dh)) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                }
                MarkGpuDrawRect(dst, rctar);
                NoteTakeover(name);
                static std::set<std::string> announcedTrans;
                if(announcedTrans
                       .insert(name + (switchPath ? "/switch" : "/lerp"))
                       .second)
                    std::fprintf(stderr,
                                 "[gpu] 接管 %s（通用转场 %s 路径，"
                                 "BlendTable 由软件侧生成后上传）\n",
                                 name.c_str(), switchPath ? "switch" : "lerp");
                return true;
            }

            // 单纹理"读目标 + 整数运算"算子（gpu_filter.frag）：
            //   RemoveConstOpacity        0 纹理填充，只改目标 alpha（strength
            //   = 255-opa） DoGrayScale / AlphaToAdditiveAlpha /
            //   AdditiveAlphaToAlpha / AdjustGamma / AdjustGamma_a   软件是"先
            //   memcpy 源到目标，再对
            //                             目标逐行做整数运算"（tTVPRenderMethod_
            //                             DirectCopy / ApplySelf /
            //                             AdjustGamma）， 这里同样先 CopyRect
            //                             再 Filter。
            //   BoxBlur / BoxBlurAlpha     可分离两趟（Device::BoxBlur）。软件
            //                             两者实现相同，只是名字不同。
            // 几何契约：源/目标矩形同尺寸、不翻转（软件 DirectCopy 对翻转有
            // 专门路径，但 ApplySelf 断言 rctar 尺寸 == rcsrc 尺寸；翻转交给
            // 软件并记 Flip）。缩放记 Scale。
            bool TryGpuFilter(iTVPRenderMethod *method, iTVPTexture2D *tar,
                              iTVPTexture2D *reftar, const tTVPRect &rctar,
                              const tRenderTexRectArray &textures) {
                if(!method)
                    return false;
                const std::string &name = method->GetName();
                krkr::sdl::gpu::FilterOp op;
                bool fillOnly = false;
                bool copyFirst = false;
                bool blur = false;
                if(name == "RemoveConstOpacity") {
                    op = krkr::sdl::gpu::FilterOp::RemoveConstOpacity;
                    fillOnly = true;
                } else if(name == "DoGrayScale") {
                    op = krkr::sdl::gpu::FilterOp::DoGrayScale;
                    copyFirst = true;
                } else if(name == "AdjustGamma") {
                    op = krkr::sdl::gpu::FilterOp::AdjustGamma;
                    copyFirst = true;
                } else if(name == "AdjustGamma_a") {
                    op = krkr::sdl::gpu::FilterOp::AdjustGammaA;
                    copyFirst = true;
                } else if(name == "AlphaToAdditiveAlpha") {
                    op = krkr::sdl::gpu::FilterOp::AlphaToAdditiveAlpha;
                    copyFirst = true;
                } else if(name == "AdditiveAlphaToAlpha") {
                    op = krkr::sdl::gpu::FilterOp::AdditiveAlphaToAlpha;
                    copyFirst = true;
                } else if(name == "BoxBlur" || name == "BoxBlurAlpha") {
                    op = krkr::sdl::gpu::FilterOp::DoGrayScale; // 占位，不用
                    blur = true;
                } else
                    return false;

                auto *dst = AsHybrid(tar);
                if(!dst || dst->GetFormat() != TVPTextureFormat::RGBA) {
                    NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                // 软件对 ApplySelf / AdjustGamma / DoBoxBlur 都断言目标矩形与源
                // 矩形同尺寸；0 纹理的 RemoveConstOpacity 没有源矩形。
                // ApplySelf 族（DoGrayScale / AdjustGamma* / *AlphaToAlpha）
                // 的软件调用点传空纹理数组，源由 reftar + rctar 充当（旧
                // OperateRect 的 case 0：DoRender(tar, rctar, ..., reftar,
                // rctar)）。
                if(!fillOnly && textures.size() > 1) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                const int dw = rctar.right - rctar.left;
                const int dh = rctar.bottom - rctar.top;
                if(dw == 0 || dh == 0) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                if(dw < 0 || dh < 0) {
                    NoteFallback(FallbackKind::Flip, name);
                    return false;
                }
                krkr::sdl::gpu::HybridTexture *src = nullptr;
                tTVPRect rcsrc;
                if(!fillOnly) {
                    src = AsHybrid(textures.size() == 1 ? textures[0].first
                                                        : reftar);
                    rcsrc = textures.size() == 1 ? textures[0].second : rctar;
                    if(!src || src->GetFormat() != TVPTextureFormat::RGBA) {
                        NoteFallback(FallbackKind::NotHybrid, name);
                        return false;
                    }
                    if(rcsrc.right < rcsrc.left || rcsrc.bottom < rcsrc.top) {
                        NoteFallback(FallbackKind::Flip, name);
                        return false;
                    }
                    const int sw = rcsrc.right - rcsrc.left;
                    const int sh = rcsrc.bottom - rcsrc.top;
                    if(sw == 0 || sh == 0) {
                        NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                    if(sw != dw || sh != dh) {
                        NoteFallback(FallbackKind::Scale, name);
                        return false;
                    }
                    // 源矩形必须落在源纹理内（软件 GetPixelData 越界是 UB）。
                    if(rcsrc.left < 0 || rcsrc.top < 0 ||
                       rcsrc.right > static_cast<int>(src->GetWidth()) ||
                       rcsrc.bottom > static_cast<int>(src->GetHeight())) {
                        NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                }
                // 参数：AdjustGamma* 取 gammaAdjustData
                // 原表；RemoveConstOpacity 取 opacity；BoxBlur* 取 area_*
                // 四个值算核尺寸。
                const uint8_t *gammaTables = nullptr;
                int strength = 0;
                int kw = 0, kh = 0;
                if(op == krkr::sdl::gpu::FilterOp::AdjustGamma ||
                   op == krkr::sdl::gpu::FilterOp::AdjustGammaA) {
                    const int id = method->EnumParameterID("gammaAdjustData");
                    const void *data = nullptr;
                    if(id < 0 || !method->QueryParameterPtr(id, data) ||
                       !data) {
                        NoteFallback(FallbackKind::NoColor, name);
                        return false;
                    }
                    // 软件在 SetParameterPtr 时已按 TVPInitGammaAdjustTempData
                    // 生成定点表；原样交给 GPU 上传，不在这里重算。
                    gammaTables =
                        static_cast<const tTVPGLGammaAdjustTempData *>(data)->B;
                } else if(op == krkr::sdl::gpu::FilterOp::RemoveConstOpacity) {
                    int opa = 255;
                    if(!MethodOpacity(method, opa)) {
                        ReportOpacityFallback(name);
                        return false;
                    }
                    strength = 255 - opa;
                } else if(blur) {
                    int l = 0, t = 0, r = 0, b = 0;
                    const int idL = method->EnumParameterID("area_left");
                    const int idT = method->EnumParameterID("area_top");
                    const int idR = method->EnumParameterID("area_right");
                    const int idB = method->EnumParameterID("area_bottom");
                    if(idL < 0 || idT < 0 || idR < 0 || idB < 0 ||
                       !method->QueryParameterInt(idL, l) ||
                       !method->QueryParameterInt(idT, t) ||
                       !method->QueryParameterInt(idR, r) ||
                       !method->QueryParameterInt(idB, b)) {
                        NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                    // 软件 DoRender：核尺寸 = area.get_width() + 1、
                    // area.get_height() + 1（area.right/bottom 含边界像素）。
                    kw = r - l + 1;
                    kh = b - t + 1;
                    // 面积 1 等于"不模糊"；软件 ImageOps::BoxBlur 对 kw<=0 抛
                    // invalid_argument，引擎调用点保证 area 含中心像素。
                    if(kw < 1 || kh < 1) {
                        NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                }
                if(!dst->EnsureGpu() || (!fillOnly && !src->EnsureGpu())) {
                    ReportDeviceFallback(name, gpu->LastError());
                    return false;
                }
                if(blur && kw * kh == 1) {
                    // 面积 1：软件 boxBlur 的 area==1 分支逐字节原样输出，
                    // 即"把源矩形拷到目标矩形"（src==dst 时等价于无操作）。
                    if(src != dst) {
                        KRKR2_ZONE("render.gpu.copyrect");
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        } // 预判
                        if(!gpu->CopyRect(*dst->Gpu(), *src->Gpu(), rcsrc.left,
                                          rcsrc.top, dw, dh, rctar.left,
                                          rctar.top, dw, dh, true, false,
                                          false)) {
                            ReportDeviceFallback(name, gpu->LastError());
                            return false;
                        }
                        MarkGpuDrawRect(dst, rctar);
                    }
                    NoteTakeover(name);
                    static std::set<std::string> announcedBlurNoop;
                    if(announcedBlurNoop.insert(name).second)
                        std::fprintf(stderr,
                                     "[gpu] 接管 %s（面积 1，无像素变化）\n",
                                     name.c_str());
                    return true;
                }
                if(blur) {
                    {
                        KRKR2_ZONE("render.gpu.filter");
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        } // 预判
                        if(!gpu->BoxBlur(*dst->Gpu(), *src->Gpu(), rcsrc.left,
                                         rcsrc.top, dw, dh, rctar.left,
                                         rctar.top, kw, kh)) {
                            ReportDeviceFallback(name, gpu->LastError());
                            return false;
                        }
                    }
                } else {
                    if(copyFirst) {
                        // DirectCopy::DoRender 是裸
                        // memcpy。源与目标是同一张纹理
                        // 且矩形重合时它等价于无操作，直接跳过：同一张纹理既当
                        // 采样器又当渲染目标在 Vulkan 上是未定义行为（会读回
                        // 垃圾），与 TryGpuCopy 的自拷贝短路同一理由。
                        const bool selfCopy = src == dst &&
                            rcsrc.left == rctar.left && rcsrc.top == rctar.top;
                        if(!selfCopy) {
                            KRKR2_ZONE("render.gpu.copyrect");
                            if(Query().active) {
                                Query().taken = true;
                                return true;
                            } // 预判
                            if(!gpu->CopyRect(*dst->Gpu(), *src->Gpu(),
                                              rcsrc.left, rcsrc.top, dw, dh,
                                              rctar.left, rctar.top, dw, dh,
                                              true, false, false)) {
                                ReportDeviceFallback(name, gpu->LastError());
                                return false;
                            }
                        }
                    }
                    {
                        KRKR2_ZONE("render.gpu.filter");
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        }
                        if(!gpu->Filter(*dst->Gpu(), op, rctar.left, rctar.top,
                                        dw, dh, gammaTables, strength)) {
                            ReportDeviceFallback(name, gpu->LastError());
                            return false;
                        }
                    }
                }
                MarkGpuDrawRect(dst, rctar);
                NoteTakeover(name);
                static std::set<std::string> announcedFilter;
                if(announcedFilter.insert(name).second)
                    std::fprintf(stderr, "[gpu] 接管 %s（单纹理整数算子）\n",
                                 name.c_str());
                return true;
            }

            // 带可选参数（color / alpha_threshold）的一笔如果被拒，软件侧不认识
            // 这两个参数，回退会**静默丢掉**它们（画面与"带颜色的期望"不同）。
            // 单独记一类回退，让这件事在 [gpu-fallback] 汇总里可见。
            bool TryGpuCopy(iTVPRenderMethod *method, iTVPTexture2D *tar,
                            const tTVPRect &rctar,
                            const tRenderTexRectArray &textures) {
                if(!method)
                    return false;
                // 无源的透明度调整由 TryGpuFilter
                // 接管，不能在这里误报几何回退；0 纹理的 ApplySelf 族
                // （DoGrayScale / AdjustGamma* / *AlphaToAlpha）同理，源由
                // reftar + rctar 充当。
                const std::string &methodName = method->GetName();
                const bool selfApplyFilter = methodName == "DoGrayScale" ||
                    methodName == "AdjustGamma" ||
                    methodName == "AdjustGamma_a" ||
                    methodName == "AlphaToAdditiveAlpha" ||
                    methodName == "AdditiveAlphaToAlpha";
                if(methodName == "RemoveConstOpacity" ||
                   (selfApplyFilter && textures.size() == 0))
                    return false;
                // SD 类方法要两个纹理，先单独处理；其余路径都只吃一个源纹理。
                if(textures.size() == 2)
                    return TryGpuSdBlend(method, tar, rctar, textures);
                if(textures.size() != 1) {
                    // SD 方法需要两个纹理（源 + 目标操作数），数量不对时只能
                    // 回退；源侧不足 2 张按缺 over 纹理记，其余（数量过多或
                    // 非 SD 多纹理方法）按几何条件不满足记。
                    krkr::sdl::gpu::DstBlendOp sdOp;
                    const bool sd = LookupDstBlend(method->GetName(), sdOp) &&
                        IsSdBlend(sdOp);
                    // 前面的 Try*（如 TryGpuFill 的 NoColor/NoOpacity）已经为本
                    // 次派发记过更具体的类别时不覆盖它；否则按纹理数归类。
                    if(IsSupportedName(method->GetName()) &&
                       gLastRefusedKind == FallbackKind::KindCount)
                        NoteFallback(sd && textures.size() < 2
                                         ? FallbackKind::MissingOver
                                         : FallbackKind::Geometry,
                                     method->GetName());
                    return false;
                }
                const std::string &name = method->GetName();
                const bool exactCopy = name == "Copy";
                const bool rgbCopy = name == "CopyColor";
                // 需要读目标像素的算子在下面单独处理（整张、无翻转）。
                krkr::sdl::gpu::DstBlendOp dstOp;
                bool dstBlend = LookupDstBlend(name, dstOp);
                // AlphaBlend / AdditiveAlphaBlend 的取舍（与任务描述的偏差，
                // 有实测依据）：AdditiveAlphaBlend 在 opa==255 仍走 CopyRect，
                // 但 AlphaBlend 必须整条切到双采样——固定管线的因子是 a/255，
                // 而软件 alpha_blend_func 恒用 >>8（等于 a/256），连"源完全
                // 不透明"都对不上（a=255 时软件只到 d+(s-d)*255/256，不是 s）。
                // 这条差异在 tslm dialog 步是 440 像素/max_delta=2，切到着色器
                // 后归零；代价是每次绘制多一张 GPU 侧快照（见
                // SnapshotTexture）。
                const bool alphaBlendNeedsShader = name == "AlphaBlend";
                const bool alphaFamily =
                    name == "AlphaBlend" || name == "AdditiveAlphaBlend";
                if(alphaFamily) {
                    int opa = 255;
                    if(!MethodOpacity(method, opa)) {
                        ReportOpacityFallback(name);
                        return false;
                    }
                    if(alphaBlendNeedsShader || opa != 255) {
                        dstOp = name == "AlphaBlend"
                            ? krkr::sdl::gpu::DstBlendOp::AlphaBlend
                            : krkr::sdl::gpu::DstBlendOp::AdditiveAlphaBlend;
                        dstBlend = true;
                    }
                }
                // AddBlend/DarkenBlend/LightenBlend：opa==255 时软件用的是
                // add/darken/lighten_blend_functor（纯算子 + HDA），固定管线的
                // ADD/MIN/MAX 正好等价，继续走 CopyRect；opa<255 时软件换成
                // *_blend_func(d, s, opa)（先把结果按 opa 从目标插值过去），
                // 固定管线表达不了，必须切到着色器——否则会静默按满强度画。
                if(name == "AddBlend" || name == "DarkenBlend" ||
                   name == "LightenBlend") {
                    int opa = 255;
                    if(!MethodOpacity(method, opa)) {
                        ReportOpacityFallback(name);
                        return false;
                    }
                    if(opa != 255) {
                        dstOp = name == "AddBlend"
                            ? krkr::sdl::gpu::DstBlendOp::AddBlendOpa
                            : (name == "DarkenBlend"
                                   ? krkr::sdl::gpu::DstBlendOp::DarkenBlendOpa
                                   : krkr::sdl::gpu::DstBlendOp::
                                         LightenBlendOpa);
                        dstBlend = true;
                    }
                }
                // 带 color / alpha_threshold 的一笔必须走双采样路径：固定管线
                // 表达不了"采样后乘颜色/丢弃"。装饰器只挂在有对应算子的家族上，
                // 所以这里能查到算子（AdditiveAlphaBlend 的 opa==255 就是一例：
                // 平时走固定管线，带参数时必须切到着色器）。
                const bool blendColorParams =
                    AsBlendParams(method) != nullptr &&
                    (AsBlendParams(method)->SourceColor() != 0 ||
                     AsBlendParams(method)->AlphaThreshold() >= 0);
                if(blendColorParams && !dstBlend) {
                    krkr::sdl::gpu::DstBlendOp forced;
                    if(LookupDstBlend(name, forced)) {
                        dstOp = forced;
                        dstBlend = true;
                    } else if(name == "AdditiveAlphaBlend") {
                        dstOp = krkr::sdl::gpu::DstBlendOp::AdditiveAlphaBlend;
                        dstBlend = true;
                    } else {
                        NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                }
                // TVPAlphaBlend 只混合 RGB，目标 alpha 保持不变。
                krkr::sdl::gpu::BlendMode blendMode =
                    krkr::sdl::gpu::BlendMode::None;
                if(name == "AlphaBlend")
                    blendMode = krkr::sdl::gpu::BlendMode::Alpha;
                else if(name == "AdditiveAlphaBlend")
                    blendMode = krkr::sdl::gpu::BlendMode::AddAlpha;
                else if(name == "AddBlend")
                    blendMode = krkr::sdl::gpu::BlendMode::Add;
                else if(name == "DarkenBlend")
                    blendMode = krkr::sdl::gpu::BlendMode::Darken;
                else if(name == "LightenBlend")
                    blendMode = krkr::sdl::gpu::BlendMode::Lighten;
                else if(!exactCopy && !rgbCopy && !dstBlend)
                    return false;
                tTVPRect rcsrc = textures[0].second;
                tTVPRect rdst = rctar;
                auto *dst = AsHybrid(tar);
                auto *src = AsHybrid(textures[0].first);
                // 这条路径按 4 字节/像素处理；Gray 等其它格式必须由各自的
                // 专门路径（如 TryGpuColorMap）接管，绝不能落到这里。
                if(!dst || !src || src->GetFormat() != TVPTextureFormat::RGBA ||
                   dst->GetFormat() != TVPTextureFormat::RGBA) {
                    if(IsSupportedName(name))
                        NoteFallback(FallbackKind::NotHybrid, name);
                    return false;
                }
                // 自拷贝、源目标位置一致**且尺寸相等**：软件侧只是原地 memcpy，
                // 等价于无操作。直接跳过，避免把屏幕图层判脏而触发整幅重传。
                // CopyOpaqueImage 会改 alpha、CopyMask 会改
                // alpha，都不是无操作。 尺寸必须一起比：尺寸不同意味着软件会"先
                // Resize 到临时纹理再 画回"，是实打实的缩放——只比左上角会把
                // dst==src 的缩放整条
                // 吞掉（不重采样、不回退、不记账）；那种情况要往下走到重采样或
                // Scale 回退。
                if(!dstBlend && dst == src && rcsrc.right >= rcsrc.left &&
                   rcsrc.bottom >= rcsrc.top && rcsrc.left == rctar.left &&
                   rcsrc.top == rctar.top &&
                   rcsrc.get_width() == rctar.get_width() &&
                   rcsrc.get_height() == rctar.get_height())
                    return true;
                // 缩放：先按软件语义裁剪，再用同源权重表在 GPU 上重采样，之后
                // 源/目标尺寸相等，继续走下面的 1:1 路径（软件也是先 Resize 再
                // DoRender）。t12
                // 起最近邻（StretchType=0）也走这条：权重重采样的 Nearest
                // 模式逐字复刻 ImageOps::resizeNearest 的 double 映射，
                // 与软件逐字节相同。
                ResampledSource resampled;
                // 翻转（倒置源矩形）用绝对值算源尺寸：否则 sh 为负会让
                // nearestScaled 误判成"需要缩放"，把同尺寸翻转吞成
                // NothingToDraw。
                const int rawSrcW = std::abs(rcsrc.right - rcsrc.left);
                const int rawSrcH = std::abs(rcsrc.bottom - rcsrc.top);
                const bool nearestScaled = StretchTypeValue() == 0 &&
                    (rdst.get_width() != rawSrcW ||
                     rdst.get_height() != rawSrcH);
                if(NeedsWeightedScale(rdst, rcsrc) || nearestScaled) {
                    const ResampleOutcome outcome = TryGpuWeightedResample(
                        method, tar, textures[0].first, rdst, rcsrc, resampled);
                    if(outcome == ResampleOutcome::NothingToDraw)
                        return true; // 与软件一致：裁完没有像素可画
                    if(outcome == ResampleOutcome::Fallback)
                        return Query().active; // 预判：会接管（taken 已置位）
                }
                // tTVPRect 的 right/bottom 是开区间；倒置的 rect 表示翻转。
                const int sw = std::abs(rcsrc.right - rcsrc.left);
                const int sh = std::abs(rcsrc.bottom - rcsrc.top);
                const int sx = std::min(rcsrc.left, rcsrc.right);
                const int sy = std::min(rcsrc.top, rcsrc.bottom);
                const bool flipX = rcsrc.right < rcsrc.left;
                const bool flipY = rcsrc.bottom < rcsrc.top;
                const int dw = rdst.right - rdst.left;
                const int dh = rdst.bottom - rdst.top;
                if(sw <= 0 || sh <= 0) {
                    if(IsSupportedName(name))
                        NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                // 翻转对两条路径都精确（CopyRect 自带 flip 参数，双采样走
                // 负向 UV），恒接管。尺寸不一致不接管：软件对"源矩形大于
                // 目标"是裁剪、对放大是插值拉伸，与 GPU 最近邻缩放的语义
                // 不同（tslm 的背景 1280x960→1280x720 实测会被放大）。
                // 走到这里时 Linear/Cubic 的缩放已经在上面重采样成 1:1 了。
                // 带上矩形：G10 翻转默认值之后，"还剩几笔缩放回退"必须能直
                // 接对到具体场景，否则会被当成噪声。
                if(sw != dw || sh != dh) {
                    // 走到这里说明尺寸不等且没被上面的重采样路径接管：不是
                    // 最近邻（已按 ImageOps::resizeNearest 复刻）、就是设备侧
                    // 重采样失败，如实回退并计数。
                    if(IsSupportedName(name)) {
                        static std::set<std::string> announcedScale;
                        if(announcedScale.insert(name).second)
                            std::fprintf(
                                stderr,
                                "[gpu-fallback] %s 的缩放请求回退软件："
                                "源 (%d,%d)-(%d,%d) %dx%d → 目标 %dx%d"
                                "（StretchType=%d）\n",
                                name.c_str(), rcsrc.left, rcsrc.top,
                                rcsrc.right, rcsrc.bottom, sw, sh, dw, dh,
                                StretchTypeValue());
                        NoteFallback(FallbackKind::Scale, name);
                    }
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.upload");
                    if(!dst->EnsureGpu() ||
                       (!resampled.Active() && !src->EnsureGpu())) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                }
                krkr::sdl::gpu::Texture &srcGpu =
                    resampled.Active() ? *resampled.texture : *src->Gpu();
                if(dstBlend) {
                    // 双采样路径不能采样正在绘制的纹理，自拷贝交给软件路径
                    // （t30：与 TryGpuAlphaD 的自拷贝分类一致，记 NotHybrid，
                    // 不再落到 kind=unspecified）。走过重采样时读的是独立
                    // scratch（目标另由快照提供），安全。
                    if(!resampled.Active() && dst == src) {
                        NoteFallback(FallbackKind::NotHybrid, name);
                        return false;
                    }
                    // 这些算子要读目标像素，走双采样路径；局部矩形用 region
                    // 表达（viewport＋scissor＋源矩形原点），源纹理可以是小图，
                    // 尺寸比由着色器按 textureSize 换算。翻转/缩放由
                    // MakeBlendRegion 明确拒绝并回退软件（见其注释）。
                    krkr::sdl::gpu::BlendRegion region;
                    if(!krkr::sdl::gpu::MakeBlendRegion(
                           rdst, rcsrc, region, NearestStretch(), true)) {
                        if(flipX || flipY)
                            NoteFallback(FallbackKind::Flip, name);
                        else if(sw != dw || sh != dh)
                            NoteFallback(FallbackKind::Scale, name);
                        else
                            NoteFallback(FallbackKind::Geometry, name);
                        return false;
                    }
                    // opacity 由 GetRenderMethod 每次写好；不同方法类的参数 id
                    // 不一致，只能经 EnumParameterID 查。只有 CopyOpaqueImage/
                    // CopyMask 本来就没有这个参数，其余取不到必须回退软件并
                    // 报出来——静默按 255 会把 opa<255 画成不透明。
                    int opa = 255;
                    const bool hasOpacity = MethodOpacity(method, opa);
                    if(!hasOpacity && name != "CopyOpaqueImage" &&
                       name != "CopyMask") {
                        ReportOpacityFallback(name);
                        return false;
                    }
                    {
                        // G7b 前置的两个可选参数：只有装饰器（走双采样混合的
                        // 家族）才有；未设置时 sourceColor==0、threshold==-1，
                        // 着色器走与旧版逐位相同的路径。
                        auto *params = AsBlendParams(method);
                        const uint32_t sourceColor =
                            params ? params->SourceColor() : 0;
                        const int alphaThreshold =
                            params ? params->AlphaThreshold() : -1;
                        KRKR2_ZONE("render.gpu.blend2");
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        }
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        } // 预判
                        if(!gpu->BlendWithDst(*dst->Gpu(), srcGpu, dstOp, opa,
                                              0, nullptr, region, sourceColor,
                                              alphaThreshold)) {
                            ReportDeviceFallback(name, gpu->LastError());
                            return false;
                        }
                    }
                    MarkGpuDrawRegion(dst, region);
                    NoteTakeover(name);
                    NoteResampleCommitted(method, resampled);
                    static std::set<std::string> announcedBlend;
                    if(announcedBlend.insert(name).second) {
                        if(hasOpacity && opa != 255)
                            std::fprintf(
                                stderr,
                                "[gpu] 接管 %s opa=%d（双采样整数混合）\n",
                                name.c_str(), opa);
                        else
                            std::fprintf(stderr, "[gpu] 接管 %s\n",
                                         name.c_str());
                    }
                    return true;
                }
                {
                    KRKR2_ZONE("render.gpu.copyrect");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    } // 预判：前置条件都过了，会接管
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    } // 预判
                    if(!gpu->CopyRect(*dst->Gpu(), srcGpu, sx, sy, sw, sh,
                                      rdst.left, rdst.top, dw, dh, exactCopy,
                                      flipX, flipY, blendMode)) {
                        ReportDeviceFallback(name, gpu->LastError());
                        return false;
                    }
                }
                // 只标记脏（按目标矩形）；真正回读推迟到有人访问 CPU 像素时。
                MarkGpuDrawRect(dst,
                                tTVPRect(rdst.left, rdst.top, rdst.left + dw,
                                         rdst.top + dh));
                NoteTakeover(name);
                NoteResampleCommitted(method, resampled);
                const bool ok = true;
                static std::set<std::string> announcedNames;
                if(announcedNames.insert(name).second) {
                    std::fprintf(stderr, "[gpu] 接管 %s (%dx%d)\n",
                                 name.c_str(), sw, sh);
                }
                static bool announcedFull = false;
                static bool announcedPartial = false;
                const bool full = rdst.left == 0 && rdst.top == 0 &&
                    static_cast<tjs_int>(dst->GetWidth()) == dw &&
                    static_cast<tjs_int>(dst->GetHeight()) == dh;
                bool &flag = full ? announcedFull : announcedPartial;
                if(!flag && ok) {
                    flag = true;
                    std::fprintf(
                        stderr,
                        "[gpu] bmCopy(%s) %s %dx%d@(%d,%d) 在 GPU 上执行\n",
                        name.c_str(), full ? "整屏" : "局部", sw, sh, rdst.left,
                        rdst.top);
                }
                return ok;
            }

            // 管理器级参数（t11：自持；只登记软件管理器原本支持的名字）。
            int stretchType = 0; // 旧软件管理器的默认值 stNearest=0
            static constexpr int kStretchTypeLookupPending = -2;
            int compatStretchTypeId = kStretchTypeLookupPending;
            int compatStretchType = -1; // 已镜像给软件回退的 StretchType
            // 方法对象缓存：同名复用，参数值跨调用保留。
            std::map<std::string, GpuRenderMethod *> gpuMethods;
            // SetRenderTarget 记录的目标：BeginStencil 在 reftex
            // 为空时用它定尺寸。
            iTVPTexture2D *currentRenderTarget = nullptr;
            // 借用的共享设备：所有权在 SdlGpu.cpp，这里不 Reset。
            krkr::sdl::gpu::Device *gpu = nullptr;
            bool deviceTried = false;
            bool gpuCopy = false;
            // 完成路径的 GPU 归属（哪些算子必须先问 GPU）。
            bool gpuAuthority = false;
            // 是否允许释放 CPU 镜像（HybridTexture::SetGpuAuthority）。
            bool dropCpuPixels = false;
            // 尺寸变化的写时复制是否在 GPU 上做（KRKR2_GPU_RESIZE_COPY，
            // 默认开启；=0 仅作诊断退回 CPU 行拷贝）。
            bool resizeCopy = true;
        };

        iTVPRenderManager *Create() { return new GpuRenderManager(); }
    } // namespace

    long long SoftwareCompositionCount() {
        return Fallbacks().compositionTotal;
    }

    SoftwareCompositionRecord LastSoftwareComposition() {
        FallbackStats &stats = Fallbacks();
        SoftwareCompositionRecord record;
        record.method = stats.compositionMethod;
        record.kind = stats.compositionKind;
        record.left = stats.compositionRect[0];
        record.top = stats.compositionRect[1];
        record.right = stats.compositionRect[2];
        record.bottom = stats.compositionRect[3];
        return record;
    }

    bool GpuStrictModeEnabled() {
        // t14a：严格语义是唯一行为，开关不再读取（保留查询供诊断/单测）。
        return true;
    }

    bool HasStencil(iTVPRenderManager *manager) {
        // 软件管理器不实现 StencilCapability，所以这里自然返回 false。
        auto *capability = dynamic_cast<StencilCapability *>(manager);
        return capability && capability->HasStencil();
    }

    void SetStencilState(iTVPRenderManager *manager, int compare, int ref,
                         int writeMask) {
        if(auto *capability = dynamic_cast<StencilCapability *>(manager))
            capability->SetStencilState(compare, ref, writeMask);
    }

    TakeOverProbe
    WillTakeOverTriangles(iTVPRenderManager *manager, iTVPRenderMethod *method,
                          iTVPTexture2D *target, const tTVPRect &rcclip,
                          const tTVPPointD *pttar, iTVPTexture2D *src,
                          const tTVPRect &rcsrc) {
        auto *passthrough = dynamic_cast<GpuRenderManager *>(manager);
        if(!passthrough)
            return TakeOverProbe{};
        return passthrough->ProbeTriangles(method, target, rcclip, pttar, src,
                                           rcsrc);
    }
    TakeOverProbe WillTakeOver(iTVPRenderManager *manager,
                               iTVPRenderMethod *method, iTVPTexture2D *target,
                               const tTVPRect &rctar, iTVPTexture2D *src,
                               const tTVPRect &rcsrc) {
        // 只有 hardware 管理器能回答（软件管理器没有 GPU 路径可言）。
        auto *passthrough = dynamic_cast<GpuRenderManager *>(manager);
        if(!passthrough)
            return TakeOverProbe{};
        return passthrough->ProbeRect(method, target, rctar, src, rcsrc);
    }
    long long StencilAttachmentAllocCount() {
        auto *device = AcquireSharedDevice();
        return device ? device->StencilAttachmentAllocCount() : 0;
    }

    long long WeightedResampleDrawCount() { return ResampleDraws(); }

    long long WarpDrawCount() { return WarpDraws(); }

    // 8bit 覆盖率合成的笔数（ApplyColorMap 族 + RemoveOpacity）。单测用它确认
    // 真的走 GPU，而不是"两边都回退软件"的假通过（SdlGpuRenderManager.h 不在
    // 本任务的改动范围，声明放 sdlgpu_test.cpp，与 FallbackCount 同一做法）。
    long long ColorMapDrawCount() { return ColorMapDraws(); }

    bool TakenOverOnGpu(const char *name) {
        return name && TakenOver().count(name) != 0;
    }

    bool CopyTakeoverEnabled() { return CopyTakeover(); }

    // 只读诊断（t15）：给定方法名 + 目标（+ 可选源），这一笔会不会被当作
    // "纯覆写"而跳过目标物化。判定与生产路径共用 GpuRenderManager 里同一份
    // IsPureOverwrite，所以这里改不动语义、也不会漂移。
    bool WouldClassifyPureOverwrite(const char *methodName,
                                    iTVPTexture2D *target,
                                    iTVPTexture2D *source) {
        if(!methodName || !target)
            return false;
        // t11：判定用的方法对象从当前（GPU）管理器取，不再向软件管理器要。
        iTVPRenderManager *manager = TVPGetRenderManager();
        if(!manager)
            return false;
        iTVPRenderMethod *method = manager->GetRenderMethod(methodName);
        if(!method)
            return false;
        return GpuRenderManager::WouldSkipTargetRead(method, target, source);
    }

    // 某个回退分类的累计次数；kind 用日志里的短名（"scale"、"areaScale"、
    // "notHybrid"、"geometry"、"missingOver"、"noColor"、"noOpacity"、"flip"）。
    // 验收/单测用它把"回退计数可见"变成可断言事实（进程退出时另有
    // `[gpu-fallback] summary …` 汇总行）。未知分类返回 0。
    long long FallbackCount(const char *kind) {
        if(!kind)
            return 0;
        const FallbackStats &stats = Fallbacks();
        for(int i = 0; i < kFallbackKindCount; ++i) {
            if(std::strcmp(FallbackKindName(static_cast<FallbackKind>(i)),
                           kind) == 0)
                return stats.counts[i];
        }
        return 0;
    }

    void RegisterRenderManager() {
        static bool registered = false;
        if(registered)
            return;
        registered = true;
        TVPRegisterRenderManager("hardware", Create);
    }
} // namespace krkr::sdl::gpu
