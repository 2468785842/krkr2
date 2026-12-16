#include "cpu_texture.h"

#include <algorithm>
#include <cstdint>
#include <cstring>
#include <vector>

#include "RenderManager.h"

// t16：测试专用的纯 CPU 纹理（不是 HybridTexture）。
//
// 与 cpp 的 CpuTexture2D 语义相同，但**只属于测试**：放在一个 TU 里定义，
// 既不进生产库、也不会在多 TU 下重复符号。用途是替换那些"需要一个
// 非双驻留纹理当源/目标"的用例里对软件管理器 CreateTexture2D 的调用。
namespace {
    class TestCpuTexture final : public iTVPTexture2D {
    public:
        TestCpuTexture(unsigned int w, unsigned int h, bool gray,
                       bool staticRef, const void *pixels, int pitch) :
            iTVPTexture2D(static_cast<tjs_int>(w), static_cast<tjs_int>(h)),
            gray(gray), staticRef(staticRef) {
            const int bpp = gray ? 1 : 4;
            if(staticRef) {
                bits = static_cast<const std::uint8_t *>(pixels);
                rowPitch = pitch;
                return;
            }
            const int bytes = static_cast<int>(w) * bpp;
            rowPitch = bytes;
            storage.assign(static_cast<std::size_t>(bytes) * h, 0);
            if(pixels) {
                for(unsigned int y = 0; y < h; ++y)
                    std::memcpy(storage.data() +
                                    static_cast<std::size_t>(y) *
                                        static_cast<std::size_t>(rowPitch),
                                static_cast<const std::uint8_t *>(pixels) +
                                    static_cast<std::size_t>(y) *
                                        static_cast<std::size_t>(pitch),
                                static_cast<std::size_t>(bytes));
            }
        }

        TVPTextureFormat::e GetFormat() const override {
            return gray ? TVPTextureFormat::Gray : TVPTextureFormat::RGBA;
        }
        const void *GetScanLineForRead(tjs_uint line) override {
            const auto *base = staticRef ? bits : storage.data();
            if(!base)
                return nullptr;
            return base + static_cast<std::size_t>(rowPitch) * line;
        }
        tjs_int GetPitch() const override { return rowPitch; }
        void Update(const void *pixels, TVPTextureFormat::e format, int pitch,
                    const tTVPRect &rc) override {
            if(staticRef || !pixels)
                return;
            const int w = static_cast<int>(Width);
            const int left = std::max(0, static_cast<int>(rc.left));
            const int right = std::min(static_cast<int>(rc.right), w);
            const int top = std::max(0, static_cast<int>(rc.top));
            const int bottom =
                std::min(static_cast<int>(rc.bottom), static_cast<int>(Height));
            if(left >= right || top >= bottom)
                return;
            const int elem = gray ? 1 : 4;
            const int srcElem = format == TVPTextureFormat::Gray ? 1 : 4;
            const int cw = right - left;
            const int h = bottom - top;
            const int bytes = cw * std::min(elem, srcElem);
            // 与 CpuTexture2D/旧 tTVPSoftwareTexture2D 的 Update 语义一致：
            // 源从 pixel[0] 起逐行推进，目标从 (left, top) 起写。
            auto *dst = storage.data() +
                static_cast<std::size_t>(top) *
                    static_cast<std::size_t>(rowPitch) +
                static_cast<std::size_t>(left) * static_cast<std::size_t>(elem);
            const auto *src = static_cast<const std::uint8_t *>(pixels);
            if(left == 0 && cw == static_cast<int>(Width) &&
               pitch == rowPitch) {
                std::memcpy(dst, src,
                            static_cast<std::size_t>(pitch) *
                                static_cast<std::size_t>(h));
                return;
            }
            for(int y = 0; y < h; ++y) {
                std::memcpy(dst, src, static_cast<std::size_t>(bytes));
                dst += rowPitch;
                src += pitch;
            }
        }
        uint32_t GetPoint(int x, int y) override {
            const auto *row = static_cast<const std::uint8_t *>(
                GetScanLineForRead(static_cast<tjs_uint>(y)));
            if(!row || x < 0 || y < 0 || x >= static_cast<int>(Width) ||
               y >= static_cast<int>(Height))
                return 0;
            if(gray)
                return row[x];
            uint32_t value = 0;
            std::memcpy(&value, row + static_cast<std::size_t>(x) * 4u, 4);
            return value;
        }
        void SetPoint(int x, int y, uint32_t clr) override {
            if(staticRef)
                return;
            auto *row = storage.data() +
                static_cast<std::size_t>(y) *
                    static_cast<std::size_t>(rowPitch) +
                static_cast<std::size_t>(x) * (gray ? 1u : 4u);
            if(gray)
                *row = static_cast<std::uint8_t>(clr);
            else
                std::memcpy(row, &clr, 4);
        }
        bool IsStatic() override { return staticRef; }
        bool IsOpaque() override { return false; }
        krkr::render::TextureFrame GetPresentationFrame() override {
            return krkr::render::RGBAFrame{ static_cast<unsigned>(rowPitch / 4),
                                            static_cast<unsigned>(Height),
                                            static_cast<const std::uint8_t *>(
                                                GetScanLineForRead(0)),
                                            rowPitch };
        }

    private:
        bool gray = false;
        bool staticRef = false;
        const std::uint8_t *bits = nullptr;
        int rowPitch = 0;
        std::vector<std::uint8_t> storage;
    };
} // namespace

namespace test_support {
    iTVPTexture2D *MakeCpuTexture(unsigned int w, unsigned int h, bool gray) {
        return new TestCpuTexture(w, h, gray, false, nullptr, 0);
    }

    iTVPTexture2D *MakeCpuTextureStatic(const void *pixels, int pitch,
                                        unsigned int w, unsigned int h,
                                        bool gray) {
        return new TestCpuTexture(w, h, gray, true, pixels, pitch);
    }
} // namespace test_support
