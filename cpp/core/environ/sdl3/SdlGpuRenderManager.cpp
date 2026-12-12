#include "SdlGpuRenderManager.h"

#include "RenderManager.h"

#include "ComplexRect.h"

#include "EnvSwitch.h"
#include "Krkr2Profile.h"
#include "SdlGpu.h"
// tTVPGLGammaAdjustTempData：AdjustGamma* 的定点表按软件生成的原样上传。
#include "tvpgl.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <cstdio>
#include <cstring>
#include <cstdlib>

namespace krkr::sdl::gpu {
    namespace {
        // 转发到软件管理器。所有虚函数都必须显式转发：漏掉一个就会走
        // iTVPRenderManager 的默认实现（多数是空操作），表现为静默失效。
        // 回退分类统计：几何/缩放四类 + 颜色/透明度/翻转三类 + Area 缩放
        // 一类（G3 之后它只在"Area 缩放的 GPU 重采样失败"时增长，正常为 0）
        // + 通用转场三类（switch 路径、_d/_a 变体、参数取不到）。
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
            WarpAlpha, // 任意几何上的非预乘 AlphaBlend：软件是
                       // hda_translucent_op 的整数公式，本轮仍走软件
            BlendColorDropped, // 带 color/alpha_threshold
                               // 的一笔无法接管：软件侧
                               // 不认识这两个参数，回退会静默丢参数
            StencilUnavailable, // BeginStencil 拿不到模板附件（或尺寸未知）：
                                // 带模板的绘制不能装作有模板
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
                    return "任意几何上的非预乘 AlphaBlend（hda_translucent_op"
                           " 整数公式）本轮仍走软件；预乘的 AlphaBlend_a /"
                           " PerspectiveAlphaBlend_a 已由顶点管线逐位复刻";
                case FallbackKind::BlendColorDropped:
                    return "带 color/alpha_threshold 的一笔被拒：软件侧不认识"
                           "这两个参数，回退会丢参数（画面与带颜色的期望不同）";

