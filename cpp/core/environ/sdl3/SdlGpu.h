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

#include "RenderManager.h"

namespace krkr::sdl::gpu {
    // 当前平台是否可能创建 SDL_GPU 设备（不创建，只判断着色器与驱动形态）。
    bool Supported();

    // 设备与驱动名；失败返回 nullptr。调用方负责 Release。
    // 能直接映射到固定管线混合的运算。Screen 等需要读目标像素的模式不在其中。
    enum class BlendMode { None, Alpha, Add, AddAlpha, Darken, Lighten };

    // 需要读取目标像素的混合，由双采样着色器实现。
    enum class DstBlendOp {
        Screen,
        Multiply,
        PsAdd,
        PsMul,
        PsScreen,
        PsLighten,
        PsDarken,
        PsDiff,
        PsSoftLight,
        PsColorDodge,
        PsColorBurn,
        AlphaD
    };

    class Device;

    // GPU 纹理：CPU 镜像是权威数据，GPU 纹理按需上传。
    //
    // 这样脚本与插件（Layer.getPixel、motionplayer 等）继续读写扫描线，
    // 同步只发生在「CPU 改过」或「需要上 GPU 绘制」时。
    class Texture final : public iTVPTexture2D {
    public:
        Texture(Device &device, int width, int height, const void *pixels,
                int pitch, bool opaque);
        ~Texture() override;

        [[nodiscard]] TVPTextureFormat::e GetFormat() const override {
            return TVPTextureFormat::RGBA;
        }
        const void *GetScanLineForRead(tjs_uint l) override;
        void *GetScanLineForWrite(tjs_uint l) override;
        [[nodiscard]] tjs_int GetPitch() const override { return Width * 4; }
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
        // GPU 内容已被绘制修改：CPU 镜像失效，下次读取前必须 Download。
        void MarkGpuModified() {
            GpuValid = true;
            CpuValid = false;
        }
        void *GpuHandle() const { return GpuTexture; }

    private:
        void MarkCpuModified() {
            GpuValid = false;
            CpuValid = true;
        }

        Device *Owner;
        std::vector<uint8_t> Pixels;
        bool Opaque;
        void *GpuTexture = nullptr;
        void *UploadBuffer = nullptr;
        bool GpuValid = false;
        bool CpuValid = true;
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
            GpuDirty = false;
            return Software->GetScanLineForWrite(l);
        }
        [[nodiscard]] tjs_int GetPitch() const override {
            return Software->GetPitch();
        }
        void Update(const void *pixel, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override {
            EnsureCpu();
            GpuDirty = false;
            Software->Update(pixel, format, pitch, rc);
        }
        uint32_t GetPoint(int x, int y) override {
            EnsureCpu();
            return Software->GetPoint(x, y);
        }
        void SetPoint(int x, int y, uint32_t clr) override {
            EnsureCpu();
            GpuDirty = false;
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

        // 从软件副本上传到 GPU。仅支持 RGBA；其他格式返回 false，调用方
        // 应当退回软件路径。
        bool EnsureGpu();
        // 只分配 GPU 纹理（不上传镜像），用于 GPU 侧拷贝的目标。
        bool EnsureGpuAllocated();
        // 把 GPU 内容回写到软件副本，之后 CPU 侧读到的是绘制结果。
        bool SyncToSoftware();
        // GPU 内容已被绘制修改，软件副本失效。
        void MarkGpuModified() { GpuDirty = true; }
        [[nodiscard]] Texture *Gpu() const { return GpuTexture.get(); }

    private:
        // GPU 绘制后不立即回读：第一次真正访问 CPU 像素时才下载整张纹理。
        void EnsureCpu();

        Device *Owner;
        iTVPTexture2D *Software;
        std::unique_ptr<Texture> GpuTexture;
        bool GpuDirty = false;
    };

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
        // 逐像素组合结果写回 dst。目标 alpha 保持不变（软件侧这几种模式
        // 也不改 alpha）。
        bool BlendWithDst(Texture &dst, Texture &src, DstBlendOp op);

        // AlphaBlend_d：按目标 alpha 修正混合强度，并写回新的目标 alpha。
        // RGB 与 alpha 的混合因子不同，因此内部做两趟绘制。
        bool BlendAlphaD(Texture &dst, Texture &src);

        // 把源纹理缩放到目标纹理的一个矩形并提交。自行提交并等待完成，
        // pipeline/sampler 不能在命令缓冲执行前释放。targetTexture 是
        // SDL_GPUTexture*（可以是 swapchain 纹理）。
        bool PresentScaled(Texture &src, void *targetTexture, int dstX,
                           int dstY, int dstW, int dstH);

        // 宿主呈现用：把已上传的裸纹理句柄画进目标，使用缓存的 pipeline 与
        // sampler，因此可以在调用方的命令缓冲里直接使用（swapchain 必须先
        // acquire 再提交）。资源在 Reset() 时释放。
        bool PresentHandleInto(void *commandBuffer, void *sourceTexture,
                               void *targetTexture, int dstX, int dstY,
                               int dstW, int dstH);

        // 用指定 RGBA8 颜色填充目标矩形。
        //   writeAlpha=false 保留目标 alpha（FillColor）
        //   blendAlpha>0 时按该 alpha 与目标混合（ConstAlphaBlend），此时
        //   颜色通道取自 rgba，alpha 取自 blendAlpha。
        bool FillRect(Texture &dst, int x, int y, int w, int h, uint32_t rgba,
                      bool writeAlpha = true, int blendAlpha = 0);

        bool CopyRect(Texture &dst, Texture &src, int sx, int sy, int sw,
                      int sh, int dx, int dy, int dw, int dh, bool writeAlpha,
                      bool flipX, bool flipY,
                      BlendMode blend = BlendMode::None);

        void *Handle() const { return device; }

    private:
        bool EnsurePresentResources();

        void *device = nullptr;
        void *presentPipeline = nullptr;
        void *presentSampler = nullptr;
        std::string lastError;
    };
} // namespace krkr::sdl::gpu
