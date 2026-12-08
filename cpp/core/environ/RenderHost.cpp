#include "RenderHost.h"

#include "tjsCommHead.h"
#include "Platform.h"
#include "ConfigManager/IndividualConfigManager.h"
#include "ConfigManager/LocaleConfigManager.h"
#if KRKR2_ENABLE_SDL3_HOST
#include "sdl3/SdlGpu.h"
#include "sdl3/SdlGpuRenderManager.h"
#include "sdl3/SdlHost.h"
#endif

namespace TJS {
    void TVPConsoleLog(const ttstr &message);
}

namespace {
    class PreferenceSource final : public krkr::render::PreferenceSource {
    public:
        std::string String(const char *key, const char *fallback) override {
            return IndividualConfigManager::GetInstance()
                ->GetValue<std::string>(key, fallback);
        }
        int Integer(const char *key, int fallback) override {
            return IndividualConfigManager::GetInstance()->GetValue<int>(
                key, fallback);
        }
    };
    PreferenceSource &Preferences() {
        static PreferenceSource source;
        return source;
    }
} // namespace

namespace krkr::renderhost {
    std::string RendererName() {
#if KRKR2_ENABLE_SDL3_HOST
        // 无头宿主同样按偏好选择后端，注册必须发生在任何窗口创建之前。
        krkr::sdl::gpu::RegisterRenderManager();
        if(krkr::sdl::Active()) {
            const auto name = render::RendererName(Preferences());
            if(name == "hardware") {
                // hardware 后端按渲染方法名接管合成，未接管的算子
                // 逐次物化后回退软件；接管由 KRKR2_GPU_COPY=1 控制。
                // macOS 上呈现默认也走 SDL_GPU swapchain，环境变量
                // 只用于其他平台选开或强制关闭。这里如实探测设备并
                // 记日志，不静默改写配置。
                // 用共享设备探测，不另建一台：引擎合成与窗口呈现必须共用
                // 同一个 SDL_GPUDevice（跨设备采样是 SDL 未定义行为）。
                auto *probe = krkr::sdl::gpu::AcquireSharedDevice();
                if(probe) {
                    TJS::TVPConsoleLog(
                        ttstr("renderer=hardware: SDL_GPU "
                              "device \"") +
                        probe->DriverName() +
                        "\" ready; GPU compositing is enabled by "
                        "KRKR2_GPU_COPY=1, unclaimed operators "
                        "fall back to software per draw.");
                } else {
                    TJS::TVPConsoleLog(
                        ttstr("renderer=hardware: ") +
                        krkr::sdl::gpu::SharedDeviceLastError().c_str() +
                        "; using software compositing.");
                }
                // 设备不可用时 hardware 仍可用：合成与呈现全部由软件路径承担。
                return "hardware";
            }
            // Existing OpenGL preferences remain usable with SDL's CPU
            // presentation. Preserve errors for genuinely unknown factories.
            return name == "opengl" ? "software" : name;
        }
#endif
        return render::RendererName(Preferences());
    }
    render::TextureStorage SoftwareStorage() {
        return render::SoftwareStorage(Preferences());
    }
    render::TextureStorage GLStorage() {
        return render::GLStorage(Preferences());
    }
    int TextureLimit() { return Preferences().Integer("ogl_max_texsize", 0); }
    bool ExtensionAllowed(const char *name) {
        return Preferences().Integer(name, 1) != 0;
    }
    std::string SupportedExtensionsLabel() {
        return LocaleConfigManager::GetInstance()->GetText(
            "supported_opengl_extension");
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