                case FallbackKind::StencilUnavailable:
                    return "模板能力不可用（拿不到 D24S8 附件或尺寸未知）："
                           "带模板的绘制不能装作有模板";
                default:
                    return "未知原因";
            }
        }

        struct FallbackStats {
            long long counts[kFallbackKindCount] = {};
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

        void PrintFallbackSummary() {
            FallbackStats &stats = Fallbacks();
            long long total = 0;
            for(int i = 0; i < kFallbackKindCount; ++i)
                total += stats.counts[i];
            std::fprintf(stderr, "[gpu-fallback] summary total=%lld", total);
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

        // ---- G7b 前置：Alpha*/Ps* 混合的可选参数 color / alpha_threshold ----
        //
        // 全仓库没有 *_color* / *_AlphaTest 方法名的软件实现，所以不注册新名字
        // （2026-12-12-motionplayer-render-manager-migration.md 的已定决策
        // 2）： 给现有走双采样混合的方法对象挂两个**可选参数**，插件按
        // EnumParameterID("color")/("alpha_threshold") 是否 >= 0 判断这一笔能否
        // 带颜色参数，不再看 IsSoftware()。
        //
        // 装饰器把其余一切转发给软件方法对象，所以既有取值（opacity、以及
        // ConstColorAlphaBlend 之类本来就有的 color 参数）不受影响。软件回退时
        // 必须用 Inner()：软件侧会 dynamic_cast 到 tTVPRenderMethod_Software。
        constexpr int kBlendColorParamId = 0x474B0001; // 'GK'+1
        constexpr int kAlphaThresholdParamId = 0x474B0002;

        class BlendParamsMethod final : public iTVPRenderMethod {
        public:
            explicit BlendParamsMethod(iTVPRenderMethod *inner) : inner(inner) {
                SetName(inner->GetName());
            }
            iTVPRenderMethod *Inner() const { return inner; }
            // 未设置时返回 0 / -1，调用方据此走"不带参数"的旧路径。
            uint32_t SourceColor() const { return color; }
            int AlphaThreshold() const { return hasThreshold ? threshold : -1; }

            int EnumParameterID(const char *name) override {
                if(name && std::strcmp(name, "color") == 0)
                    return kBlendColorParamId;
                if(name && std::strcmp(name, "alpha_threshold") == 0)
                    return kAlphaThresholdParamId;
                return inner->EnumParameterID(name);
            }
            void SetParameterColor4B(int id, unsigned int clr) override {
                if(id == kBlendColorParamId) {
                    color = clr;
                    return;
                }
                inner->SetParameterColor4B(id, clr);
            }
            bool QueryParameterColor4B(int id, unsigned int &clr) override {
                if(id == kBlendColorParamId) {
                    clr = color;
                    return true;
                }
                return inner->QueryParameterColor4B(id, clr);
            }
            void SetParameterInt(int id, int value) override {
                if(id == kAlphaThresholdParamId) {
                    // 阈值按 8 位 alpha 比较，越界值夹到 [0,255]；否则推到
                    // 着色器时会被 0xff 掩码静默折返成别的阈值。
                    threshold = value < 0 ? 0 : (value > 255 ? 255 : value);
                    hasThreshold = true;
                    return;
                }
                inner->SetParameterInt(id, value);
            }
            bool QueryParameterInt(int id, int &value) override {
                if(id == kAlphaThresholdParamId) {
                    if(!hasThreshold)
                        return false;
                    value = threshold;
                    return true;
                }
                return inner->QueryParameterInt(id, value);
            }
            void SetParameterUInt(int id, unsigned int value) override {
                inner->SetParameterUInt(id, value);
            }
            void SetParameterPtr(int id, const void *value) override {
                inner->SetParameterPtr(id, value);
            }
            void SetParameterFloat(int id, float value) override {
                inner->SetParameterFloat(id, value);
            }
            void SetParameterOpa(int id, int value) override {
                inner->SetParameterOpa(id, value);
            }
            bool QueryParameterOpa(int id, int &value) override {
                return inner->QueryParameterOpa(id, value);
            }
            bool QueryParameterPtr(int id, const void *&value) override {
                return inner->QueryParameterPtr(id, value);
            }
            void SetParameterFloatArray(int id, float *value, int n) override {
                inner->SetParameterFloatArray(id, value, n);
            }
            iTVPRenderMethod *SetBlendFuncSeparate(int func, int srcRGB,
                                                   int dstRGB, int srcAlpha,
                                                   int dstAlpha) override {
                inner->SetBlendFuncSeparate(func, srcRGB, dstRGB, srcAlpha,
                                            dstAlpha);
                return this;
            }
            bool IsBlendTarget() override { return inner->IsBlendTarget(); }

        private:
            iTVPRenderMethod *inner;
            // 0 = 未设置（不缩放源颜色）；这不是"透明黑"的快捷方式——
            // 插件要传 0x00000000 时本来就没有可见像素。
            uint32_t color = 0;
            int threshold = 0;
            bool hasThreshold = false;
        };

        BlendParamsMethod *AsBlendParams(iTVPRenderMethod *method) {
            return dynamic_cast<BlendParamsMethod *>(method);
        }
        iTVPRenderMethod *InnerOf(iTVPRenderMethod *method) {
            auto *params = AsBlendParams(method);
            return params ? params->Inner() : method;
        }

        class SoftwarePassthrough final : public iTVPRenderManager,
                                          public StencilCapability {
        public:
            SoftwarePassthrough() : soft(TVPGetSoftwareRenderManager()) {
                // 开关语义统一在 EnvSwitch.h：0/false/off/no（大小写不敏感）
                // 关闭，空串按默认（关闭），其余非空值开启。
                gpuCopy = krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_COPY", false);
                CopyTakeover() = gpuCopy;
                // GPU 权威托管：GPU 合成开着时默认跟随（可用显式 0 关掉），
                // 关掉 GPU 合成时引擎必须以软件副本为权威，不能释放。
                gpuAuthority =
                    krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_AUTHORITY", gpuCopy);
                // 设了 KRKR2_GPU_STATS 就无条件注册回退汇总：即使一条回退都
                // 没有，也要打出 total=0，否则"没有输出"和"没跑到"分不清。
                if(krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false))
                    ArmFallbackSummary();
            }

            iTVPTexture2D *CreateTexture2D(const void *pixel, int pitch,
                                           unsigned int w, unsigned int h,
                                           TVPTextureFormat::e format,
                                           int flags) override {
                return Wrap(
                    soft->CreateTexture2D(pixel, pitch, w, h, format, flags));
            }
            iTVPTexture2D *CreateTexture2D(tTVPBitmap *bmp) override {
                return Wrap(soft->CreateTexture2D(bmp));
            }
            iTVPTexture2D *CreateTexture2D(TJS::tTJSBinaryStream *s) override {
                return Wrap(soft->CreateTexture2D(s));
            }
            iTVPTexture2D *CreateTexture2D(unsigned int neww, unsigned int newh,
                                           iTVPTexture2D *tex) override {
                // 写时复制：等尺寸且双方都是双驻留纹理时在 GPU 上完成拷贝，
                // 避免把源纹理整幅拉回 CPU 再上传。镜像标记为陈旧，只有真正
                // 需要 CPU 像素时才回读。
                auto *src = AsHybrid(tex);
                if(gpu && src && neww == src->GetWidth() &&
                   newh == src->GetHeight()) {
                    iTVPTexture2D *base = soft->CreateTexture2D(
                        nullptr, 0, neww, newh, TVPTextureFormat::RGBA,
                        RENDER_CREATE_TEXTURE_FLAG_ANY);
                    if(!base)
                        return nullptr;
                    auto *copy = new krkr::sdl::gpu::HybridTexture(*gpu, base);
                    copy->SetGpuAuthority(gpuAuthority);
                    base->Release();
                    if(copy->EnsureGpuAllocated() && src->EnsureGpu() &&
                       gpu->CopyPixels(*copy->Gpu(), *src->Gpu())) {
                        copy->MarkGpuModified();
                        return copy;
                    }
                    delete copy;
                }
                return Wrap(soft->CreateTexture2D(neww, newh, tex));
            }

            iTVPRenderMethod *GetRenderMethod(const char *name,
                                              uint32_t *hint) override {
                iTVPRenderMethod *method = soft->GetRenderMethod(name, hint);
                return WithBlendParams(name, method);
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
                if(!LookupDstBlend(key, op) && key != "AlphaBlend" &&
                   key != "AdditiveAlphaBlend")
                    return method;
                static std::map<std::string, BlendParamsMethod *> *cache =
                    new std::map<std::string, BlendParamsMethod *>;
                const auto it = cache->find(key);
                if(it != cache->end())
                    return it->second;
                auto *wrapper = new BlendParamsMethod(method);
                cache->emplace(key, wrapper);
                return wrapper;
            }

            int EnumParameterID(const char *name) override {
                return soft->EnumParameterID(name);
            }
            void SetParameterUInt(int id, unsigned int value) override {
                soft->SetParameterUInt(id, value);
            }
            void SetParameterInt(int id, int value) override {
                soft->SetParameterInt(id, value);
            }
            void SetParameterPtr(int id, const void *value) override {
                soft->SetParameterPtr(id, value);
            }
            void SetParameterFloat(int id, float value) override {
                soft->SetParameterFloat(id, value);
            }
            bool QueryParameterInt(int id, int &value) override {
                return soft->QueryParameterInt(id, value);
            }

            bool IsSoftware() override { return soft->IsSoftware(); }

            // 能力查询（与 IsSoftware() 分离，见 RenderManager.h 的注释）：
            // 混合/文字算子在 SDL_GPU 上自己算，所以“这一笔能交给 GPU 合成”。
            // 像素权威仍在 CPU 镜像，IsSoftware() 继续如实转发软件管理器——
            // LayerIntf 的 IsGPU 分支、9-patch、motionplayer 都不受这里影响。
            bool IsGpuComposited() override { return true; }

            // 管理器级的原始 StretchType（软件 SetParameterInt 已把它截断到
            // 0..3）：0=Nearest、1=Area、2=Linear、3=Cubic。取不到时按 0 处理，
            // 与既有 NearestStretch() 的口径一致。
            int StretchTypeValue() {
                const int id = soft->EnumParameterID("StretchType");
                int value = 0;
                if(id < 0 || !soft->QueryParameterInt(id, value))
                    return 0;
                return value;
            }

            // 当前插值模式是否为最近邻：只有它与 GPU 的固定采样器一致，
            // 1:1 之外的缩放才能交给既有最近邻路径；Linear/Cubic 走权重重采样，
            // Area 仍回退软件（见 TryGpuWeightedResample）。
            bool NearestStretch() { return StretchTypeValue() == 0; }
            const char *GetName() override { return "hardware"; }
            krkr::render::TextureStorage GetTextureStorage() const override {
                return soft->GetTextureStorage();
            }
            unsigned GetTextureSizeLimit() const override {
                return soft->GetTextureSizeLimit();
            }
            bool GetRenderStat(unsigned int &drawCount,
                               uint64_t &vmemsize) override {
                return soft->GetRenderStat(drawCount, vmemsize);
            }
            bool GetTextureStat(iTVPTexture2D *texture,
                                uint64_t &vmemsize) override {
                return soft->GetTextureStat(texture, vmemsize);
            }

            // ---- G7b：模板与渲染目标 ----
            //
            // 有 GPU 设备时模板是真的生效的（D24S8 附件 + 每笔绘制绑附件），
            // 没有设备/着色器时 StencilCapability 不提供（HasStencil() 为
            // false），调用方走不依赖模板的路径——绝不能"假装有模板"却画出
            // 未被遮罩的像素。软件管理器的 Begin/EndStencil 仍按原样转发。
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
                    soft->BeginStencil(reftex);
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
                else
                    soft->EndStencil();
            }
            // SetRenderTarget 的 GPU 实现：记录当前目标（BeginStencil 在 reftex
            // 为空时用它定尺寸）。绘制方法自带 dst 参数，所以这里不需要切换
            // 渲染通道；软件侧仍如实转发，保持像素权威语义不变。
            void SetRenderTarget(iTVPTexture2D *target) override {
                currentRenderTarget = target;
                soft->SetRenderTarget(target);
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
            // 软件在"四边形不是轴对齐矩形"时走 TVPImageOps::WarpPerspective：
            // 解出源四边形 → 目标四边形的单应映射并求逆，对 clip 内每个像素用
            // double 反投影求源位置再采样（四边形外继续外推，越界采到 0），
            // 最后把整块 clip 交给渲染方法做 1:1 合成。
            //
            // GPU 侧用同一张单应映射：顶点是 clip 矩形的四角，每个顶点带源像素
            // 索引空间的齐次坐标 (u*d, v*d, d)，片元做透视除法并按软件的 1/32
            // 量化双线性采样（见 gpu_warp.frag）。float 与 double 的差别就是本
            // 任务声明的几何容差。

            struct Mat3 {
                double m[9]; // 行优先
            };

            static Mat3 Mat3Mul(const Mat3 &a, const Mat3 &b) {
                Mat3 r{};
                for(int i = 0; i < 3; ++i)
                    for(int j = 0; j < 3; ++j) {
                        double sum = 0;
                        for(int k = 0; k < 3; ++k)
                            sum += a.m[i * 3 + k] * b.m[k * 3 + j];
                        r.m[i * 3 + j] = sum;
                    }
                return r;
            }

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

            // 单位方形 (0,0),(1,0),(1,1),(0,1) → 四点（LT,RT,RB,LB）的单应。
            static bool SquareToQuad(const tTVPPointD q[4], Mat3 &out) {
                const double sx = q[0].x - q[1].x + q[2].x - q[3].x;
                const double sy = q[0].y - q[1].y + q[2].y - q[3].y;
                if(std::fabs(sx) < 1e-12 && std::fabs(sy) < 1e-12) {
                    // 仿射（平行四边形）：最后一行为 (0,0,1)。
                    out = { { q[1].x - q[0].x, q[3].x - q[0].x, q[0].x,
                              q[1].y - q[0].y, q[3].y - q[0].y, q[0].y, 0.0,
                              0.0, 1.0 } };
                    return true;
                }
                const double dx1 = q[1].x - q[2].x, dx2 = q[3].x - q[2].x;
                const double dy1 = q[1].y - q[2].y, dy2 = q[3].y - q[2].y;
                const double den = dx1 * dy2 - dx2 * dy1;
                if(!std::isfinite(den) || std::fabs(den) < 1e-12)
                    return false;
                const double g = (sx * dy2 - dx2 * sy) / den;
                const double h = (dx1 * sy - sx * dy1) / den;
                out = { { q[1].x - q[0].x + g * q[1].x,
                          q[3].x - q[0].x + h * q[3].x, q[0].x,
                          q[1].y - q[0].y + g * q[1].y,
                          q[3].y - q[0].y + h * q[3].y, q[0].y, g, h, 1.0 } };
                return true;
            }

            // 求"目标窗口坐标 → 源像素索引坐标"的齐次矩阵，并算出 clip 四角的
            // 齐次值。
            //
            // 顶点是像素**角点**坐标（clip 的 left/top 就是角点），而单应映射
            // 的输入是像素**索引**坐标：软件对像素下标 X 求值（warpRows 的
            // emit(x, ...) 里 x 已经减过 rcclip 原点），而它构造矩阵时也把目标
            // 点减了同一个原点，两者互相抵消。所以窗口角点只需要减半像素，
            // **不能**再减 rcclip 的原点。
            //
            // dst/src 四边形都是绝对坐标，映射本身已按绝对坐标定义；多减一次
            // 原点会让整块按 -origin 偏移取样（imageops 夹具的 rcclip 是
            // (8,8,80,80)，实测整块面板错位 8px、max_delta=255，见 sdlgpu_test
            // 的 "warp quads honour a non-zero rcclip origin"）。
            static bool
            BuildWarpCorners(const tTVPPointD dst[4], const tTVPPointD src[4],
                             const tTVPRect &clip,
                             krkr::sdl::gpu::WarpCorner corners[4]) {
                Mat3 unitToDst{}, unitToSrc{}, dstToUnit{};
                if(!SquareToQuad(dst, unitToDst) ||
                   !SquareToQuad(src, unitToSrc) ||
                   !Mat3Inverse(unitToDst, dstToUnit))
                    return false;
                const Mat3 dstToSrc = Mat3Mul(unitToSrc, dstToUnit);
                const Mat3 shift = { { 1.0, 0.0, -0.5, 0.0, 1.0, -0.5, 0.0, 0.0,
                                       1.0 } };
                const Mat3 map = Mat3Mul(dstToSrc, shift);
                const double xs[4] = { static_cast<double>(clip.left),
                                       static_cast<double>(clip.right),
                                       static_cast<double>(clip.right),
                                       static_cast<double>(clip.left) };
                const double ys[4] = { static_cast<double>(clip.top),
                                       static_cast<double>(clip.top),
                                       static_cast<double>(clip.bottom),
                                       static_cast<double>(clip.bottom) };
                for(int i = 0; i < 4; ++i) {
                    const double hx =
                        map.m[0] * xs[i] + map.m[1] * ys[i] + map.m[2];
                    const double hy =
                        map.m[3] * xs[i] + map.m[4] * ys[i] + map.m[5];
                    const double hw =
                        map.m[6] * xs[i] + map.m[7] * ys[i] + map.m[8];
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
            //   非预乘的 AlphaBlend（软件 hda_translucent_op）仍是另一套整数
            //     公式，本轮整条回退软件并计数（见 PrepareWarpQuad）。
            static bool FallbackAlphaName(const std::string &name) {
                return name == "AlphaBlend";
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
                int opacity = 255;
                tTVPRect clip;
                krkr::sdl::gpu::WarpCorner corners[4] = {};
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
                if(!WarpBlendOf(name, blend)) {
                    // 只剩非预乘的 AlphaBlend：软件公式是
                    // hda_translucent_op<alpha_blend_func>（按 (sa*opa)>>8 缩源
                    // alpha 后 d+((s-d)*a)>>8，目标 alpha 保留），与 _a 的预乘
                    // 空间完全不同，本轮整条回退软件、计 warpAlpha。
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
                // 当双线性； Cubic(3) 要 4 抽头查表，本轮没做 → 回退并计数。
                const int stretch = StretchTypeValue();
                if(stretch == 0)
                    out.filter = krkr::sdl::gpu::WarpFilter::Nearest;
                else if(stretch == 1 || stretch == 2)
                    out.filter = krkr::sdl::gpu::WarpFilter::Linear;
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
                if(!BuildWarpCorners(dst, src, clip, out.corners)) {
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
                    NoteFallback(FallbackKind::NotHybrid, p.name);
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.warp");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    } // 预判
                    if(!gpu->WarpQuad(
                           *p.dst->Gpu(), *p.src->Gpu(), p.filter, p.blend,
                           p.clip.left, p.clip.top, p.clip.right - p.clip.left,
                           p.clip.bottom - p.clip.top, p.corners, p.sampleX,
                           p.sampleY, p.sampleW, p.sampleH, p.opacity)) {
                        NoteFallback(FallbackKind::FreeGeom, p.name);
                        return false;
                    }
                }
                p.dst->MarkGpuModified();
                ++WarpDraws();
                NoteTakeover(p.name);
                static std::set<std::string> announced;
                if(announced.insert(p.name).second)
                    std::fprintf(stderr,
                                 "[gpu] 接管 %s（任意几何：顶点透视绘制）\n",
                                 p.name.c_str());
                return true;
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
                // 缩放请求不受 KRKR2_GPU_COPY 限制：Linear/Cubic 的权重重采样
                // 与 AlphaBlend_d、文字合成同类，属于 GPU 后端的一致性能力
                // （不接管就得整条丢给软件 Resize），不是可选加速。
                if(gpuCopy || WantsScaledBlit(rctar, textures)) {
                    if(TryGpuFill(method, tar, rctar))
                        return;
                    if(TryGpuCopy(method, tar, rctar, textures))
                        return;
                }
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
                if(TryGpuFilter(method, tar, rctar, textures))
                    return;
                // 文字合成（ApplyColorMap 族 / RemoveOpacity）：源是 8bit
                // 覆盖率纹理，不受 KRKR2_GPU_COPY 开关限制（和 AlphaBlend_d
                // 一样 是一致性修正，不是可选加速）。
                if(TryGpuColorMap(method, tar, rctar, textures))
                    return;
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
                soft->OperateRect(InnerOf(method), tar, reftar, rctar,
                                  textures);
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
                if(TryRectTriangles(method, nTriangles, target, reftar, rcclip,
                                    pttar, textures))
                    return;
                if(TryGpuWarpTriangles(method, nTriangles, target, reftar,
                                       rcclip, pttar, textures))
                    return;
                soft->OperateTriangles(InnerOf(method), nTriangles, target,
                                       reftar, rcclip, pttar, textures);
            }
            void
            OperatePerspective(iTVPRenderMethod *method, int nQuads,
                               iTVPTexture2D *target, iTVPTexture2D *reftar,
                               const tTVPRect &rcclip, const tTVPPointD *pttar,
                               const tRenderTexQuadArray &textures) override {
                // 不再有"轴对齐矩形快路径"：软件自己的矩形分支对四点布局
                // 会算出零宽矩形、TVPIntersectRect 失败后照样落到
                // WarpPerspective，所以顶点管线才是与软件同一条路（1:1 与
                // 缩放都对）。
                if(TryGpuWarpPerspective(method, nQuads, target, rcclip, pttar,
                                         textures))
                    return;
                soft->OperatePerspective(InnerOf(method), nQuads, target,
                                         reftar, rcclip, pttar, textures);
            }

        private:
            iTVPTexture2D *Wrap(iTVPTexture2D *base) {
                // RGBA 图层会被 GPU 合成；Gray(8bpp) 是文字覆盖率纹理，
                // 由 ApplyColorMap 族在 GPU 上采样。其他格式继续走软件。
                if(!base ||
                   (base->GetFormat() != TVPTextureFormat::RGBA &&
                    base->GetFormat() != TVPTextureFormat::Gray))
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
                    hybrid->SetGpuAuthority(gpuAuthority);
                    return hybrid;
                }
                return base;
            }

            static krkr::sdl::gpu::HybridTexture *AsHybrid(iTVPTexture2D *t) {
                return dynamic_cast<krkr::sdl::gpu::HybridTexture *>(t);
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
            // EnumParameterID；取不到就返回 false，调用方回退软件并报出方法名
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
            // 目标纹理范围、按比例收缩源矩形，再 TVPImageOps::Resize 到一张目标
            // 尺寸的临时纹理，最后用同一个渲染方法 DoRender。这里复刻同一条流水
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
                if(mode < 1 || mode > 3) {
                    // 最近邻缩放由既有路径处理，不该走到这里。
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
                    NoteFallback(FallbackKind::Scale, name);
                    return ResampleOutcome::Fallback;
                }
                auto *result = gpu->ResampleScratch(dw, dh);
                if(!result) {
                    NoteFallback(FallbackKind::Scale, name);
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
                                  : (mode == 1 ? krkr::sdl::gpu::ResampleMode::
                                                     AreaUpscale
                                               : krkr::sdl::gpu::ResampleMode::
                                                     Linear));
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
                    : (mode == 3 ? "Cubic"
                                 : (mode == 1 ? "Area/upLinear" : "Linear"));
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
                   (!resampled.Active() && !src->EnsureGpu()))
                    return false;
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
                    if(!gpu->BlendAlphaD(*dst->Gpu(), srcGpu, opa, region))
                        return false;
                }
                dst->MarkGpuModified();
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
                if(maskFill) {
                    int maskValue = 0;
                    const int opaId = method->EnumParameterID("opacity");
                    if(opaId < 0 ||
                       !method->QueryParameterOpa(opaId, maskValue))
                        return false;
                    const int w = rctar.right - rctar.left;
                    const int h = rctar.bottom - rctar.top;
                    if(w <= 0 || h <= 0)
                        return false;
                    if(!dst->EnsureGpu())
                        return false;
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    }
                    if(!gpu->FillAlphaRect(*dst->Gpu(), rctar.left, rctar.top,
                                           w, h, maskValue))
                        return false;
                    dst->MarkGpuModified();
                    NoteTakeover(name);
                    static std::set<std::string> announcedMask;
                    if(announcedMask.insert(name).second)
                        std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                    return true;
                }
                if(colorBlend) {
                    const int colorId = method->EnumParameterID("color");
                    const int opaId = method->EnumParameterID("opacity");
                    if(colorId < 0 || opaId < 0)
                        return false;
                    unsigned int clr = 0;
                    int opa = 255;
                    if(!method->QueryParameterColor4B(colorId, clr) ||
                       !method->QueryParameterOpa(opaId, opa))
                        return false;
                    const int w = rctar.right - rctar.left;
                    const int h = rctar.bottom - rctar.top;
                    if(w <= 0 || h <= 0)
                        return false;
                    if(!dst->EnsureGpu())
                        return false;
                    krkr::sdl::gpu::DstBlendOp op =
                        krkr::sdl::gpu::DstBlendOp::ConstColorAlphaBlend;
                    if(name == "ConstColorAlphaBlend_d")
                        op = krkr::sdl::gpu::DstBlendOp::ConstColorAlphaBlendD;
                    else if(name == "ConstColorAlphaBlend_a")
                        op = krkr::sdl::gpu::DstBlendOp::ConstColorAlphaBlendA;
                    {
                        KRKR2_ZONE("render.gpu.blend2");
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        }
                        if(!gpu->FillWithDstBlend(*dst->Gpu(), rctar.left,
                                                  rctar.top, w, h, op, clr,
                                                  opa))
                            return false;
                    }
                    dst->MarkGpuModified();
                    NoteTakeover(name);
                    static std::set<std::string> announcedColor;
                    if(announcedColor.insert(name).second)
                        std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                    return true;
                }
                const int colorId = method->EnumParameterID("color");
                if(colorId < 0)
                    return false;
                unsigned int colour = 0;
                if(!method->QueryParameterColor4B(colorId, colour)) {
                    // 方法类没实现 QueryParameterColor4B 时取不到颜色，
                    // 只能回退软件（t24 之前 FillColor 就是这样静默回退的）。
                    NoteFallback(FallbackKind::NoColor, name);
                    return false;
                }
                const int w = rctar.right - rctar.left;
                const int h = rctar.bottom - rctar.top;
                if(w <= 0 || h <= 0)
                    return false;
                if(!dst->EnsureGpu())
                    return false;
                const bool writeAlpha = argbFill;
                if(Query().active) {
                    Query().taken = true;
                    return true;
                }
                if(!gpu->FillRect(*dst->Gpu(), rctar.left, rctar.top, w, h,
                                  colour, writeAlpha, 0))
                    return false;
                dst->MarkGpuModified();
                NoteTakeover(name);
                static std::set<std::string> announced;
                if(announced.insert(name).second)
                    std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                return true;
            }

            // ConstAlphaBlend_SD/_SD_a/_SD_d：软件侧 OperateRect 收到两个纹理，
            // 结果只由 (src1, src2) 决定，与目标原内容无关。这里要求三张纹理
            // 同尺寸、目标整张、两个源矩形都从 (0,0) 起（部分矩形交给软件）。
            bool TryGpuSdBlend(iTVPRenderMethod *method, iTVPTexture2D *tar,
                               const tTVPRect &rctar,
                               const tRenderTexRectArray &textures) {
                krkr::sdl::gpu::DstBlendOp op;
                if(!LookupDstBlend(method->GetName(), op) || !IsSdBlend(op))
                    return false;
                auto *dst = AsHybrid(tar);
                auto *src1 = AsHybrid(textures[0].first);
                auto *src2 = AsHybrid(textures[1].first);
                if(!dst || !src1 || !src2 || dst == src1 || dst == src2 ||
                   src1 == src2) {
                    NoteFallback(FallbackKind::NotHybrid, method->GetName());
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
                // 两个源必须同尺寸、同原点、同翻转方向：双采样着色器只有
                // 一个源矩形。
                if(dw <= 0 || dh <= 0 || std::abs(w1) != std::abs(w2) ||
                   std::abs(h1) != std::abs(h2)) {
                    NoteFallback(FallbackKind::Scale, method->GetName());
                    return false;
                }
                krkr::sdl::gpu::BlendRegion region;
                // 尺寸不一致不接管（软件是裁剪/插值拉伸，与 GPU 最近邻缩放
                // 语义不同）；翻转仍精确接管。
                if(!krkr::sdl::gpu::MakeBlendRegion(rctar, rc1, region, false,
                                                    true) ||
                   rc2.left != rc1.left || rc2.top != rc1.top ||
                   (rc2.right < rc2.left) != (rc1.right < rc1.left) ||
                   (rc2.bottom < rc2.top) != (rc1.bottom < rc1.top)) {
                    NoteFallback(FallbackKind::Geometry, method->GetName());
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
                   region.srcX + region.srcW >
                       static_cast<int>(src2->GetWidth()) ||
                   region.srcY + region.srcH >
                       static_cast<int>(src2->GetHeight())) {
                    NoteFallback(FallbackKind::Geometry, method->GetName());
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.upload");
                    if(!dst->EnsureGpu() || !src1->EnsureGpu() ||
                       !src2->EnsureGpu())
                        return false;
                }
                int opa = 255;
                if(!MethodOpacity(method, opa)) {
                    ReportOpacityFallback(method->GetName());
                    return false;
                }
                {
                    KRKR2_ZONE("render.gpu.blend2");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    }
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    } // 预判
                    if(!gpu->BlendWithDst(*dst->Gpu(), *src1->Gpu(), op, opa, 0,
                                          src2->Gpu(), region))
                        return false;
                }
                dst->MarkGpuModified();
                NoteTakeover(method->GetName());
                static std::set<std::string> announcedSd;
                if(announcedSd.insert(method->GetName()).second)
                    std::fprintf(stderr, "[gpu] 接管 %s\n",
                                 method->GetName().c_str());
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
                if(!method || textures.size() != 1)
                    return false;
                const std::string &name = method->GetName();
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
                       !method->QueryParameterColor4B(colorId, clr))
                        return false;
                    color = static_cast<int>(clr);
                }
                int opa = 255;
                if(!MethodOpacity(method, opa)) {
                    ReportOpacityFallback(name);
                    return false;
                }
                if(!dst->EnsureGpu() || !mask->EnsureGpu())
                    return false;
                {
                    KRKR2_ZONE("render.gpu.colormap");
                    if(Query().active) {
                        Query().taken = true;
                        return true;
                    }
                    if(!gpu->ColorMap(*dst->Gpu(), *mask->Gpu(), op,
                                      static_cast<uint32_t>(color), opa,
                                      region))
                        return false;
                }
                dst->MarkGpuModified();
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
                   !src2->EnsureGpu() || !rule->EnsureGpu())
                    return false;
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
                           rc2.left, rc2.top, rcr.left, rcr.top, dw, dh))
                        return false;
                }
                dst->MarkGpuModified();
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
                              const tTVPRect &rctar,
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
                if(!fillOnly && textures.size() != 1) {
                    NoteFallback(FallbackKind::Geometry, name);
                    return false;
                }
                const int dw = rctar.right - rctar.left;
                const int dh = rctar.bottom - rctar.top;
                if(dw <= 0 || dh <= 0)
                    return false;
                krkr::sdl::gpu::HybridTexture *src = nullptr;
                tTVPRect rcsrc;
                if(!fillOnly) {
                    src = AsHybrid(textures[0].first);
                    rcsrc = textures[0].second;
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
                if(!dst->EnsureGpu() || (!fillOnly && !src->EnsureGpu()))
                    return false;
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
                                          false))
                            return false;
                        dst->MarkGpuModified();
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
                                         rctar.top, kw, kh))
                            return false;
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
                                              true, false, false))
                                return false;
                        }
                    }
                    {
                        KRKR2_ZONE("render.gpu.filter");
                        if(Query().active) {
                            Query().taken = true;
                            return true;
                        }
                        if(!gpu->Filter(*dst->Gpu(), op, rctar.left, rctar.top,
                                        dw, dh, gammaTables, strength))
                            return false;
                    }
                }
                dst->MarkGpuModified();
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
                // SD 类方法要两个纹理，先单独处理；其余路径都只吃一个源纹理。
                if(textures.size() == 2)
                    return TryGpuSdBlend(method, tar, rctar, textures);
                if(textures.size() != 1) {
                    // SD 方法需要两个纹理（源 + 目标操作数），数量不对时只能
                    // 回退；其它多纹理方法同理，按缺 over 纹理记。
                    if(IsSupportedName(method->GetName()))
                        NoteFallback(method->GetName() == "ConstAlphaBlend_SD"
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
                // 非最近邻插值的缩放：先按软件语义裁剪，再用同源权重表在 GPU
                // 上重采样，之后源/目标尺寸相等，继续走下面的 1:1 路径（软件
                // 也是先 Resize 再 DoRender）。
                ResampledSource resampled;
                if(NeedsWeightedScale(rdst, rcsrc)) {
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
                       (!resampled.Active() && !src->EnsureGpu()))
                        return false;
                }
                krkr::sdl::gpu::Texture &srcGpu =
                    resampled.Active() ? *resampled.texture : *src->Gpu();
                if(dstBlend) {
                    // 双采样路径不能采样正在绘制的纹理，自拷贝交给软件路径。
                    // 走过重采样时读的是独立
                    // scratch（目标另由快照提供），安全。
                    if(!resampled.Active() && dst == src)
                        return false;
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
                                              alphaThreshold))
                            return false;
                    }
                    dst->MarkGpuModified();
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
                        return false;
                    }
                }
                // 只标记脏；真正回读推迟到有人访问 CPU 像素时。
                dst->MarkGpuModified();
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

            iTVPRenderManager *soft;
            // SetRenderTarget 记录的目标：BeginStencil 在 reftex
            // 为空时用它定尺寸。
            iTVPTexture2D *currentRenderTarget = nullptr;
            // 借用的共享设备：所有权在 SdlGpu.cpp，这里不 Reset。
            krkr::sdl::gpu::Device *gpu = nullptr;
            bool deviceTried = false;
            bool gpuCopy = false;
            bool gpuAuthority = false;
        };

        iTVPRenderManager *Create() { return new SoftwarePassthrough(); }
    } // namespace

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
        auto *passthrough = dynamic_cast<SoftwarePassthrough *>(manager);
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
        auto *passthrough = dynamic_cast<SoftwarePassthrough *>(manager);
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
