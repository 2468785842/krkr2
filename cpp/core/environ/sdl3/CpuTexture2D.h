#pragma once

// GPU 路径的 CPU 镜像纹理（t10）。
//
// 背景：`HybridTexture` 的"软件副本"以前是软件渲染管理器的
// `tTVPSoftwareTexture2D` 家族（它只是 CPU 位图容器，与渲染后端无关）。
// t5 之后软件管理器不再是可选后端，这个依赖也没有存在理由：GPU 路径自己
// 持有 CPU 镜像即可。
//
// 本类只做**位图容器**该做的事，不实现 iTVPRenderManager、不注册为后端、
// 不参与任何渲染路径选择：
//   * owned：自持 `tTVPBitmap`（写时复制/裁剪、`DropCpuPixels`/`AllocCpuPixels`
//     语义与旧实现一致）；
//   * static：外部像素引用（不拷贝、`IsStatic()==true`、不参与 Drop）。
//
// 语义刻意逐条对齐旧的 `tTVPSoftwareTexture2D_static` /
// `tTVPSoftwareTexture2D`： 扫描线、Update（含 RGB→32bpp
// 转换与行裁剪）、GetPoint/SetPoint、 GetPresentationFrame（宽度按 Pitch/4
// 报告，与旧实现一致）、IsOpaque 缓存。

#include <algorithm>
#include <cstdint>
#include <cstring>

#include "LayerBitmapIntf.h" // tTVPBBBltMethod（impl 头依赖）
#include "RenderManager.h"
#include "impl/LayerBitmapImpl.h" // tTVPBitmap（CPU 位图容器）
#include "tvpgl.h" // TVPConvert24BitTo32Bit

class tTVPBitmap;

namespace krkr::sdl::gpu {
    class CpuTexture2D final : public iTVPTexture2D {
    public:
        // 自持位图（空内容）。format 支持 RGBA / Gray / RGB（RGB 同旧实现存
        // 32bpp）。
        CpuTexture2D(unsigned int w, unsigned int h,
                     TVPTextureFormat::e format);
        // 静态像素引用：不拷贝，调用方保证内存在纹理生命周期内有效。
        static CpuTexture2D *CreateStatic(const void *pixel, int pitch,
                                          unsigned int w, unsigned int h,
                                          TVPTextureFormat::e format);
        // 共享位图（AddRef，不拷贝），与旧的
        // `_createStaticTexture2D`/`CreateFromBitmap` 在默认存储下的行为一致。
        static CpuTexture2D *CreateFromBitmap(tTVPBitmap *bmp);
        // 写时复制/裁剪：分配 w×h，从 src 拷贝重叠区域（同旧实现语义）。
        CpuTexture2D(iTVPTexture2D *src, unsigned int w, unsigned int h);
        ~CpuTexture2D() override;

        TVPTextureFormat::e GetFormat() const override { return Format; }
        bool DropCpuPixels() override;
        bool AllocCpuPixels() override;
        const void *GetScanLineForRead(tjs_uint l) override;
        void *GetScanLineForWrite(tjs_uint l) override;
        [[nodiscard]] tjs_int GetPitch() const override { return Pitch; }
        void Update(const void *pixel, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override;
        uint32_t GetPoint(int x, int y) override;
        void SetPoint(int x, int y, uint32_t clr) override;
        bool IsStatic() override { return StaticBits != nullptr; }
        bool IsOpaque() override;
        krkr::render::TextureFrame GetPresentationFrame() override;

        // 诊断：当前是否持有（自持或共享的）位图对象。
        [[nodiscard]] bool HasBitmap() const { return Bitmap != nullptr; }

    private:
        CpuTexture2D(unsigned int w, unsigned int h, TVPTextureFormat::e format,
                     bool staticMode);
        void BindBitmapBits();

        TVPTextureFormat::e Format;
        tTVPBitmap *Bitmap = nullptr; // owned 或共享（AddRef）
        const uint8_t *StaticBits = nullptr; // 仅 static 形态
        uint8_t *BmpData = nullptr; // 当前可读写的位图首地址
        tjs_int Pitch = 0;
        bool ExclusiveCpuPixels = false; // owned 且可按原尺寸重建
        bool OpaqueHint = false;
    };

    namespace {
        tjs_uint BitsPerPixelOf(TVPTextureFormat::e format) {
            return format == TVPTextureFormat::Gray ? 8 : 32;
        }
        int BytesPerPixelOf(TVPTextureFormat::e format) {
            return format == TVPTextureFormat::Gray ? 1 : 4;
        }
    } // namespace

