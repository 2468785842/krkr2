#pragma once

// SDL_GPU 设备的最小封装。这里只提供后端需要的底层能力，不涉及图层合成策略。
//
// 着色器通过 SDL_GPU 需要各平台的预编译字节码，且 vcpkg 的 sdl3-shadercross
// 依赖 directx-dxc，而后者只支持 Windows 与 Linux x64，macOS 无法安装。因此
// 当前只提供 Metal 后端可用的 MSL 源码；Windows/Linux/Android 需要离线用
// glslang + spirv-cross 生成 SPIR-V/DXIL 后再接入，见
// .agents/notes/proposed/architecture/2026-12-07-sdl-gpu-backend.md。

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

#include <SDL3/SDL_gpu.h>

#include "RenderManager.h"

namespace krkr::sdl::gpu {
    // 当前平台是否可能创建 SDL_GPU 设备（不创建，只判断着色器与驱动形态）。
    bool Supported();

    // KRKR2_GPU_STATS 的整层传输统计（诊断与单测共用）。
    //
    // 计数**无条件**累加：每次整层搬运是 3.5MB 级的 memcpy/传输，几次加法可以
    // 忽略；是否打印仍由 KRKR2_GPU_STATS 控制。只统计 HybridTexture 的整层
    // 上传（EnsureGpu）与整层回读（SyncToSoftware）——那是图层级的"整幅搬
    // 运"，图集插入这类局部 Update 不在这里。
    struct TransferStats {
        // 尺寸分档上界：16KB / 64KB / 256KB / 1MB / 4MB，最后一档是 >=4MB。
        // 目的是把"还剩多少次整层搬运"从次数细化到尺寸：字形级传输落在前两
        // 档，1280x720 的整层（3.5MB）落在最后两档。
        static constexpr int BucketCount = 6;
        long long uploads = 0; // 整层上传次数
        long long uploadBytes = 0;
        long long staticUploads =
            0; // 其中源纹理 IsStatic() 的次数（旧 static=）
        long long readbacks = 0; // 整层回读次数（回读与上传是孪生，单独记）
        // 局部（子矩形）上传：HybridTexture::Update 的增量路径（字形图集插入）
        // 只传那一块，不整页重传。单列一类，否则新路径在直方图里是隐形的。
        long long localUploads = 0;
        long long localUploadBytes = 0;
        long long readbackBytes = 0;
        long long uploadBuckets[BucketCount] = {};
        long long readbackBuckets[BucketCount] = {};
    };

    // 进程级累计值的快照（单测只读）。
    TransferStats SnapshotTransferStats();

    // 与退出时打印的 `[gpu-stats] summary …` 同一份文本（不含
    // "[gpu-stats] " 前缀）。既有字段与顺序保持不变，末尾追加
    // readbacks / readbackKB / uploadSizes / readbackSizes。
    std::string FormatGpuStats();

    // 设备与驱动名；失败返回 nullptr。调用方负责 Release。
    // 能直接映射到固定管线混合的运算。Screen 等需要读目标像素的模式不在其中。
    enum class BlendMode { None, Alpha, Add, AddAlpha, Darken, Lighten };

    // 需要读取目标像素的混合，由双采样着色器实现。
    //
    // 名字与 cpp/core/visual/RenderManager.cpp 里真实注册的渲染方法名一一对应：
    // 同一个方法实例同时承担"opa==255 走不带 _o 的函数"和"opa<255 走 _o 函数"
    // 两条路径，因此调用方必须把 opacity 一起传进来（默认 255）。
    enum class DstBlendOp {
        Screen, // ScreenBlend
        MulBlend, // MulBlend（软件侧 alpha 位一并清零）
        MulBlendHda, // MulBlend_HDA（保目标 alpha）
        SubBlend, // SubBlend（线性减淡，保目标 alpha）
        ColorDodgeBlend, // ColorDodgeBlend
        PsAlpha, // PsAlphaBlend
        PsAdd, // PsAddBlend
        PsSub, // PsSubBlend
        PsMul, // PsMulBlend
        PsScreen, // PsScreenBlend
        PsLighten, // PsLightenBlend
        PsDarken, // PsDarkenBlend
        PsDiff, // PsDiffBlend
        PsSoftLight, // PsSoftLightBlend
        PsColorDodge, // PsColorDodgeBlend
        PsColorBurn, // PsColorBurnBlend
        PsOverlay, // PsOverlayBlend
        PsHardLight, // PsHardLightBlend
        PsColorDodge5, // PsColorDodge5Blend
        PsDiff5, // PsDiff5Blend
        PsExclusion, // PsExclusionBlend
        CopyOpaque, // CopyOpaqueImage（RGB 来自源，alpha 置 255）
        CopyMask, // CopyMask（只取源的 alpha）
        // 目标 alpha 修正类：sopa = 255*bt/(at+bt-at*bt)，并改写目标 alpha，
        // 固定管线表达不了，全部在着色器里算完直接覆写。
        ConstAlphaBlendD, // ConstAlphaBlend_d
        ConstAlphaBlendA, // ConstAlphaBlend_a（预乘 alpha 空间）
        ConstAlphaBlendSd, // ConstAlphaBlend_SD（src→dst 插值，丢 alpha）
        ConstAlphaBlendSdA, // ConstAlphaBlend_SD_a（四通道插值）
        ConstAlphaBlendSdD, // ConstAlphaBlend_SD_d（sopa 表 + alpha 插值）
        AlphaBlendSd, // AlphaBlend_SD（dst→src 插值，丢 alpha）
        AlphaBlendA, // AlphaBlend_a / PerspectiveAlphaBlend_a
        AdditiveAlphaBlendA, // AdditiveAlphaBlend_a
        // 纯色目标 alpha 修正（不采样源纹理，颜色由调用方传入）。
        ConstColorAlphaBlend, // ConstColorAlphaBlend
        ConstColorAlphaBlendD, // ConstColorAlphaBlend_d
        ConstColorAlphaBlendA, // ConstColorAlphaBlend_a（预乘空间）
        // 普通 alpha 混合的透明度变体：opa<255 才走这里（opa==255 仍用
        // CopyRect 的固定管线，保留局部矩形加速）。
        AlphaBlend, // AlphaBlend（软件 hda_translucent_op<alpha_blend_func>）
        AdditiveAlphaBlend, // AdditiveAlphaBlend（premulalpha_blend_HDA_o）
        AlphaBlendD, // AlphaBlend_d（sopa 表 + 更新目标 alpha，单趟）
        // 下面三个只在 opacity < 255 时使用：软件侧会换成 *_blend_func(d,s,a)
        // （先把结果按 opa 从目标插值过去），固定管线的 ADD/MIN/MAX 表达不了。
        AddBlendOpa,
        DarkenBlendOpa,
        LightenBlendOpa,
        // bmCopy 带不透明度（opa<255）时软件选 const_alpha_blend_functor：
        // 逐通道（含 alpha）从目标向源插值 d + ((s-d)*opa>>8)。
        ConstAlphaBlend
    };

