#include "SdlGpuRenderManager.h"

#include "RenderManager.h"

namespace krkr::sdl::gpu {
    namespace {
        // 转发到软件管理器。所有虚函数都必须显式转发：漏掉一个就会走
        // iTVPRenderManager 的默认实现（多数是空操作），表现为静默失效。
        class SoftwarePassthrough final : public iTVPRenderManager {
        public:
            SoftwarePassthrough() : soft(TVPGetSoftwareRenderManager()) {}

            iTVPTexture2D *CreateTexture2D(const void *pixel, int pitch,
                                           unsigned int w, unsigned int h,
                                           TVPTextureFormat::e format,
                                           int flags) override {
                return soft->CreateTexture2D(pixel, pitch, w, h, format, flags);
            }
            iTVPTexture2D *CreateTexture2D(tTVPBitmap *bmp) override {
                return soft->CreateTexture2D(bmp);
            }
            iTVPTexture2D *CreateTexture2D(TJS::tTJSBinaryStream *s) override {
                return soft->CreateTexture2D(s);
            }
            iTVPTexture2D *CreateTexture2D(unsigned int neww, unsigned int newh,
                                           iTVPTexture2D *tex) override {
                return soft->CreateTexture2D(neww, newh, tex);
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
            iTVPRenderManager *soft;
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