    inline CpuTexture2D::CpuTexture2D(unsigned int w, unsigned int h,
                                      TVPTextureFormat::e format) :
        iTVPTexture2D(static_cast<tjs_int>(w), static_cast<tjs_int>(h)),
        Format(format) {
        // 与 tTVPSoftwareTexture2D 的自持构造一致：RGB/RGBA 都按 32bpp 存。
        Bitmap = new tTVPBitmap(w, h, BitsPerPixelOf(format));
        ExclusiveCpuPixels = true;
        BindBitmapBits();
    }

    inline CpuTexture2D::CpuTexture2D(unsigned int w, unsigned int h,
                                      TVPTextureFormat::e format,
                                      bool staticMode) :
        iTVPTexture2D(static_cast<tjs_int>(w), static_cast<tjs_int>(h)),
        Format(format) {
        (void)staticMode; // 静态形态由 CreateStatic 设置像素指针
    }

    inline CpuTexture2D *
    CpuTexture2D::CreateStatic(const void *pixel, int pitch, unsigned int w,
                               unsigned int h, TVPTextureFormat::e format) {
        auto *texture = new CpuTexture2D(w, h, format, true);
        texture->StaticBits = static_cast<const uint8_t *>(pixel);
        texture->BmpData = const_cast<uint8_t *>(texture->StaticBits);
        texture->Pitch = pitch;
        return texture;
    }

    inline CpuTexture2D *CpuTexture2D::CreateFromBitmap(tTVPBitmap *bmp) {
        if(!bmp)
            return nullptr;
        const auto format = bmp->GetBPP() == 8 ? TVPTextureFormat::Gray
                                               : TVPTextureFormat::RGBA;
        auto *texture =
            new CpuTexture2D(bmp->GetWidth(), bmp->GetHeight(), format);
        texture->Bitmap->Release();
        texture->Bitmap = bmp;
        bmp->AddRef();
        texture->ExclusiveCpuPixels = false; // 共享位图：不能按需丢弃
        texture->OpaqueHint = bmp->IsOpaque;
        texture->BindBitmapBits();
        return texture;
    }

    inline CpuTexture2D::CpuTexture2D(iTVPTexture2D *src, unsigned int w,
                                      unsigned int h) :
        iTVPTexture2D(static_cast<tjs_int>(w), static_cast<tjs_int>(h)),
        Format(src ? src->GetFormat() : TVPTextureFormat::RGBA) {
        Bitmap = new tTVPBitmap(w, h, BitsPerPixelOf(Format));
        ExclusiveCpuPixels = true;
        BindBitmapBits();
        if(!src)
            return;
        // 同 tTVPSoftwareTexture2D(tex, w, h)：能拿到 pitch 就整块 Update
        // （Update 内部按新位图尺寸裁剪），否则逐行拷贝重叠区域。
        const int srcPitch = src->GetPitch();
        if(srcPitch) {
            Update(src->GetScanLineForRead(0), src->GetFormat(), srcPitch,
                   tTVPRect(0, 0, src->GetWidth(), src->GetHeight()));
            return;
        }
        const unsigned int rows = std::min(h, src->GetHeight());
        const unsigned int cols = std::min(w, src->GetWidth());
        const int bytesPerPixel = BytesPerPixelOf(Format);
        const std::size_t rowBytes = static_cast<std::size_t>(cols) *
            static_cast<std::size_t>(bytesPerPixel);
        for(unsigned int y = 0; y < rows; ++y) {
            auto *dst = static_cast<uint8_t *>(Bitmap->GetScanLine(y));
            const auto *srcRow =
                static_cast<const uint8_t *>(src->GetScanLineForRead(y));
            if(dst && srcRow)
                std::memcpy(dst, srcRow, rowBytes);
        }
        Bitmap->IsOpaque = false;
    }

    inline CpuTexture2D::~CpuTexture2D() {
        if(Bitmap) {
            Bitmap->Release();
            Bitmap = nullptr;
        }
    }

    inline void CpuTexture2D::BindBitmapBits() {
        if(!Bitmap)
            return;
        Pitch = Bitmap->GetPitch();
        BmpData = const_cast<uint8_t *>(
            static_cast<const uint8_t *>(Bitmap->GetBits()));
    }

    inline bool CpuTexture2D::DropCpuPixels() {
        if(!ExclusiveCpuPixels || !Bitmap)
            return false;
        OpaqueHint = Bitmap->IsOpaque;
        Bitmap->Release();
        Bitmap = nullptr;
        BmpData = nullptr;
        return true;
    }

    inline bool CpuTexture2D::AllocCpuPixels() {
        if(Bitmap)
            return true;
        if(!ExclusiveCpuPixels)
            return false;
        Bitmap = new tTVPBitmap(Width, Height, BitsPerPixelOf(Format));
        Bitmap->IsOpaque = OpaqueHint;
        BindBitmapBits();
        return true;
    }