    // 双采样混合的绘制区域：目标矩形 (x,y,w,h)（w/h 为 0 表示整张）与源矩形
    // 原点 (srcX,srcY)。源与目标可以不同尺寸，尺寸比由着色器按 textureSize 算。
    struct BlendRegion {
        int x = 0;
        int y = 0;
        int w = 0;
        int h = 0;
        int srcX = 0;
        int srcY = 0;
        // 源矩形尺寸（正数）与翻转标志：缩放时着色器按目标矩形尺寸换算采样
        // 位置，翻转按该轴的起点反向步进。
        int srcW = 0;
        int srcH = 0;
        bool flipX = false;
        bool flipY = false;
    };

    // 把引擎的（可能倒置的）源矩形与目标矩形规整成 BlendRegion。
    //
    // tTVPRect 的 right/bottom 是开区间；倒置（right<left / bottom<top）表示
    // 翻转。翻转总是精确的，由调用方按 allowFlip 决定是否接管；缩放只有在
    // allowScale（最近邻插值）时接管，其它插值仍回退软件。
    bool MakeBlendRegion(const tTVPRect &rctar, const tTVPRect &rcsrc,
                         BlendRegion &region, bool allowScale = false,
                         bool allowFlip = false);

    // 权重重采样模式，对应引擎 StretchType 的 2（Linear）与 3（Cubic）。
    // 系数与软件 TVPImageOps::Resize 同一份生成代码，所以缩放结果与软件同值。
    // G4：任意四边形/透视绘制（gpu_warp.vert/frag）。四边形的形状由单应映射
    // 带进来：四个顶点是目标上**裁剪矩形**的四角，每个顶点带源像素索引空间的
    // 齐次坐标；片元里 齐次.xy / 齐次.z 完成透视除法并手动复刻软件
    // WarpPerspective 的 1/32 量化双线性采样。
    //
    // 覆盖范围与软件一致（整块 clip 矩形，四边形外按同一映射外推、越界采样
    // 得 0）：只光栅化四边形本身会让其余区域留着目标原有内容，旋转图层会
    // 出现残影。
    struct WarpCorner {
        float x, y; // 目标窗口坐标（像素角点）
        // 源像素索引坐标（texel 中心在整数）的齐次值：(u*d, v*d, d)。
        float u, v, d;
    };
    // 采样方式（对应软件 Interpolation：Area 在 dispatchWarp 里退化成双线性）
    enum class WarpFilter { Nearest = 0, Linear = 1 };
    // 目标写入方式：Copy 写 RGBA、CopyRgb 只写 RGB（保留目标 alpha，对应
    // CopyColor），这两个是纯写入；PremulAlphaA 是 PerspectiveAlphaBlend_a /
    // AlphaBlend_a 的预乘 alpha 合成，着色器读目标快照后按软件的整数公式
    // （TVPMulColor 截断 + da' 修正 + 饱和加算）算完直接覆写四个通道，
    // 所以与软件逐字节相等，不走固定管线混合。
    // 非预乘的 AlphaBlend（软件 hda_translucent_op）仍在管理器侧整条回退。
    enum class WarpBlend {
        Copy = 0,
        CopyRgb = 1,
        PremulAlphaA = 2,
    };

    // 重采样的系数来源。Linear / Cubic 对应 TVPImageOps::MakeAxisFilter（与
    // Resize(Linear)/Resize(Cubic) 同一份生成代码）；AreaUpscale 对应软件
    // Resize(Area) 在"有方向放大"时退化的 ResizeFiltered Linear 分支
    // （FilterAxis，整数倍放大时权重退化成 (2048,0)，也就是看起来像最近邻）。
    enum class ResampleMode { Linear, Cubic, AreaUpscale };


    // 8bit 覆盖率（Gray）源纹理的合成算子，对应引擎的 ApplyColorMap 族与
    // RemoveOpacity（文字路径 LayerBitmapImpl::InternalBlendText）。
    enum class ColorMapOp {
        ApplyColorMap, // ApplyColorMap（HDA：保目标 alpha）
        ApplyColorMapD, // ApplyColorMap_d（用目标 alpha 查 sopa 表并改写
                        // alpha）
        ApplyColorMapA, // ApplyColorMap_a（加算 alpha 空间）
        RemoveOpacity // RemoveOpacity（按覆盖率削减目标 alpha）
    };

