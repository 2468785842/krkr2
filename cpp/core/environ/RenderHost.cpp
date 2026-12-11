#include "RenderHost.h"

#include "tjsCommHead.h"
#include "Platform.h"
#include "locale/LocaleConfigManager.h"
#include "settings/Settings.h"
#if KRKR2_ENABLE_SDL3_HOST
#include "sdl3/EnvSwitch.h"
#include "sdl3/SdlGpu.h"
#include "sdl3/SdlGpuRenderManager.h"
#include "sdl3/SdlHost.h"
#endif

namespace TJS {
    void TVPConsoleLog(const ttstr &message);
}

namespace krkr::renderhost {
    std::string RendererName() {
        const auto active = settings::CurrentSettings();
        const auto backend =
            active ? active->render.renderer : settings::Renderer::Software;
        const auto name =
            backend == settings::Renderer::Hardware ? "hardware" : "software";
#if KRKR2_ENABLE_SDL3_HOST
        // 无头宿主同样按设置选择后端，注册必须发生在任何窗口创建之前。
        krkr::sdl::gpu::RegisterRenderManager();
        if(krkr::sdl::Active() && backend == settings::Renderer::Hardware) {
            // hardware 后端按渲染方法名接管合成，未接管的算子逐次物化后
            // 回退软件；1:1 绘制的接管由 KRKR2_GPU_COPY 控制（缩放重采样等
            // 不受它限制的算子另行接管）。这里如实探测设备并按开关的**实际
            // 取值**记日志，不静默改写设置。以前这里固定打印
            // "enabled by KRKR2_GPU_COPY=1"，开关关闭时也这样写，会误导对拍。
            auto *probe = krkr::sdl::gpu::AcquireSharedDevice();
            if(probe) {
                const bool gpuCopy =
                    krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_COPY", false);
                TJS::TVPConsoleLog(
                    ttstr("renderer=hardware: SDL_GPU device \"") +
                    probe->DriverName() +
                    (gpuCopy ? "\" ready; GPU compositing is ON "
                               "(KRKR2_GPU_COPY=1), unclaimed operators "
                               "fall back to software per draw."
                             : "\" ready; GPU compositing is OFF "
                               "(KRKR2_GPU_COPY unset or 0), only operators "
                               "independent of KRKR2_GPU_COPY are taken over "
                               "and everything else stays on software."));
            } else {
                TJS::TVPConsoleLog(
                    ttstr("renderer=hardware: ") +
                    krkr::sdl::gpu::SharedDeviceLastError().c_str() +
                    "; using software compositing.");
            }
        }
#endif
        return name;
    }

    render::TextureStorage SoftwareStorage() {
        const auto active = settings::CurrentSettings();
        const auto texture = active ? active->render.softwareTexture
                                    : settings::SoftwareTexture::None;
        switch(texture) {
            case settings::SoftwareTexture::HalfLine:
                return render::TextureStorage::HalfRows;
            case settings::SoftwareTexture::Lz4:
                return render::TextureStorage::Lz4;
            case settings::SoftwareTexture::Lz4Tlg5:
                return render::TextureStorage::Lz4Tlg5;
            default:
                return render::TextureStorage::Normal;
        }
    }

    void CheckMemory() { TVPCheckMemory(); }
    void ConsoleLog(const char *message) { TJS::TVPConsoleLog(ttstr(message)); }
    void ReportTextureTooLarge() {
        TVPShowSimpleMessageBox(
            ttstr(TJS_W("Too large texture is not accessable by GPU.")),
            TJS_W("Please use software renderer"));
    }
    void ReportUnsupportedOperation(const char *operation,
                                    const char *renderer) {
        TVPShowSimpleMessageBox(ttstr(TJS_W("Operation \"")) + operation +
                                    TJS_W("\" is not supported under ") +
                                    renderer + TJS_W(" mode."),
                                TJS_W("Please use software renderer"));
    }
} // namespace krkr::renderhost
