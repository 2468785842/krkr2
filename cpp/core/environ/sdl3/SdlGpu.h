#pragma once

// SDL_GPU 设备的最小封装。这里只提供后端需要的底层能力，不涉及图层合成策略。
//
// 着色器通过 SDL_GPU 需要各平台的预编译字节码，且 vcpkg 的 sdl3-shadercross
// 依赖 directx-dxc，而后者只支持 Windows 与 Linux x64，macOS 无法安装。因此
// 当前只提供 Metal 后端可用的 MSL 源码；Windows/Linux/Android 需要离线用
// glslang + spirv-cross 生成 SPIR-V/DXIL 后再接入，见
// .agents/notes/proposed/architecture/2026-12-07-sdl-gpu-backend.md。

#include <cstdint>
#include <string>
#include <vector>

#include "RenderManager.h"

namespace krkr::sdl::gpu {
    // 当前平台是否可能创建 SDL_GPU 设备（不创建，只判断着色器与驱动形态）。
    bool Supported();

    // 设备与驱动名；失败返回 nullptr。调用方负责 Release。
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
        bool SelfTest(unsigned width, unsigned height, std::vector<uint8_t> &rgba);

        // 把纹理整张画到同尺寸离屏目标并读回，覆盖上传、采样与读回。
        bool RenderTexture(Texture &texture, std::vector<uint8_t> &rgba);

        // 把 src 以普通 alpha 混合叠到 dst 上（dst 作为渲染目标保留在 GPU，
        // 除非调用方随后读取它）。这是 OperateRect 的合成原语。
        bool Blit(Texture &dst, Texture &src);

        void *Handle() const { return device; }

    private:
        void *device = nullptr;
        std::string lastError;
    };
} // namespace krkr::sdl::gpu