    // 单纹理"读目标 + 整数运算"算子（sdl3/shaders/gpu_filter.frag），
    // 对应 RenderManager.cpp 注册的同名方法。逐位复刻 tvpgl.cpp 的整数写法；
    // 定点表（TVPDivTable / TVPRecipTable256_16 / gamma 表）原样上传。
    enum class FilterOp {
        DoGrayScale, // DoGrayScale
        AdjustGamma, // AdjustGamma（tTVPGLGammaAdjustTempData 原表）
        AdjustGammaA, // AdjustGamma_a
        AlphaToAdditiveAlpha, // AlphaToAdditiveAlpha
        AdditiveAlphaToAlpha, // AdditiveAlphaToAlpha（TVPDivTable）
        RemoveConstOpacity // RemoveConstOpacity（只改目标 alpha）
    };

    class Device;

    // GPU 纹理：CPU 镜像是权威数据，GPU 纹理按需上传。
    //
    // 这样脚本与插件（Layer.getPixel、motionplayer 等）继续读写扫描线，
    // 同步只发生在「CPU 改过」或「需要上 GPU 绘制」时。
    class Texture final : public iTVPTexture2D {
    public:
        // format 目前支持 RGBA（4 字节/像素）与 Gray（1
        // 字节/像素，文字覆盖率）。
        Texture(Device &device, int width, int height, const void *pixels,
                int pitch, bool opaque,
                TVPTextureFormat::e format = TVPTextureFormat::RGBA);
        ~Texture() override;

        [[nodiscard]] TVPTextureFormat::e GetFormat() const override {
            return Format;
        }
        const void *GetScanLineForRead(tjs_uint l) override;
        void *GetScanLineForWrite(tjs_uint l) override;
        [[nodiscard]] tjs_int GetPitch() const override {
            return Width * BytesPerPixel();
        }
        void Update(const void *pixel, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override;
        uint32_t GetPoint(int x, int y) override;
        void SetPoint(int x, int y, uint32_t clr) override;
        bool IsStatic() override { return false; }
        bool IsOpaque() override { return Opaque; }
        krkr::render::TextureFrame GetPresentationFrame() override;

        // 把 CPU 镜像同步到 GPU；已同步时直接返回。失败返回 false。
        bool Upload();
        // 只创建 GPU 纹理、不上传内容；内容由 GPU 侧操作填充。
        bool EnsureAllocated();
        // 把 GPU 内容读回 CPU 镜像，使 GetScanLineForRead 拿到最新像素。
        bool Download();

        // 只把 rc 这块矩形写进 CPU 镜像，**不改 GpuValid**（供增量路径用）。
        // 与 Update() 的区别：Update() 认为"CPU 改了所有使用方"，会把 GPU 副本
        // 标脏；这里只想顺带更新镜像，GPU 副本由调用方紧接着按矩形增量上传。
        void UpdateMirror(const void *pixel, TVPTextureFormat::e format,
                          int pitch, const tTVPRect &rc);
        // 只把 rc 这块矩形从镜像上传到 GPU 副本（不做整张上传）。
        //
        // 给 HybridTexture::Update 的增量路径用：字形图集往页里插一个字块时，
        // 整页重传是净损失（1024x1024 R8 = 1MB/次），这里只传那几十个字节的
        // 行。镜像必须**已经**被 UpdateMirror 更新过（否则传上去的是旧内容）。
        // 要求 GPU 副本已存在且内容有效（否则返回 false，调用方退回整张上传）。
        bool UploadRect(const tTVPRect &rc);
        // GPU 内容已被绘制修改：CPU 镜像失效，下次读取前必须 Download。
        void MarkGpuModified() {
            GpuValid = true;
            CpuValid = false;
        }
        void *GpuHandle() const { return GpuTexture; }
        // 真正发生过的整张上传次数（单测用来断言"回读不再触发上传"）。
        [[nodiscard]] int UploadCount() const { return Uploads; }

    private:
        [[nodiscard]] int BytesPerPixel() const {
            return Format == TVPTextureFormat::Gray ? 1 : 4;
        }
        [[nodiscard]] SDL_GPUTextureFormat GpuFormat() const {
            return Format == TVPTextureFormat::Gray
                ? SDL_GPU_TEXTUREFORMAT_R8_UNORM
                : SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
        }
        void MarkCpuModified() {
            GpuValid = false;
            CpuValid = true;
        }

        Device *Owner;
        std::vector<uint8_t> Pixels;
        bool Opaque;
        TVPTextureFormat::e Format;
        void *GpuTexture = nullptr;
        void *UploadBuffer = nullptr;
        bool GpuValid = false;
        bool CpuValid = true;
        int Uploads = 0;
        // UploadBuffer 当前容量（字节）：UploadRect 按需增长，避免每次新分配。
        Uint32 uploadBufferBytes = 0;
    };

    // 双驻留纹理：软件纹理保持权威，GPU 副本按需生成。
    //
    // 引擎和插件始终通过 iTVPTexture2D 的 CPU 接口访问像素，所以软件副本
    // 不能丢；GPU 副本只在参与 GPU 绘制时才上传，绘制结果通过
    // SyncToSoftware() 回写。
    class HybridTexture final : public iTVPTexture2D {
    public:
        HybridTexture(Device &device, iTVPTexture2D *software);
        ~HybridTexture() override;

