#include "SdlGpuRenderManager.h"

#include "RenderManager.h"

#include "Krkr2Profile.h"
#include "SdlGpu.h"

#include <SDL3/SDL.h>

#include <algorithm>
#include <map>
#include <set>
#include <string>
#include <cstdio>
#include <cstdlib>

namespace krkr::sdl::gpu {
    namespace {
        // 转发到软件管理器。所有虚函数都必须显式转发：漏掉一个就会走
        // iTVPRenderManager 的默认实现（多数是空操作），表现为静默失效。
        class SoftwarePassthrough final : public iTVPRenderManager {
        public:
            SoftwarePassthrough() : soft(TVPGetSoftwareRenderManager()) {
                const char *flag = std::getenv("KRKR2_GPU_COPY");
                gpuCopy = flag && *flag && *flag != '0';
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
                    auto *copy =
                        new krkr::sdl::gpu::HybridTexture(*gpu, base);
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
                return soft->GetRenderMethod(name, hint);
            }

            bool IsSoftware() override { return soft->IsSoftware(); }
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

            void BeginStencil(iTVPTexture2D *reftex) override {
                soft->BeginStencil(reftex);
            }
            void EndStencil() override { soft->EndStencil(); }
            void SetRenderTarget(iTVPTexture2D *target) override {
                soft->SetRenderTarget(target);
            }

            void OperateRect(iTVPRenderMethod *method, iTVPTexture2D *tar,
                             iTVPTexture2D *reftar, const tTVPRect &rctar,
                             const tRenderTexRectArray &textures) override {
                if(gpuCopy) {
                    if(TryGpuFill(method, tar, rctar))
                        return;
                    if(TryGpuCopy(method, tar, rctar, textures))
                        return;
                }
                if(TryGpuAlphaD(method, tar, rctar, textures))
                    return;
                soft->OperateRect(method, tar, reftar, rctar, textures);
            }
            void OperateTriangles(iTVPRenderMethod *method, int nTriangles,
                                  iTVPTexture2D *target, iTVPTexture2D *reftar,
                                  const tTVPRect &rcclip,
                                  const tTVPPointD *pttar,
                                  const tRenderTexQuadArray &textures) override {
                soft->OperateTriangles(method, nTriangles, target, reftar,
                                       rcclip, pttar, textures);
            }
            void OperatePerspective(iTVPRenderMethod *method, int nQuads,
                                    iTVPTexture2D *target, iTVPTexture2D *reftar,
                                    const tTVPRect &rcclip,
                                    const tTVPPointD *pttar,
                                    const tRenderTexQuadArray &textures) override {
                soft->OperatePerspective(method, nQuads, target, reftar, rcclip,
                                         pttar, textures);
            }

        private:
            iTVPTexture2D *Wrap(iTVPTexture2D *base) {
                if(!base || base->GetFormat() != TVPTextureFormat::RGBA)
                    return base;
                if(!deviceTried) {
                    deviceTried = true;
                    if(!SDL_WasInit(SDL_INIT_VIDEO))
                        SDL_InitSubSystem(SDL_INIT_VIDEO);
                    if(device.Create())
                        gpu = &device;
                }
                if(gpu)
                    return new krkr::sdl::gpu::HybridTexture(*gpu, base);
                return base;
            }