    inline const void *CpuTexture2D::GetScanLineForRead(tjs_uint l) {
        if(!BmpData)
            return nullptr;
        return BmpData + static_cast<std::size_t>(Pitch) * l;
    }

    inline void *CpuTexture2D::GetScanLineForWrite(tjs_uint l) {
        if(Bitmap)
            Bitmap->IsOpaque = false;
        return const_cast<void *>(GetScanLineForRead(l));
    }

    inline void CpuTexture2D::Update(const void *pixel,
                                     TVPTextureFormat::e format, int pitch,
                                     const tTVPRect &rc) {
        if(!Bitmap || !pixel)
            return;
        const int texW = static_cast<int>(Bitmap->GetWidth());
        const int texH = static_cast<int>(Bitmap->GetHeight());
        const int left = std::max(0, static_cast<int>(rc.left));
        const int top = std::max(0, static_cast<int>(rc.top));
        const int right = std::min(static_cast<int>(rc.right), texW);
        const int bottom = std::min(static_cast<int>(rc.bottom), texH);
        if(left >= right || top >= bottom)
            return;
        const int w = right - left;
        const int h = bottom - top;
        const auto *src = static_cast<const unsigned char *>(pixel);
        const int dstPitch = Bitmap->GetPitch();
        const int dstElem = Bitmap->GetBPP() == 8 ? 1 : 4;
        unsigned char *dst =
            static_cast<unsigned char *>(Bitmap->GetScanLine(top)) +
            static_cast<std::size_t>(left) * static_cast<std::size_t>(dstElem);
        if(format == TVPTextureFormat::RGB) {
            // 24bpp 源 → 32bpp 目标（目标逐行偏移已经含 left）。
            for(int y = 0; y < h; ++y) {
                TVPConvert24BitTo32Bit(reinterpret_cast<tjs_uint32 *>(dst), src,
                                       w);
                dst += dstPitch;
                src += pitch;
            }
        } else {
            const int srcElem = format == TVPTextureFormat::Gray ? 1 : 4;
            const int copyBytes = w * std::min(srcElem, dstElem);
            if(left == 0 && w == texW && pitch == dstPitch) {
                std::memcpy(dst, src,
                            static_cast<std::size_t>(pitch) *
                                static_cast<std::size_t>(h));
            } else {
                for(int y = 0; y < h; ++y) {
                    std::memcpy(dst, src, static_cast<std::size_t>(copyBytes));
                    dst += dstPitch;
                    src += pitch;
                }
            }
        }
        Bitmap->IsOpaque = false;
    }

    inline uint32_t CpuTexture2D::GetPoint(int x, int y) {
        if(x < 0 || y < 0 || x >= static_cast<int>(Width) ||
           y >= static_cast<int>(Height) || !BmpData)
            return 0;
        const int bpp = BytesPerPixelOf(Format);
        const auto *row = BmpData + static_cast<std::size_t>(Pitch) * y;
        if(bpp == 4) {
            uint32_t value = 0;
            std::memcpy(&value, row + static_cast<std::size_t>(x) * 4u, 4);
            return value;
        }
        return row[x];
    }

    inline void CpuTexture2D::SetPoint(int x, int y, uint32_t clr) {
        if(x < 0 || y < 0 || x >= static_cast<int>(Width) ||
           y >= static_cast<int>(Height) || !BmpData)
            return;
        if(!Bitmap) // 静态引用的像素默认只读（旧实现里 SetPoint 是
                    // assert(false)）
            return;
        const int bpp = BytesPerPixelOf(Format);
        auto *row = BmpData + static_cast<std::size_t>(Pitch) * y;
        if(bpp == 4) {
            const uint32_t value = clr;
            std::memcpy(row + static_cast<std::size_t>(x) * 4u, &value, 4);
        } else {
            row[x] = static_cast<uint8_t>(clr);
        }
        Bitmap->IsOpaque = false;
    }

    inline bool CpuTexture2D::IsOpaque() {
        if(!Bitmap)
            return false;
        OpaqueHint = Bitmap->IsOpaque;
        return OpaqueHint;
    }

    inline krkr::render::TextureFrame CpuTexture2D::GetPresentationFrame() {
        // 与 tTVPSoftwareTexture2D_static::GetPresentationFrame 一致：宽度按
        // Pitch/4 报告（RGBA 的 Pitch==Width*4 时相等）。
        return krkr::render::RGBAFrame{ static_cast<unsigned>(Pitch / 4),
                                        static_cast<unsigned>(Height), BmpData,
                                        Pitch };
    }
} // namespace krkr::sdl::gpu