        [[nodiscard]] TVPTextureFormat::e GetFormat() const override {
            return Software->GetFormat();
        }
        const void *GetScanLineForRead(tjs_uint l) override {
            EnsureCpu();
            return Software->GetScanLineForRead(l);
        }
        void *GetScanLineForWrite(tjs_uint l) override {
            EnsureCpu();
            MarkCpuModified();
            return Software->GetScanLineForWrite(l);
        }
        [[nodiscard]] tjs_int GetPitch() const override {
            return Software->GetPitch();
        }
        void Update(const void *pixel, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override;
        // 插件绕过渲染管理器直接写扫描线之后调用：把权威标记回 CPU（GPU 副本
        // 作废，下次使用整层重传）。缓存失效（窗口合成、图集等）由调用方负责。
        void NotifyCpuDirectWrite() { MarkCpuModified(); }
        uint32_t GetPoint(int x, int y) override {
            EnsureCpu();
            return Software->GetPoint(x, y);
        }
        void SetPoint(int x, int y, uint32_t clr) override {
            EnsureCpu();
            MarkCpuModified();
            Software->SetPoint(x, y, clr);
        }
        bool IsStatic() override { return Software->IsStatic(); }
        bool IsOpaque() override { return Software->IsOpaque(); }
        krkr::render::TextureFrame GetPresentationFrame() override;
        // 需要 CPU 像素的消费者（无头宿主、截图）用它拿软件帧。
        krkr::render::TextureFrame GetSoftwarePresentationFrame() override {
            EnsureCpu();
            return Software->GetPresentationFrame();
        }
        bool GpuPresentationHandle(void *&texture) const;
        bool GetScale(float &x, float &y) override {
            return Software->GetScale(x, y);
        }
        [[nodiscard]] tjs_uint GetInternalWidth() const override {
            return Software->GetInternalWidth();
        }
        [[nodiscard]] tjs_uint GetInternalHeight() const override {
            return Software->GetInternalHeight();
        }

        // 从软件副本上传到 GPU。支持 RGBA 与 Gray（R8）；其他格式返回 false，
        // 调用方应当退回软件路径。
        bool EnsureGpu();
        // 只分配 GPU 纹理（不上传镜像），用于 GPU 侧拷贝的目标。
        bool EnsureGpuAllocated();
        // 把 GPU 内容回写到软件副本，之后 CPU 侧读到的是绘制结果。
        // 只把 CpuValid 置真，不动 GpuValid：回读一次不会再触发下一次整层上传。
        bool SyncToSoftware();
        // GPU 内容已被绘制修改，软件副本失效。
        void MarkGpuModified() {
            GpuValid = true;
            CpuValid = false;
            if(gpuAuthority)
                DropCpuPixels();
        }
        // GPU 权威托管：GPU 副本最新期间允许释放 CPU 镜像，需要 CPU 像素时
        // 再整幅物化（下载）。默认关闭，由合成器按 GPU 合成开关打开。
        void SetGpuAuthority(bool enable) { gpuAuthority = enable; }
        bool DropCpuPixels() override;
        bool AllocCpuPixels() override;
        [[nodiscard]] Texture *Gpu() const { return GpuTexture.get(); }

    private:
        // GPU 绘制后不立即回读：第一次真正访问 CPU 像素时才下载整张纹理。
        void EnsureCpu();
        void MarkCpuModified() {
            CpuValid = true;
            GpuValid = false;
        }

        Device *Owner;
        iTVPTexture2D *Software;
        std::unique_ptr<Texture> GpuTexture;
        // 两个独立状态：GpuValid = GPU 副本是最新的（不需要上传）；
        // CpuValid = 软件副本是最新的（不需要回读）。
        bool GpuValid = false;
        bool CpuValid = true;
        bool gpuAuthority = false;
        // 软件镜像已按权威策略释放：下次 CPU 访问要重新分配并整幅下载。
        bool cpuMissing = false;
    };

    // 呈现目标。swapchain 的纹理格式随平台而异（Metal 上 SDR 是 B8G8R8A8），
    // 图形管线必须按目标的真实格式创建，否则 Metal 拒绝把绘制提交到该目标。
    struct PresentTarget {
        void *texture = nullptr; // SDL_GPUTexture*，可以是 swapchain 纹理
        unsigned format = 0; // SDL_GPUTextureFormat
    };

    // 目标上的一块矩形（像素，左上原点）。dst 是缩放后的绘制区域，clip 是
    // 允许绘制到的范围（引擎图层在窗口里的区域）。
    struct PresentRect {
        int x = 0, y = 0, w = 0, h = 0;
    };

    // 采样方式。引擎画面用最近邻（与 SDL_Renderer 路径显式设置的 NEAREST
    // 一致），视频叠加层用线性（SDL 纹理默认的缩放方式）。
    enum class PresentFilter { Nearest, Linear };

    class Device {
    public:
        Device() = default;
        ~Device();
        Device(const Device &) = delete;
        Device &operator=(const Device &) = delete;

        // 创建成功后 DriverName() 返回 "metal" / "vulkan" / "direct3d12"。
        bool Create();
        void Reset();

        [[nodiscard]] bool Valid() const { return device != nullptr; }
        [[nodiscard]] const char *DriverName() const;
        [[nodiscard]] std::string LastError() const { return lastError; }

        // 离屏渲染自检：画一张纯色三角形并读回，覆盖设备、着色器、管线、
        // 渲染通道与读回链路。rgba 按 RGBA8 顺序、行紧密排列。
        bool SelfTest(unsigned width, unsigned height,
                      std::vector<uint8_t> &rgba);

        // 把纹理整张画到同尺寸离屏目标并读回，覆盖上传、采样与读回。
        bool RenderTexture(Texture &texture, std::vector<uint8_t> &rgba);

