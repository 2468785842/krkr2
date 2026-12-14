#include "RenderHost.h"

#include <stdexcept>

#include "tjsCommHead.h"
#include "Platform.h"
#include "locale/LocaleConfigManager.h"
#include "settings/Settings.h"
#if KRKR2_ENABLE_SDL3_HOST
#include <SDL3/SDL.h>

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
#if KRKR2_ENABLE_SDL3_HOST
        // GPU 是唯一渲染后端（t5）：注册只发生在任何窗口创建之前，失败时
        // 直接报错终止，不回落 CPU 合成。
        krkr::sdl::gpu::RegisterRenderManager();
        // 平台/着色器不可用：直接失败。设备本身需要视频子系统，若调用点已经
        // 初始化了视频（窗口宿主），这里一并探测设备；否则留给正常的懒创建
        // 路径（无头宿主在早期还没有视频子系统）。
        if(!krkr::sdl::gpu::Supported()) {
            const std::string reason =
                "no shader binary / SDL_GPU backend for this platform";
            TJS::TVPConsoleLog(ttstr("renderer=hardware: GPU device is not "
                                     "available: ") +
                               reason.c_str() +
                               "; GPU is the only rendering backend, refusing "
                               "to fall back to CPU composition.");
            throw std::runtime_error(
                "GPU renderer unavailable: " + reason +
                " (GPU is the only rendering backend; CPU composition is "
                "not available)");
        }
        // 模拟/单测用的"设备不可用"入口：走与真实失败完全相同的错误路径，
        // 不引入第二套判断。
        const bool forcedUnavailable =
            krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_FORCE_UNAVAILABLE", false);
        if(forcedUnavailable) {
            const std::string reason =
                "KRKR2_GPU_FORCE_UNAVAILABLE=1 (simulated)";
            TJS::TVPConsoleLog(ttstr("renderer=hardware: GPU device is not "
                                     "available: ") +
                               reason.c_str() +
                               "; GPU is the only rendering backend, refusing "
                               "to fall back to CPU composition.");
            throw std::runtime_error(
                "GPU renderer unavailable: " + reason +
                " (GPU is the only rendering backend; CPU composition is "
                "not available)");
        }
        if(SDL_WasInit(SDL_INIT_VIDEO)) {
            auto *probe = krkr::sdl::gpu::AcquireSharedDevice();
            if(!probe) {
                const std::string reason =
                    krkr::sdl::gpu::SharedDeviceLastError();
                TJS::TVPConsoleLog(ttstr("renderer=hardware: GPU device is "
                                         "not available: ") +
                                   reason.c_str() +
                                   "; GPU is the only rendering backend, "
                                   "refusing to fall back to CPU "
                                   "composition.");
                throw std::runtime_error(
                    "GPU renderer unavailable: " + reason +
                    " (GPU is the only rendering backend; CPU composition "
                    "is not available)");
            }
            TJS::TVPConsoleLog(
                ttstr("renderer=hardware: SDL_GPU device \"") +
                probe->DriverName() +
                "\" ready; GPU compositing and GPU pixel authority are the "
                "only mode (CPU only decodes/supplies resources and reads "
                "pixels on demand).");
        } else {
            TJS::TVPConsoleLog(
                ttstr("renderer=hardware: GPU compositing and GPU pixel "
                      "authority are the only mode (device is created by the "
                      "composition path; CPU only decodes/supplies resources "
                      "and reads pixels on demand)."));
        }
        return "hardware";
#else
        throw std::runtime_error(
            "GPU renderer required: this build has no SDL_GPU host; CPU "
            "composition is not available");
#endif
    }

    void RequireGpuBackend() { (void)RendererName(); }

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
            TJS_W("GPU is the only rendering backend"));
    }
    void ReportUnsupportedOperation(const char *operation,
                                    const char *renderer) {
        TVPShowSimpleMessageBox(ttstr(TJS_W("Operation \"")) + operation +
                                    TJS_W("\" is not supported under ") +
                                    renderer + TJS_W(" mode."),
                                TJS_W("GPU is the only rendering backend"));
    }
} // namespace krkr::renderhost