            static krkr::sdl::gpu::HybridTexture *AsHybrid(iTVPTexture2D *t) {
                return dynamic_cast<krkr::sdl::gpu::HybridTexture *>(t);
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
                if(textures.size() != 1)
                    return false;
                const tTVPRect &rcsrc = textures[0].second;
                if(rcsrc.left != rctar.left || rcsrc.top != rctar.top)
                    ; // 允许不同偏移，但要求尺寸一致，见下
                const int sw = rcsrc.right - rcsrc.left;
                const int sh = rcsrc.bottom - rcsrc.top;
                const int dw = rctar.right - rctar.left;
                const int dh = rctar.bottom - rctar.top;
                if(sw <= 0 || sh <= 0 || sw != dw || sh != dh)
                    return false;
                auto *dst = AsHybrid(tar);
                auto *src = AsHybrid(textures[0].first);
                if(!dst || !src || dst == src)
                    return false;
                // 目前只在整张同尺寸时接管（子区域的 uv 变换尚未接）。
                if(rcsrc.left != 0 || rcsrc.top != 0)
                    return false;
                if(dw != static_cast<int>(dst->GetWidth()) ||
                   dh != static_cast<int>(dst->GetHeight()))
                    return false;
                if(!dst->EnsureGpu() || !src->EnsureGpu())
                    return false;
                if(!gpu->BlendAlphaD(*dst->Gpu(), *src->Gpu()))
                    return false;
                dst->MarkGpuModified();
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
                const bool constAlpha = name == "ConstAlphaBlend";
                if(!argbFill && !colorFill && !constAlpha)
                    return false;
                auto *dst = AsHybrid(tar);
                if(!dst)
                    return false;
                const int colorId = method->EnumParameterID("color");
                if(colorId < 0)
                    return false;
                unsigned int colour = 0;
                if(!method->QueryParameterColor4B(colorId, colour))
                    return false;
                int opa = 255;
                if(constAlpha) {
                    const int opaId = method->EnumParameterID("opacity");
                    if(opaId < 0 || !method->QueryParameterOpa(opaId, opa))
                        return false;
                    if(opa <= 0 || opa >= 255)
                        return false; // 完整或全透明交给软件路径更稳
                }
                const int w = rctar.right - rctar.left;
                const int h = rctar.bottom - rctar.top;
                if(w <= 0 || h <= 0)
                    return false;
                if(!dst->EnsureGpu())
                    return false;
                const bool writeAlpha = argbFill;
                if(!gpu->FillRect(*dst->Gpu(), rctar.left, rctar.top, w, h,
                                  colour, writeAlpha, constAlpha ? opa : 0))
                    return false;
                dst->MarkGpuModified();
                static std::set<std::string> announced;
                if(announced.insert(name).second)
                    std::fprintf(stderr, "[gpu] 接管 %s\n", name.c_str());
                return true;
            }