        // 把 src 以普通 alpha 混合叠到 dst 上。用于需要混合的合成操作。
        bool Blit(Texture &dst, Texture &src);

        // 覆写式拷贝：不做混合，src 的 RGBA 直接替换 dst 的同位置像素。
        // 对应引擎里 bmCopy 的 Copy 方法（软件实现是裸 memcpy）。
        bool CopyPixels(Texture &dst, Texture &src);

        // 只覆写 RGB、保留目标 alpha。对应 bmCopy 的 CopyColor 方法
        // （软件实现是 dest = (dest & 0xFF000000) | (src & 0x00FFFFFF)）。
        bool CopyRgb(Texture &dst, Texture &src);

        // 部分矩形拷贝：把 src 的 (sx,sy,sw,sh) 1:1 画到 dst 的
        // (dx,dy,dw,dh)。不做缩放，尺寸必须相等。writeAlpha 为 false 时只写
        // RGB、保留目标 alpha（对应 CopyColor）。
        // flipX/flipY 表示源矩形在对应轴上反向（引擎用倒置的 rect 表达
        // 左右/上下翻转）。
        // blend 为 true 时按源 alpha 做普通混合（对应 TVPAlphaBlend）；
        // 此时 writeAlpha 通常为 false，因为软件实现不改目标 alpha。
        // 同时采样源与目标的混合：先把 dst 拷到临时纹理，再在着色器里
        // 逐像素按软件实现（blend_functor_c.h）的整数公式组合结果写回 dst。
        // opacity 是渲染方法的 "opacity" 参数，软件侧 opa==255 时走不带 _o
        // 的函数，否则走 _o；这里用同一分支规则，因此必须原样传入。
        // over 非空时用它代替目标快照充当"目标操作数"（软件侧 SD 系列拿两个
        // 纹理：textures[0]=src1、textures[1]=dst，输出只由这两个决定，与目标
        // 纹理原有内容无关）。over 必须与 dst 同尺寸。
        //
        // G7b 前置的两个可选参数（只在混合前生效，不改变任何混合算子本身）：
        //   sourceColor 非 0 时把采样到的源像素按它缩放：RGB×color.rgb、
        //     alpha×color.a，逐通道 >>8（与 tvpgl.h 的 mul_color 同口径）。
        //     0 表示"不缩放"——不进入乘法分支，绝不用 0xFFFFFFFF 之类的
        //     identity 近似，避免多一次乘法引入舍入差。
        //   alphaThreshold >= 0 时，缩放后的源 alpha ≤ 该阈值的像素整像素丢弃
        //     （目标保持原值），对应插件 *_AlphaTest 变体的语义。
        bool BlendWithDst(Texture &dst, Texture &src, DstBlendOp op,
                          int opacity = 255, uint32_t color = 0,
                          Texture *over = nullptr,
                          const BlendRegion &region = BlendRegion(),
                          uint32_t sourceColor = 0, int alphaThreshold = -1);

        // 纯色目标 alpha 修正：只在 dst 的 (x,y,w,h) 矩形内做双采样运算，
        // 不采样源纹理（ConstColorAlphaBlend 系列）。
        bool FillWithDstBlend(Texture &dst, int x, int y, int w, int h,
                              DstBlendOp op, uint32_t color, int opacity);

        // AlphaBlend_d：按目标 alpha 修正混合强度，并写回新的目标 alpha。
        // 软件侧是单趟（sopa 表 + alpha 表），opacity 先按 (srcA*opa)>>8 乘进
        // 源 alpha；这里同样一趟整数运算写完。
        bool BlendAlphaD(Texture &dst, Texture &src, int opacity = 255,
                         const BlendRegion &region = BlendRegion());

        // 把源纹理缩放到目标纹理的一个矩形并提交。自行提交并等待完成，
        // pipeline/sampler 不能在命令缓冲执行前释放。targetTexture 是
        // SDL_GPUTexture*（可以是 swapchain 纹理）。
        bool PresentScaled(Texture &src, void *targetTexture, int dstX,
                           int dstY, int dstW, int dstH);

        // 宿主呈现用：把已上传的裸纹理句柄画进目标，使用按目标格式缓存的
        // pipeline 与 sampler，因此可以在调用方的命令缓冲里直接使用（swapchain
        // 必须先 acquire 再提交）。dst 为目标矩形，clip 为允许绘制到的范围；
        // blend 为真时按源 alpha 混合（虚拟光标这类带透明边缘的叠加层）。
        // 资源随 Device 存活，Reset() 等 GPU 空闲后才释放。
        bool PresentInto(void *commandBuffer, void *sourceTexture,
                         const PresentTarget &target, const PresentRect &dst,
                         const PresentRect &clip,
                         PresentFilter filter = PresentFilter::Nearest,
                         bool blend = false);

        // 等价于 PresentInto(..., RGBA8, dst = clip, 不混合)：离屏 RGBA8 目标
        // （截帧）的快捷入口。
        bool PresentHandleInto(void *commandBuffer, void *sourceTexture,
                               void *targetTexture, int dstX, int dstY,
                               int dstW, int dstH);

        // 用 8bit 覆盖率纹理（mask）在 dst 的矩形内做文字合成。color 是
        // ApplyColorMap 族的颜色（0xAARRGGBB），opacity 是方法参数。
        // 两张 256x256 定点表由 Device 常驻上传成 R8 纹理，着色器只查表不重算。
        bool ColorMap(Texture &dst, Texture &mask, ColorMapOp op,
                      uint32_t color, int opacity, const BlendRegion &region);

        // 通用转场（UnivTransBlend 的 lerp 路径）在 GPU 上复刻
        // TVPUnivTransBlend_c：src1/src2 只读、规则掩码是 8bit，目标是纯写
        // （不需要目标快照）。四个矩形同尺寸，各自的左上角单独给出。
        // blendTable 是软件方法类里那张 BlendTable 的 256 个 8 位值：由软件
        // 同一个 TVPInitUnivTransBlendTable 生成，这里原样上传成 R8 256x1，
        // 不在着色器里重算（软件只在写 phase 时重算，写 vague 不重算）。
        // variant：0 = UnivTransBlend（_c，alpha 位按掩码丢弃）、1 = _d（sopa
        // 表求强度 + alpha 位插值）、2 = _a（TVPBlendARGB 四通道 lerp）。
        // switchPath 为真时走 vague < 512 的阈值分支：rule >= src1lv 直接取
        // src1、rule < src2lv 直接取 src2，过渡带里才查表。
        bool UnivTransBlend(Texture &dst, Texture &src1, Texture &src2,
                            Texture &rule, const tjs_uint8 *blendTable,
                            int variant, bool switchPath, int src1lv,
                            int src2lv, int dx, int dy, int s1x, int s1y,
                            int s2x, int s2y, int rx, int ry, int w, int h);

        // sampleX/Y/W/H 是源采样空间的整数边界：软件会把源裁到四边形外接矩形
        // （OperateTriangles 的 isSrcRect 分支）或直接用整张纹理
        // （OperatePerspective），裁掉的部分采样为 0。
        // blend == PremulAlphaA 时目标会对 clip 矩形拍一份快照（着色器不能边
        // 采样边写同一张纹理），opacity 是渲染方法的 opacity 参数（软件先在
        // 源 alpha 上按 (sa*opa)>>8 缩放再预乘）。
        bool WarpQuad(Texture &dst, Texture &src, WarpFilter filter,
                      WarpBlend blend, int clipX, int clipY, int clipW,
                      int clipH, const WarpCorner corners[4], int sampleX,
                      int sampleY, int sampleW, int sampleH, int opacity = 255);

        // 两张 256x256 定点表按需常驻上传（R8）。混合与文字两条路径都要采样，
        // 失败返回 false（调用方回退软件，不能静默用错表）。
        bool EnsureLookupTables();

        // 单纹理整数算子（gpu_filter.frag）：读取 dst 的矩形快照，按 op 逐像素
        // 运算后写回 dst 的 (x,y,w,h)。gammaTables 是 tTVPGLGammaAdjustTempData
        // 的 3x256 字节（B、G、R 顺序），按原表上传（AdjustGamma* 用，其他算子
        // 可传 nullptr）。strength 是 RemoveConstOpacity 的 255-opacity。
        // 不做缩放、不做翻转；失败返回 false，调用方回退软件。
        bool Filter(Texture &dst, FilterOp op, int x, int y, int w, int h,
                    const uint8_t *gammaTables = nullptr, int strength = 0);

        // BoxBlur / BoxBlurAlpha：可分离两趟。把 src 的 (sx,sy,sw,sh) 按核
        // kw x kh（面积 > 1）盒式模糊后写到 dst 的 (dx,dy,sw,sh)。边界按软件
        // ImageOps::BoxBlur 的 reflect 规则取像素；除法规则（area<=256 定点、
        // 否则四舍六入五取偶）与软件逐位一致。失败返回 false。
        bool BoxBlur(Texture &dst, Texture &src, int sx, int sy, int sw, int sh,
                     int dx, int dy, int kw, int kh);

        // Filter/BoxBlur 用到的常驻表（按需上传；失败返回 nullptr）。
        const Texture *DivTable();
        const Texture *RecipTable();

        // 供混合路径内部使用的快照暂存纹理：按尺寸只增不减地复用，避免每次
        // 双采样绘制都新建一张（整层时约 3.7MB）。池跟着 Device 走，设备销毁时
        // 由 SDL_DestroyGPUDevice 一并回收（Texture 析构看到 Handle()
        // 为空即跳过）。
        Texture *SnapshotScratch(int w, int h);
        // 快照池是否还持有纹理。Reset() 之后必须为 false——旧的设备纹理不能
        // 留到下一次 Create()，否则会拿悬垂句柄去拷贝（见 R2）。
        bool HasSnapshotScratch() const { return snapshotScratch != nullptr; }

        // 常驻查表纹理（256x256 R8，来自 tvpgl.cpp 的 TVPOpacityOnOpacityTable
        // / TVPNegativeMulTable）。单测要逐值比对，所以给只读访问。
        const Texture *OpacityOnOpacityTable();
        const Texture *NegativeMulTable();
        // 两张常驻查表纹理**被创建**的累计次数（每张各一次，正常为 2；Reset 后
        // 从 0
        // 重新计）。单测用它断言"只建一次"：反复取表、跑查表算子都不会再建。
        int LookupTableAllocCount() const { return lookupTableAllocs; }