            bool TryGpuCopy(iTVPRenderMethod *method, iTVPTexture2D *tar,
                            const tTVPRect &rctar,
                            const tRenderTexRectArray &textures) {
                if(!method || textures.size() != 1)
                    return false;
                const std::string &name = method->GetName();
                const bool exactCopy = name == "Copy";
                const bool rgbCopy = name == "CopyColor";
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
                else if(!exactCopy && !rgbCopy)
                    return false;
                const tTVPRect &rcsrc = textures[0].second;
                auto *dst = AsHybrid(tar);
                auto *src = AsHybrid(textures[0].first);
                if(!dst || !src)
                    return false;
                // 自拷贝且源目标位置一致：软件侧只是原地 memcpy，等价于无操作。
                // 直接跳过，避免把屏幕图层判脏而触发整幅重传。
                if(dst == src && rcsrc.right >= rcsrc.left &&
                   rcsrc.bottom >= rcsrc.top && rcsrc.left == rctar.left &&
                   rcsrc.top == rctar.top)
                    return true;
                // tTVPRect 的 right/bottom 是开区间；倒置的 rect 表示翻转。
                const int sw = std::abs(rcsrc.right - rcsrc.left);
                const int sh = std::abs(rcsrc.bottom - rcsrc.top);
                const int sx = std::min(rcsrc.left, rcsrc.right);
                const int sy = std::min(rcsrc.top, rcsrc.bottom);
                const bool flipX = rcsrc.right < rcsrc.left;
                const bool flipY = rcsrc.bottom < rcsrc.top;
                const int dw = rctar.right - rctar.left;
                const int dh = rctar.bottom - rctar.top;
                if(sw <= 0 || sh <= 0 || sw != dw || sh != dh)
                    return false; // 缩放交给软件路径
                {
                    KRKR2_ZONE("render.gpu.upload");
                    if(!dst->EnsureGpu() || !src->EnsureGpu())
                        return false;
                }
                if(name == "ScreenBlend" || name == "MulBlend" ||
                   name == "PsAddBlend" || name == "PsMulBlend" ||
                   name == "PsScreenBlend" || name == "PsLightenBlend" ||
                   name == "PsDarkenBlend" || name == "PsDiffBlend" ||
                   name == "PsSoftLightBlend" || name == "PsColorDodgeBlend" ||
                   name == "PsColorBurnBlend") {
                    // 这两种要读目标像素，走双采样路径；也只在整张同尺寸、
                    // 无翻转、无缩放时等价。
                    if(dst->GetWidth() != src->GetWidth() ||
                       dst->GetHeight() != src->GetHeight())
                        return false;
                    if(flipX || flipY)
                        return false;
                    if(rctar.left != 0 || rctar.top != 0 ||
                       static_cast<tjs_int>(dst->GetWidth()) != dw ||
                       static_cast<tjs_int>(dst->GetHeight()) != dh)
                        return false;
                    using krkr::sdl::gpu::DstBlendOp;
                    DstBlendOp op = DstBlendOp::Screen;
                    if(name == "MulBlend")
                        op = DstBlendOp::Multiply;
                    else if(name == "PsAddBlend")
                        op = DstBlendOp::PsAdd;
                    else if(name == "PsMulBlend")
                        op = DstBlendOp::PsMul;
                    else if(name == "PsScreenBlend")
                        op = DstBlendOp::PsScreen;
                    else if(name == "PsLightenBlend")
                        op = DstBlendOp::PsLighten;
                    else if(name == "PsDarkenBlend")
                        op = DstBlendOp::PsDarken;
                    else if(name == "PsDiffBlend")
                        op = DstBlendOp::PsDiff;
                    else if(name == "PsSoftLightBlend")
                        op = DstBlendOp::PsSoftLight;
                    else if(name == "PsColorDodgeBlend")
                        op = DstBlendOp::PsColorDodge;
                    else if(name == "PsColorBurnBlend")
                        op = DstBlendOp::PsColorBurn;
                    {
                        KRKR2_ZONE("render.gpu.blend2");
                        if(!gpu->BlendWithDst(*dst->Gpu(), *src->Gpu(), op))
                            return false;
                    }
                    dst->MarkGpuModified();
                    return true;
                }
                {
                    KRKR2_ZONE("render.gpu.copyrect");
                    if(!gpu->CopyRect(*dst->Gpu(), *src->Gpu(), sx, sy, sw, sh,
                                      rctar.left, rctar.top, dw, dh, exactCopy,
                                      flipX, flipY, blendMode)) {
                        return false;
                    }
                }
                // 只标记脏；真正回读推迟到有人访问 CPU 像素时。
                dst->MarkGpuModified();
                const bool ok = true;
                static std::set<std::string> announcedNames;
                if(announcedNames.insert(name).second) {
                    std::fprintf(stderr, "[gpu] 接管 %s (%dx%d)\n",
                                 name.c_str(), sw, sh);
                }
                static bool announcedFull = false;
                static bool announcedPartial = false;
                const bool full = rctar.left == 0 && rctar.top == 0 &&
                    static_cast<tjs_int>(dst->GetWidth()) == dw &&
                    static_cast<tjs_int>(dst->GetHeight()) == dh;
                bool &flag = full ? announcedFull : announcedPartial;
                if(!flag && ok) {
                    flag = true;
                    std::fprintf(stderr,
                                 "[gpu] bmCopy(%s) %s %dx%d@(%d,%d) 在 GPU 上执行\n",
                                 name.c_str(), full ? "整屏" : "局部", sw, sh,
                                 rctar.left, rctar.top);
                }
                return ok;
            }

            iTVPRenderManager *soft;
            krkr::sdl::gpu::Device device;
            krkr::sdl::gpu::Device *gpu = nullptr;
            bool deviceTried = false;
            bool gpuCopy = false;
        };

        iTVPRenderManager *Create() { return new SoftwarePassthrough(); }
    } // namespace

    void RegisterRenderManager() {
        static bool registered = false;
        if(registered)
            return;
        registered = true;
        TVPRegisterRenderManager("hardware", Create);
    }
} // namespace krkr::sdl::gpu