        // ---- G7b：模板（D24S8）与当前渲染目标 ----
        //
        // BeginStencil 分配/复用一块与 (width,height) 同尺寸的 D24S8 模板附件并
        // 清 0（一次 depth-only 的 render
        // pass：load_op=CLEAR、clear_stencil=0）； 返回 false
        // 表示这台设备拿不到模板附件，调用方必须放弃带模板的 GPU
        // 路径——绝不能画出未被遮罩的像素。
        bool BeginStencil(int width, int height);
        void EndStencil();
        // compare 与 SDL_GPUCompareOp 数值对齐（0=禁用、1=ALWAYS、8=LEQUAL）；
        // ref / writeMask 是 8 位（与插件的 glStencilFunc/glStencilMask
        // 同口径）。 模板动作固定映射 GL 的 (KEEP, REPLACE,
        // REPLACE)：测试失败保持，通过或 深度失败都写入
        // ref——与迁移设计稿的"通过/深度失败写 ref"一致。
        void SetStencilState(int compare, int ref, int writeMask);
        // 模板附件是否处于"已 Begin 未 End"状态（绘制通道据此决定是否绑定）。
        bool StencilActive() const { return stencilActive; }
        // 当前参考值：绘制前用 SDL_SetGPUStencilReference 单独设置，不进管线
        // 缓存键（迁移设计稿的决策）。
        int CurrentStencilRef() const { return stencilRef; }
        // 模板附件被创建（分配）的次数；按尺寸复用时应远小于 BeginStencil
        // 次数。
        int StencilAttachmentAllocCount() const { return stencilAllocs; }
        // 本设备上"深度/模板附件是否真的生效"的一次性自检结果。
        //
        // 为什么要自检：SDL 3.4.x + Vulkan 实测存在"管线里 enable_stencil_test
        // / depthTest 全对、渲染通道也绑了 D24S8，但 compare=NEVER 与
        // depthCompare=NEVER 都照样画"的惰性行为（见 glyph-atlas note
        // 的实测）。 这种情况下把 HasStencil() 报成 true
        // 会让插件走模板路径画出**未被遮罩** 的像素，比没有模板更糟。自检做一次
        // 2x2 的探针绘制并缓存结果。
        bool StencilCapable();
        // 当前模板附件（SDL_GPUTexture*），未激活返回 nullptr。
        void *StencilTarget() const {
            return stencilActive ? stencilTexture : nullptr;
        }
        // 把当前模板状态写进管线（没有模板时不改 pipe）。返回"这一笔要不要绑定
        // 模板附件"。
        bool ApplyStencilState(SDL_GPUGraphicsPipelineCreateInfo &pipe) const;
        // 绘制通道的前置校验：模板激活时目标必须不超过附件尺寸，否则 Vulkan
        // 会直接报错。不符返回 false 并置 lastError（调用方回退软件并记账）。
        bool StencilFits(const Texture &dst);

        // 用指定 RGBA8 颜色填充目标矩形。
        //   writeAlpha=false 保留目标 alpha（FillColor）
        //   blendAlpha>0 时按该 alpha 与目标混合（ConstAlphaBlend），此时
        //   颜色通道取自 rgba，alpha 取自 blendAlpha。
        bool FillRect(Texture &dst, int x, int y, int w, int h, uint32_t rgba,
                      bool writeAlpha = true, int blendAlpha = 0);

        // 只把矩形内的目标 alpha 写成 alpha、RGB 保持不变。对应 bmCopy 里的
        // FillMask（软件实现是 dest = (dest & 0x00ffffff) | (value << 24)）。
        bool FillAlphaRect(Texture &dst, int x, int y, int w, int h, int alpha);

        bool CopyRect(Texture &dst, Texture &src, int sx, int sy, int sw,
                      int sh, int dx, int dy, int dw, int dh, bool writeAlpha,
                      bool flipX, bool flipY,
                      BlendMode blend = BlendMode::None);

        // 权重重采样：把 src 的 (sx,sy,sw,sh) 按软件 TVPImageOps::Resize 的
        // Linear/Cubic 算法重采样到 dst 的 (0,0,dw,dh)。权重表由 CPU 侧用同一
        // 份系数生成代码算出（Q11 定点）后上传，着色器只做加权求和，所以结果
        // 与软件逐通道 ≤1（多数像素 0 差）。只写 GPU 纹理、不读回 CPU；dst 必须
        // 是已分配的 RGBA 纹理且不小于 dw×dh。失败返回
        // false（调用方回退软件）。
        bool ResampleWeighted(Texture &dst, Texture &src, int sx, int sy,
                              int sw, int sh, int dw, int dh,
                              ResampleMode mode);

        // Area（StretchType=1 / stFastLinear）缩放：把 src 的 (sx,sy,sw,sh)
        // 按软件 TVPImageOps::Resize(Interpolation::Area) 的 resizeArea 缩小到
        // dst 的 (0,0,dw,dh)。两个方向都必须缩小（sw>=dw && sh>=dh）——软件
        // 只要有一个方向放大就退化成 Linear 的 FilterAxis，那条路走
        // ResampleWeighted(Linear)。权重与源下标在 CPU 侧用软件同一套算式
        // 生成后上传成 RGBA32F 抽头表，着色器只做加权求和与软件同款取整。
        // 失败返回 false（调用方回退软件）。
        bool ResampleArea(Texture &dst, Texture &src, int sx, int sy, int sw,
                          int sh, int dw, int dh);

        // 重采样结果用的暂存纹理（按尺寸只增不减复用）。与快照池分开：同一趟
        // 绘制里混合算子还要用快照池，共用一个纹理会把重采样结果覆盖掉。
        Texture *ResampleScratch(int w, int h);
        // Reset() 之后必须为 false，理由与 HasSnapshotScratch 相同。
        bool HasResampleScratch() const { return resampleScratch != nullptr; }
        // Area 缩放的水平趟中间结果（RGBA32F，dw x sh：垂直趟要按源行号取，
        // 所以行数按源矩形高而不是目标高分配）是否还持有纹理；Reset() 之后
        // 必须为 false，理由与 HasSnapshotScratch 相同。
        bool HasAreaScratch() const { return areaScratch != nullptr; }

        void *Handle() const { return device; }

    private:
        // 按 (目标格式, 是否混合) 缓存呈现管线；sampler 共用。
        struct PresentPipeline {
            unsigned format;
            bool blend;
            void *pipeline;
        };

        bool EnsurePresentResources(unsigned format, bool blend);

        void *device = nullptr;
        void *presentSampler = nullptr; // 最近邻
        void *presentLinearSampler = nullptr;
        std::vector<PresentPipeline> presentPipelines;
        // 常驻查表纹理：TVPOpacityOnOpacityTable / TVPNegativeMulTable。
        std::unique_ptr<Texture> opacityOnOpacityTable;
        std::unique_ptr<Texture> negativeMulTable;
        // 两张表被创建（分配）的累计次数，见 LookupTableAllocCount()。
        int lookupTableAllocs = 0;
        // 模板附件（D24S8）：按需要"只增不减"地复用，Reset 时释放。
        void *stencilTexture = nullptr;
        int stencilWidth = 0;
        int stencilHeight = 0;
        int stencilAllocs = 0;
        bool stencilActive = false;
        // 一次性自检：stencilProbed / stencilCapable（见 StencilCapable()）。
        bool stencilProbed = false;
        bool stencilCapable = false;
        // 当前模板状态（SetStencilState 写入，绘制时映射进管线）。
        int stencilCompare = 0; // 0 = 禁用
        int stencilRef = 0;
        int stencilWriteMask = 0;
        // 混合路径的目标快照暂存纹理（复用，见 SnapshotScratch()）。
        std::unique_ptr<Texture> snapshotScratch;
        int snapshotScratchWidth = 0;
        int snapshotScratchHeight = 0;
        // 权重重采样暂存纹理与权重表（RGBA32F，见 ResampleWeighted）。
        std::unique_ptr<Texture> resampleScratch;
        int resampleScratchWidth = 0;
        int resampleScratchHeight = 0;
        // Area 缩放的水平趟中间结果：RGBA32F、只作渲染目标与采样源，没有
        // CPU 镜像，所以直接持有 SDL 句柄（与 BoxBlur 的 blurScratch
        // 同一做法）。
        void *AreaScratchHandle(int w, int h);
        void *areaScratch = nullptr; // SDL_GPUTexture*
        int areaScratchWidth = 0;
        int areaScratchHeight = 0;
        // Filter/BoxBlur 的常驻表：TVPDivTable（R8 256x256）、
        // TVPRecipTable256_16（R8 256x2，高/低字节各一行）、BoxBlur 水平趟的
        // RGBA32F 暂存纹理（按尺寸只增不减复用）。
        std::unique_ptr<Texture> divTable;
        std::unique_ptr<Texture> recipTable;
        // BoxBlur 水平趟的 RGBA32F 暂存纹理（SDL_GPUTexture*，按尺寸只增
        // 不减复用，Reset() 时释放）。
        void *blurScratch = nullptr;
        int blurScratchWidth = 0;
        int blurScratchHeight = 0;
        // G4 透视绘制的顶点缓冲与上传缓冲（每次一笔、6 个顶点 × 20 字节，
        // 固定大小，只建一次）。Reset() 释放。
        void *warpVertices = nullptr; // SDL_GPUBuffer*
        uint32_t warpVertexBytes = 0;
        void *warpUpload = nullptr; // SDL_GPUTransferBuffer*
        uint32_t warpUploadBytes = 0;
        // BoxBlur 的平局取向表（256x1 R8，按 area 缓存；见 BlurEvenBytes）。
        std::unique_ptr<Texture> evenTable;
        int evenTableArea = 0;
        // UnivTransBlend 的 BlendTable（R8 256x1）。表随 phase 变化，按内容
        // 缓存：只有 256 个字节真的变了才重建纹理。
        std::unique_ptr<Texture> univTransTable;
        tjs_uint8 univTransTableBytes[256] = {};
        bool univTransTableValid = false;
        void *resampleWeights = nullptr; // SDL_GPUTexture*
        int resampleWeightsWidth = 0;
        // Area 缩放的两张抽头表（RGBA32F，[抽头][目标列]：R=源下标、
        // G=权重）。X 表宽 dw、Y 表宽 dh，高 = 抽头数；尺寸变了就重建。
        void *areaWeightsX = nullptr;
        int areaWeightsXWidth = 0;
        int areaWeightsXHeight = 0;
        void *areaWeightsY = nullptr;
        int areaWeightsYWidth = 0;
        int areaWeightsYHeight = 0;
        std::string lastError;
    };

    // 进程内唯一的 SDL_GPUDevice。引擎合成（renderer=hardware）与窗口呈现必须
    // 共用它：SDL 不允许把 A 设备的纹理采样进 B 设备的命令缓冲，而这种跨设备
    // 采样在 macOS 上恰好是 renderer=hardware 的默认呈现路径。
    //
    // 所有权：Device 对象由本模块持有、生命周期覆盖整个进程（纹理与窗口可能
    // 持着 Device*，不能随静态析构提前失效）；SDL 句柄由 ResetSharedDevice()
    // 在所有窗口与纹理都释放之后显式销毁。调用方只借指针，不得自己 Reset。
    Device *AcquireSharedDevice();
    // 已创建过的共享 SDL_GPUDevice 个数（0 或 1），验收自证用。
    int SharedDeviceCreateCount();
    // 共享设备创建失败的原因（AcquireSharedDevice 返回 nullptr 时可用）。
    std::string SharedDeviceLastError();
    // 释放共享设备的 SDL 句柄：内部先等 GPU 空闲。
    void ResetSharedDevice();
} // namespace krkr::sdl::gpu
