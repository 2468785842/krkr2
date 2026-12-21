#include "GpuDiagnostics.h"
#include "launch/LauncherEvents.h"
#include "TVPPlatform.h"
#include "SdlHost.h"
#include "FrameRates.h"
#include "SdlGamepads.h"
#include "EnvSwitch.h"
#include "Krkr2Profile.h"
#include "SdlGpu.h"
#include "PresentSnapshot.h"
#include "WindowMapping.h"
#include "NativeDialogs.h"

#include <SDL3/SDL.h>

#include "tjsCommHead.h"
#include "utils/VirtualClock.h"
#include "utils/TimerIntf.h"
#include "Determinism.h"
#include "WaveMixer.h"
#include "tjsMath.h"
#include "Application.h"
#include "services/WritableStorage.h"
#include "settings/Settings.h"
#include "DialogBackend.h"
#include "ClipboardBackend.h"
#include "EventIntf.h"
#include "HostFrame.h"
#include "FrameStep.h"
#include "HostLifecycle.h"
#include "InputModifiers.h"
#include "InputCancellation.h"
#include "InputState.h"
#include "MsgI18n.h"
#include "MsgIntf.h"
#include "PointerCoordinates.h"
#include "RenderHost.h"
#include "RenderManager.h"
#include "SysInitIntf.h"
#include "StorageIntf.h"
#include "TextInput.h"
#include "TickCount.h"
#include "TVPLog.h"
#include "launch/DesktopLaunch.h"
#include "log/TVPInitLog.h"
#include "VelocityTracker.h"
#include "WindowImpl.h"
#include "WindowLayer.h"
#include "tvpfontstruc.h"
#include "tjsArray.h"
#include "InputDefinitions.h"

#include <algorithm>
#include <array>
#include <bitset>
#include <cmath>
#include <cstring>
#include <cstdlib>
#include <cstdio>
#include <filesystem>
#include <limits>
#include <memory>
#include <numeric>
#include <optional>
#include <stdexcept>
#include <thread>
#include <utility>
#include <vector>

#include "HostDecls.h"
#include "Platform.h"
#include "control/ControlChannel.h"
#include "control/ControlCommands.h"
#include "control/ControlState.h"
#if KRKR2_ENABLE_UI_TEST_DRIVER
void TVPUpdateSDLGamepadContract(const std::filesystem::path &request);
bool TVPSubmitSDLTouchContract(const std::filesystem::path &request,
                               SDL_WindowID window);
#endif

namespace krkr::sdl {
    namespace {
        // 呈现侧需要的共享设备句柄：帧里带的 device 必须与它一致，否则跨设备
        // 使用纹理是 SDL 的未定义行为。
        void *SharedPresentDeviceHandle() {
            auto *shared = krkr::sdl::gpu::AcquireSharedDevice();
            return shared ? shared->Handle() : nullptr;
        }

        void check(bool success) {
            if(!success)
                throw std::runtime_error(std::string("SDL3: ") +
                                         SDL_GetError());
        }

        bool UsesWayland() {
            const auto *driver = SDL_GetCurrentVideoDriver();
            return driver && std::strcmp(driver, "wayland") == 0;
        }

        bool UsesCocoa() {
            const auto *driver = SDL_GetCurrentVideoDriver();
            return driver && std::strcmp(driver, "cocoa") == 0;
        }

        bool UsesAndroid() {
            const auto *driver = SDL_GetCurrentVideoDriver();
            return driver && std::strcmp(driver, "android") == 0;
        }

        // t23/F8（GPU-only 决定第 5 条：呈现初始化失败 = 明确错误 + 非零退出，
        // 不回落 CPU 合成/软件呈现）：
        //   * macOS(Cocoa)：呈现固定走 SDL_GPU swapchain，**没有** SDL_Renderer
        //     逃生口；KRKR2_GPU_PRESENT 旧实验开关读取即忽略（只提示一次）。
        //   * Android：固定走 SDL_GPU Vulkan swapchain。
        //   * 其他平台：SDL_GPU swapchain 尚未验证，默认仍是 SDL_Renderer 呈现
        //     （只影响“怎么把已合成的帧贴到窗口”，引擎合成仍是 GPU-only，
        //     由启动期 RequireGpuBackend 强制）；KRKR2_GPU_PRESENT=1 可显式选开
        //     SDL_GPU 呈现，失败时同样硬失败、不回落。该平台默认差异登记为
        //     GPU-only 决定下的待验证阻断项（见 t23 报告）。
        bool GpuPresentRequested() {
            if(UsesAndroid())
                return true;
            if(UsesCocoa()) {
                if(krkr::sdl::ReadEnvSwitch("KRKR2_GPU_PRESENT") !=
                   krkr::sdl::EnvSwitchState::Unset) {
                    static bool warned = false;
                    if(!warned) {
                        warned = true;
                        G_CoreLog.warn(
                            "KRKR2_GPU_PRESENT is obsolete and ignored on "
                            "macOS: SDL_GPU presentation is the only mode "
                            "(t23/F8)");
                    }
                }
                return true;
            }
            return krkr::sdl::ReadEnvSwitch("KRKR2_GPU_PRESENT") ==
                krkr::sdl::EnvSwitchState::On;
        }

        // 1 像素宽直线（Bresenham），与 SDL_RenderLines 画虚拟光标时的几何
        // 一致：GPU 模式没有 SDL_Renderer，只能预生成位图。颜色固定为白色，
        // 未画到的像素保持透明。
        void RasterLine(std::vector<std::uint8_t> &pixels, int width,
                        int height, int x0, int y0, int x1, int y1) {
            const auto plot = [&](int x, int y) {
                if(x < 0 || y < 0 || x >= width || y >= height)
                    return;
                auto *pixel = pixels.data() +
                    (static_cast<size_t>(y) * static_cast<size_t>(width) +
                     static_cast<size_t>(x)) *
                        4u;
                pixel[0] = pixel[1] = pixel[2] = pixel[3] = 255;
            };
            int dx = std::abs(x1 - x0);
            int dy = -std::abs(y1 - y0);
            const int sx = x0 < x1 ? 1 : -1;
            const int sy = y0 < y1 ? 1 : -1;
            int error = dx + dy;
            while(true) {
                plot(x0, y0);
                if(x0 == x1 && y0 == y1)
                    break;
                const int doubled = 2 * error;
                if(doubled >= dy) {
                    error += dy;
                    x0 += sx;
                }
                if(doubled <= dx) {
                    error += dx;
                    y0 += sy;
                }
            }
        }

        struct VideoSubsystem {
            VideoSubsystem() {
                // A native window close is resolved by the script query.
                check(
                    SDL_SetHintWithPriority(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE,
                                            "0", SDL_HINT_OVERRIDE));
                check(SDL_SetHintWithPriority(SDL_HINT_MOUSE_TOUCH_EVENTS, "0",
                                              SDL_HINT_OVERRIDE));
#if defined(TVP_PLATFORM_ANDROID)
                // Receive lifecycle events before the SDL loop waits for
                // resume.
                SDL_SetHint(SDL_HINT_ANDROID_BLOCK_ON_PAUSE, "0");
                SDL_SetHint(SDL_HINT_ORIENTATIONS,
                            "LandscapeLeft LandscapeRight");
#endif
                check(SDL_InitSubSystem(SDL_INIT_VIDEO));
                // X11 can use a native software surface. Its implicit GPU
                // framebuffer produces black native capture under Xvfb.
                if(!UsesWayland() && !UsesCocoa() && !UsesAndroid())
                    check(SDL_SetHintWithPriority(
                        SDL_HINT_FRAMEBUFFER_ACCELERATION, "0",
                        SDL_HINT_OVERRIDE));
            }
            ~VideoSubsystem() { SDL_QuitSubSystem(SDL_INIT_VIDEO); }
        };

        unsigned virtualKey(const SDL_KeyboardEvent &event) {
            const auto key =
                SDL_GetKeyFromScancode(event.scancode, SDL_KMOD_NONE, true);
            if(key >= SDLK_A && key <= SDLK_Z)
                return 'A' + (key - SDLK_A);
            if(key >= SDLK_0 && key <= SDLK_9)
                return '0' + (key - SDLK_0);
            if(key >= SDLK_F1 && key <= SDLK_F12)
                return 0x70 + key - SDLK_F1;
            if(key >= SDLK_F13 && key <= SDLK_F24)
                return 0x7c + key - SDLK_F13;
            if(key >= SDLK_KP_1 && key <= SDLK_KP_9)
                return 0x61 + key - SDLK_KP_1;
            switch(key) {
                case SDLK_LSHIFT:
                case SDLK_RSHIFT:
                    return input::key::shift;
                case SDLK_LCTRL:
                case SDLK_RCTRL:
                    return input::key::control;
                case SDLK_LALT:
                case SDLK_RALT:
                    return input::key::alt;
                case SDLK_BACKSPACE:
                    return 0x08;
                case SDLK_TAB:
                    return 0x09;
                case SDLK_RETURN:
                case SDLK_KP_ENTER:
                    return 0x0d;
                case SDLK_ESCAPE:
                    return 0x1b;
                case SDLK_SPACE:
                    return 0x20;
                case SDLK_LEFT:
                    return 0x25;
                case SDLK_UP:
                    return 0x26;
                case SDLK_RIGHT:
                    return 0x27;
                case SDLK_DOWN:
                    return 0x28;
                case SDLK_PAUSE:
                    return 0x13;
                case SDLK_CAPSLOCK:
                    return 0x14;
                case SDLK_PAGEUP:
                    return 0x21;
                case SDLK_PAGEDOWN:
                    return 0x22;
                case SDLK_END:
                    return 0x23;
                case SDLK_HOME:
                    return 0x24;
                case SDLK_PRINTSCREEN:
                    return 0x2c;
                case SDLK_INSERT:
                    return 0x2d;
                case SDLK_DELETE:
                    return 0x2e;
                case SDLK_LGUI:
                    return 0x5b;
                case SDLK_RGUI:
                    return 0x5c;
                case SDLK_APPLICATION:
                case SDLK_MENU:
                    return 0x5d;
                case SDLK_KP_0:
                    return 0x60;
                case SDLK_KP_MULTIPLY:
                    return 0x6a;
                case SDLK_KP_PLUS:
                    return 0x6b;
                case SDLK_KP_MINUS:
                    return 0x6d;
                case SDLK_KP_PERIOD:
                    return 0x6e;
                case SDLK_KP_DIVIDE:
                    return 0x6f;
                case SDLK_NUMLOCKCLEAR:
                    return 0x90;
                case SDLK_SCROLLLOCK:
                    return 0x91;
                case SDLK_SEMICOLON:
                    return 0xba;
                case SDLK_EQUALS:
                    return 0xbb;
                case SDLK_COMMA:
                    return 0xbc;
                case SDLK_MINUS:
                    return 0xbd;
                case SDLK_PERIOD:
                    return 0xbe;
                case SDLK_SLASH:
                    return 0xbf;
                case SDLK_GRAVE:
                    return 0xc0;
                case SDLK_LEFTBRACKET:
                    return 0xdb;
                case SDLK_BACKSLASH:
                    return 0xdc;
                case SDLK_RIGHTBRACKET:
                    return 0xdd;
                case SDLK_APOSTROPHE:
                    return 0xde;
                default:
                    return 0;
            }
        }

        constexpr std::array<unsigned, 5> buttonKeys{ input::key::leftMouse,
                                                      input::key::rightMouse,
                                                      input::key::middleMouse,
                                                      0x05, 0x06 };

        std::optional<tTVPMouseButton> mouseButton(unsigned key) {
            const auto it =
                std::find(buttonKeys.begin(), buttonKeys.end(), key);
            if(it == buttonKeys.end())
                return std::nullopt;
            return static_cast<tTVPMouseButton>(it - buttonKeys.begin());
        }

        // FPS 叠加层在窗口左上角的固定几何与颜色；SDL_Renderer 直接画，
        // SDL_GPU 先把同一份文字画进离屏 surface，再上传成纹理。
        constexpr int kFpsOverlayWidth = 256;
        constexpr int kFpsOverlayHeight = 32;
        constexpr int kFpsOverlayScale = 2;
        constexpr float kFpsOverlayBackgroundX = 4.0f;
        constexpr float kFpsOverlayBackgroundY = 4.0f;
        constexpr float kFpsOverlayBackgroundHeight = 16.0f;
        constexpr float kFpsOverlayTextX = 8.0f;
        constexpr float kFpsOverlayTextY = 8.0f;
        constexpr Uint8 kFpsOverlayColorR = 57;
        constexpr Uint8 kFpsOverlayColorG = 255;
        constexpr Uint8 kFpsOverlayColorB = 20;

        // GPU 呈现路径的 FPS 叠加层。用 SDL 自带的软件 renderer 在离屏
        // RGBA32 surface 上用 SDL_RenderDebugText 生成文字与透明底，再在
        // 呈现命令缓冲的 copy pass 里上传到独立纹理；呈现时只多一个
        // alpha 混合 quad。不依赖窗口的 SDL_Renderer，也不触碰引擎纹理。
        struct GpuFpsOverlay {
            SDL_Surface *surface = nullptr;
            SDL_Renderer *renderer = nullptr;
            SDL_GPUTexture *texture = nullptr;
            SDL_GPUTransferBuffer *transfer = nullptr;

            bool Create(SDL_GPUDevice *dev) {
                if(!dev)
                    return false;
                surface = SDL_CreateSurface(kFpsOverlayWidth, kFpsOverlayHeight,
                                            SDL_PIXELFORMAT_RGBA32);
                if(!surface)
                    return false;
                renderer = SDL_CreateSoftwareRenderer(surface);
                if(!renderer)
                    return false;
                SDL_GPUTextureCreateInfo ti{};
                ti.type = SDL_GPU_TEXTURETYPE_2D;
                ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                ti.usage = SDL_GPU_TEXTUREUSAGE_SAMPLER;
                ti.width = kFpsOverlayWidth;
                ti.height = kFpsOverlayHeight;
                ti.layer_count_or_depth = 1;
                ti.num_levels = 1;
                ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
                texture = SDL_CreateGPUTexture(dev, &ti);
                if(!texture)
                    return false;
                SDL_GPUTransferBufferCreateInfo bi{};
                bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_UPLOAD;
                bi.size = static_cast<Uint32>(kFpsOverlayWidth) *
                    static_cast<Uint32>(kFpsOverlayHeight) * 4u;
                transfer = SDL_CreateGPUTransferBuffer(dev, &bi);
                return transfer != nullptr;
            }

            void Destroy(SDL_GPUDevice *dev) {
                if(dev && transfer)
                    SDL_ReleaseGPUTransferBuffer(dev, transfer);
                transfer = nullptr;
                if(dev && texture)
                    SDL_ReleaseGPUTexture(dev, texture);
                texture = nullptr;
                // renderer 引用 surface，先销毁 renderer。
                if(renderer)
                    SDL_DestroyRenderer(renderer);
                renderer = nullptr;
                if(surface)
                    SDL_DestroySurface(surface);
                surface = nullptr;
            }

            bool Render(const char *text) {
                if(!renderer || !surface)
                    return false;
                const float textWidth = static_cast<float>(
                    std::strlen(text) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE);
                if(!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 0) ||
                   !SDL_RenderClear(renderer))
                    return false;
                const SDL_FRect background{
                    kFpsOverlayBackgroundX, kFpsOverlayBackgroundY,
                    textWidth + (kFpsOverlayTextX - kFpsOverlayBackgroundX) * 2,
                    kFpsOverlayBackgroundHeight
                };
                if(!SDL_SetRenderDrawColor(renderer, 0, 0, 0, 255) ||
                   !SDL_RenderFillRect(renderer, &background) ||
                   !SDL_SetRenderDrawColor(renderer, kFpsOverlayColorR,
                                           kFpsOverlayColorG, kFpsOverlayColorB,
                                           255) ||
                   !SDL_RenderDebugText(renderer, kFpsOverlayTextX,
                                        kFpsOverlayTextY, text))
                    return false;
                // 对 surface 的软件 renderer 没有窗口，SDL_RenderPresent 会
                // 失败；SDL_FlushRenderer 才是把命令落到 surface 的调用。
                return SDL_FlushRenderer(renderer);
            }

            bool Upload(SDL_GPUDevice *dev, SDL_GPUCommandBuffer *cmd) {
                if(!dev || !cmd || !surface || !surface->pixels || !texture ||
                   !transfer)
                    return false;
                const Uint32 rowBytes =
                    static_cast<Uint32>(kFpsOverlayWidth) * 4u;
                // 调用方已回收上一帧 fence，因此这里不需要 cycle。
                void *mapped = SDL_MapGPUTransferBuffer(dev, transfer, false);
                if(!mapped)
                    return false;
                const auto *src = static_cast<const Uint8 *>(surface->pixels);
                auto *dst = static_cast<Uint8 *>(mapped);
                for(int y = 0; y < kFpsOverlayHeight; ++y)
                    std::memcpy(
                        dst + static_cast<std::size_t>(y) * rowBytes,
                        src + static_cast<std::size_t>(y) * surface->pitch,
                        rowBytes);
                SDL_UnmapGPUTransferBuffer(dev, transfer);

                // copy pass 必须在呈现的 render pass 开始之前结束。
                SDL_GPUCopyPass *copy = frame_stats::BeginGPUCopyPass(cmd);
                if(!copy)
                    return false;
                SDL_GPUTextureTransferInfo source{};
                source.transfer_buffer = transfer;
                source.pixels_per_row = kFpsOverlayWidth;
                source.rows_per_layer = kFpsOverlayHeight;
                SDL_GPUTextureRegion destination{};
                destination.texture = texture;
                destination.w = kFpsOverlayWidth;
                destination.h = kFpsOverlayHeight;
                destination.d = 1;
                if(auto *stats = frame_stats::current)
                    stats->gpu.uploadBytes += rowBytes * kFpsOverlayHeight;
                SDL_UploadToGPUTexture(copy, &source, &destination, false);
                SDL_EndGPUCopyPass(copy);
                return true;
            }
        };

        class Window;
        void PumpFrame();
        Window *focusedWindow = nullptr;
        Window *modalWindow = nullptr;

        // Android 的 Activity 只有一个
        // Surface。脚本窗口保留各自的帧和输入状态。
        struct AndroidSurface {
            std::weak_ptr<SDL_Window> native;
            std::vector<Window *> visible;
        };

        class Window final : public iWindowLayer,
                             public std::enable_shared_from_this<Window> {
            using WindowPtr = std::shared_ptr<SDL_Window>;
            using RendererPtr =
                std::unique_ptr<SDL_Renderer, decltype(&SDL_DestroyRenderer)>;
            using TexturePtr =
                std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>;

            struct VideoTrack {
                video::FrameCallback advance;
                TexturePtr picture{ nullptr, SDL_DestroyTexture };
                // GPU 呈现：SDL_Renderer 的 IYUV 平面纹理用不了，视频帧先按
                // SDL 的 YUV→RGBA 公式转成 RGBA 再上传到 GPU 纹理，呈现时
                // 与主画面一起画进 swapchain。
                std::unique_ptr<krkr::sdl::gpu::Texture> gpuPicture;
                std::vector<std::uint8_t> gpuPlanes;
                std::vector<std::uint8_t> gpuRgba;
                SDL_FRect bounds{};
                bool visible = true;
                bool pictureVisible = true;
            };

            struct Contact {
                SDL_TouchID device;
                SDL_FingerID finger;
                tjs_int id;
                SDL_FPoint start;
                SDL_FPoint position;
            };

            class TouchInput final : public tTVPBaseInputEvent {
                inline static tTVPUniqueTagForInputEvent tag;
                std::weak_ptr<Window> owner;
                std::optional<SDL_TouchFingerEvent> event;

            public:
                TouchInput(Window &window,
                           std::optional<SDL_TouchFingerEvent> sample) :
                    tTVPBaseInputEvent(window.native, tag),
                    owner(window.shared_from_this()), event(sample) {}

                void Deliver() const override {
                    if(auto window = owner.lock(); window && window->Live()) {
                        if(event)
                            window->DeliverTouch(*event);
                        else
                            window->CancelTouches();
                    }
                }
            };

            class VideoPresentation final : public video::Presentation {
                std::weak_ptr<Window> owner;
                std::shared_ptr<VideoTrack> track;

            public:
                VideoPresentation(Window &window,
                                  video::FrameCallback onFrame) :
                    owner(window.shared_from_this()),
                    track(std::make_shared<VideoTrack>()) {
                    track->advance = std::move(onFrame);
                    window.videos.push_back(track);
                }

                ~VideoPresentation() override {
                    if(auto window = owner.lock()) {
                        track->advance = {};
                        track->picture.reset();
                        auto &videos = window->videos;
                        videos.erase(
                            std::remove(videos.begin(), videos.end(), track),
                            videos.end());
                        window->dirty = true;
                    }
                }

                void SetVisible(bool visible) override {
                    if(track->visible == visible)
                        return;
                    track->visible = visible;
                    if(auto window = owner.lock())
                        window->dirty = true;
                }

                void SetPictureVisible(bool visible) override {
                    if(track->pictureVisible == visible)
                        return;
                    track->pictureVisible = visible;
                    if(auto window = owner.lock())
                        window->dirty = true;
                }

                void Present(const video::Yuv420Frame &frame,
                             const video::Bounds &bounds) override {
                    auto window = owner.lock();
                    if(!window || !window->Live())
                        return;
                    if(window->gpuMode) {
                        window->PresentVideoGpu(*track, frame, bounds);
                        return;
                    }
                    auto &picture = track->picture;
                    if(!picture || picture->w != frame.width ||
                       picture->h != frame.height) {
                        picture.reset(SDL_CreateTexture(
                            window->renderer.get(), SDL_PIXELFORMAT_IYUV,
                            SDL_TEXTUREACCESS_STREAMING, frame.width,
                            frame.height));
                        check(picture != nullptr);
                    }
                    check(SDL_UpdateYUVTexture(
                        picture.get(), nullptr, frame.y, frame.width, frame.u,
                        (frame.width + 1) / 2, frame.v, (frame.width + 1) / 2));
                    track->bounds = { float(bounds.left), float(bounds.top),
                                      float(bounds.width),
                                      float(bounds.height) };
                    window->dirty = true;
                }
            };

            tTJSNI_Window *native;
            Gamepads &gamepads;
            AndroidSurface &surface;
            WindowPtr window;
            RendererPtr renderer{ nullptr, SDL_DestroyRenderer };
            // GPU 呈现模式：窗口由 SDL_GPU 独占，此时 renderer 为空。
            bool gpuMode = false;
            // 借用的共享设备（引擎合成与窗口呈现共用同一台 SDL_GPUDevice）。
            // 所有权在 SdlGpu.cpp，窗口关闭时只解除认领，绝不 Reset。
            krkr::sdl::gpu::Device *gpuDevice = nullptr;
            // 引擎交来 CPU 帧（软件合成或跨设备）时，先上传成 GPU 纹理再呈现。
            std::unique_ptr<krkr::sdl::gpu::Texture> gpuUpload;
            std::vector<std::uint8_t> gpuUploadStaging;
            // 同设备上的 GPU 读写按提交顺序执行。每次呈现独立保活源纹理，
            // 涉及宿主可写上传缓冲或叠加层时仍在复用前排空。
            struct PendingPresent {
                SDL_GPUFence *fence = nullptr;
                render::TextureLease source;
                bool overlap = false;
            } pendingPresents[2];
            unsigned presentHead = 0, presentCount = 0;
            const bool doublePresent =
                krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_DOUBLE_PRESENT", false);
            bool CanOverlapPresent() const {
                return doublePresent &&
                    (!presentCount || pendingPresents[presentHead].overlap) &&
                    dynamic_cast<gpu::HybridTexture *>(lastSource) &&
                    gpuSourceTexture && !gpuUpload && !showFps &&
                    videos.empty() && !showKeyboardCursor;
            }
            // FPS 叠加层（仅 showFps && gpuMode 时分配）：文字 surface 的内容
            // 只在整数变化时重画，pending 表示下一次有效呈现前需要先上传。
            GpuFpsOverlay gpuFps;
            bool fpsOverlayPending = false;
            bool fpsOverlayHasContent = false;
            bool fpsOverlayErrorLogged = false;
            // 虚拟光标：软件后端用 SDL_RenderLines，GPU 模式预生成一张带透明
            // 边缘的小 RGBA 纹理再按 alpha 叠上去。
            std::unique_ptr<krkr::sdl::gpu::Texture> cursorTexture;
            std::vector<std::uint8_t> cursorPixels;
            int cursorWidth = 0, cursorHeight = 0;
            void *gpuSourceTexture = nullptr;
            unsigned gpuSourceWidth = 0;
            unsigned gpuSourceHeight = 0;
            render::TextureLease gpuSourceLease;
            // 最近一次引擎帧的来源，供参考帧截取（与呈现后端无关）。
            render::TextureLease lastSourceLease;
            iTVPTexture2D *lastSource = nullptr;
            TexturePtr texture{ nullptr, SDL_DestroyTexture };
            std::vector<std::shared_ptr<VideoTrack>> videos;
            std::vector<ttstr> droppedFiles;
            Uint64 lastVideoTick = SDL_GetTicksNS();
            std::string caption = "krkr2";
            int width = 640, height = 480;
            int layerWidth = 640, layerHeight = 480;
            unsigned textureWidth = 0, textureHeight = 0;
            int mouseX = 0, mouseY = 0;
            bool visible = false, focused = false, minimized = false;
            bool pointerInside = false;
            bool dirty = true, closePending = false;
            const bool wayland = UsesWayland();
            const bool android = UsesAndroid();
            // Android 的原生 Surface 始终全屏，脚本窗口各自从窗口模式开始。
            bool scriptFullScreen = false;
            const std::shared_ptr<const settings::Settings> active =
                settings::CurrentSettings();
            const bool showFps = active && active->render.showFps;
            FrameRates rates{ SDL_GetTicksNS() };
#if defined(TVP_PLATFORM_ANDROID)
            int requestedLeft = 0, requestedTop = 0;
            const float cursorScale = std::clamp(
                active ? active->android.cursorScale : 0.5f, 0.0f, 1.0f);
#endif
            bool drawableCommitPending = wayland;
            bool programClosing = false;
            std::array<tjs_uint16, SDL_SCANCODE_COUNT> heldKeys{};
            std::array<bool, SDL_SCANCODE_COUNT> mouseKeyBindings{};
            std::bitset<0x200> padMouseKeys;
            unsigned heldPadKeys = 0;
            std::array<bool, 5> physicalButtons{};
            std::array<bool, 2> keyboardButtons{};
            bool touchMousePressed = false;
            bool mouseKeysEnabled = false;
            bool showKeyboardCursor = false;
            std::optional<input::PointerPixel> keyboardWarp;
            Uint64 nextMouseKeyStep = 0;
            std::optional<SDL_FPoint> leftPress;
            float wheelRemainder = 0;
            tTVPImeMode defaultIme = imDisable, imeMode = imDisable;
            std::optional<SDL_Rect> attention;
            VelocityTracker mouseVelocity;
            VelocityTrackers touchVelocity;
            std::vector<Contact> contacts;
            tjs_int nextContact = 0;
            bool touchEnabled = false;
            bool scaling = false;
            bool rotating = false;
            tTVPBorderStyle borderStyle = bsSizeable;

            bool Front() const {
                return !android ||
                    (!surface.visible.empty() &&
                     surface.visible.back() == this);
            }

            void RemoveFromSurface() {
                auto &stack = surface.visible;
                stack.erase(std::remove(stack.begin(), stack.end(), this),
                            stack.end());
            }

            void SelectSurface(bool show) {
                bool wasFront = Front();
                RemoveFromSurface();
                if(show)
                    surface.visible.push_back(this);
                if((show || wasFront) && !surface.visible.empty()) {
                    auto *next = surface.visible.back();
                    auto flags = SDL_GetWindowFlags(window.get());
                    next->minimized = flags & SDL_WINDOW_MINIMIZED;
                    next->dirty = true;
                    next->SetFocused(flags & SDL_WINDOW_INPUT_FOCUS);
                }
            }

        public:
            ~Window() override {
                if(android)
                    RemoveFromSurface();
                ShutdownGpu();
            }

            Window(tTJSNI_Window *owner, Gamepads &pads,
                   AndroidSurface &activity) :
                native(owner), gamepads(pads), surface(activity) {
                SDL_WindowFlags flags = SDL_WINDOW_RESIZABLE |
                    SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY;
                if(android)
                    flags |= SDL_WINDOW_FULLSCREEN | SDL_WINDOW_VULKAN;
                if(android)
                    window = surface.native.lock();
                const bool reuse = bool(window);
                if(!reuse) {
                    window.reset(
                        SDL_CreateWindow(caption.c_str(), width, height, flags),
                        SDL_DestroyWindow);
                    check(window != nullptr);
                    if(android)
                        surface.native = window;
                }
                // Android 和 Cocoa 直接呈现共享 GPU 设备的合成帧。
                // 请求 GPU 呈现后，设备或窗口认领失败时不回退。
                if(GpuPresentRequested()) {
                    auto *shared = krkr::sdl::gpu::AcquireSharedDevice();
                    // 诊断/单测注入（与 KRKR2_GPU_FORCE_UNAVAILABLE 同风格）：
                    // 强制呈现初始化失败，用来验证硬失败路径。
                    const bool forcedFail = krkr::sdl::EnvSwitchEnabled(
                        "KRKR2_GPU_PRESENT_FORCE_FAIL", false);
                    if(!forcedFail && shared &&
                       (reuse ||
                        SDL_ClaimWindowForGPUDevice(
                            static_cast<SDL_GPUDevice *>(shared->Handle()),
                            window.get()))) {
                        gpuDevice = shared;
                        gpuMode = true;
                        // 句柄与 [gpu] shared ... 那行相同，用来核对引擎
                        // 合成与呈现确实是同一台设备。
                        G_CoreLog.info("SDL3 video={}, presenter=sdlgpu({}), "
                                       "device={}",
                                       SDL_GetCurrentVideoDriver(),
                                       gpuDevice->DriverName(),
                                       gpuDevice->Handle());
                    } else {
                        // 共享设备可能已被引擎创建过：这里不能 Reset。
                        const std::string why = forcedFail
                            ? std::string("forced by "
                                          "KRKR2_GPU_PRESENT_FORCE_FAIL")
                            : shared ? shared->LastError()
                                     : krkr::sdl::gpu::SharedDeviceLastError();
                        G_CoreLog.error(
                            "sdlgpu present unavailable: {} (GPU presentation "
                            "is required and SDL_Renderer fallback is removed; "
                            "t23/F8)",
                            why);
                        // 决定第 5 条要求"以非零码结束"：窗口在启动脚本里创建，
                        // 这里的异常会被脚本管理器捕获并继续（最终 exit
                        // 0），所以 呈现初始化失败必须直接以非零码退出。
                        std::fprintf(stderr,
                                     "GPU presentation unavailable: %s\n",
                                     why.c_str());
                        std::fflush(stderr);
                        std::exit(krkr::launch::FinishDesktopLaunch(1));
                    }
                }
                if(!gpuMode) {
                    const char *driver =
                        wayland ? "opengles2,opengl" : "software";
                    renderer.reset(SDL_CreateRenderer(window.get(), driver));
                    check(renderer != nullptr);
                }
                if(showFps && gpuMode) {
                    auto *dev =
                        static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                    if(gpuFps.Create(dev) && gpuFps.Render(rates.text)) {
                        fpsOverlayPending = true;
                    } else {
                        G_CoreLog.error("FPS overlay unavailable: {}",
                                        SDL_GetError());
                        gpuFps.Destroy(dev);
                    }
                }
                SetPaintBoxSize(layerWidth, layerHeight);
#if defined(TVP_PLATFORM_ANDROID)
                SetUseMouseKey(active && active->android.virtualMouse);
#endif
                krkr::launch::CaptureLogWindow(window.get());
                if(!gpuMode)
                    G_CoreLog.info("SDL3 video={}, renderer={}",
                                   SDL_GetCurrentVideoDriver(),
                                   SDL_GetRendererName(renderer.get()));
            }

            // 供主循环的验证钩子（固定尺寸、合成输入）使用。
            SDL_Window *Native() const { return window.get(); }
            tTJSNI_Window *EngineWindow() const { return native; }
            bool Live() const { return native != nullptr; }
            bool Main() const { return Live() && native->IsMainWindow(); }
#if KRKR2_ENABLE_UI_TEST_DRIVER
            SDL_WindowID Id() const { return SDL_GetWindowID(window.get()); }
#endif
            bool Owns(SDL_Window *candidate) const {
                return Front() && candidate && candidate == window.get();
            }
            std::unique_ptr<video::Presentation>
            CreateVideoPresentation(video::FrameCallback onFrame) {
                return std::make_unique<VideoPresentation>(*this,
                                                           std::move(onFrame));
            }
            void SetPaintBoxSize(tjs_int w, tjs_int h) override {
                if(w <= 0 || h <= 0)
                    return;
                layerWidth = w;
                layerHeight = h;
                UpdatePresentation();
                dirty = true;
            }
            bool GetFormEnabled() override {
                return Live() && visible &&
                    (!modalWindow || modalWindow == this);
            }
            void SetDefaultMouseCursor() override {
                SDL_SetCursor(SDL_GetDefaultCursor());
            }
            void GetCursorPos(tjs_int &x, tjs_int &y) override {
                x = mouseX;
                y = mouseY;
            }
            void SetCursorPos(tjs_int x, tjs_int y) override {
                float windowX, windowY;
                if(gpuMode) {
                    const auto px = WindowPoint(static_cast<float>(x),
                                                static_cast<float>(y));
                    windowX = static_cast<float>(px.x);
                    windowY = static_cast<float>(px.y);
                } else {
                    check(SDL_RenderCoordinatesToWindow(renderer.get(), x, y,
                                                        &windowX, &windowY));
                }
                SDL_WarpMouseInWindow(window.get(), windowX, windowY);
                mouseX = x;
                mouseY = y;
            }
            void SetHintText(const ttstr &) override {}
            void SetAttentionPoint(tjs_int x, tjs_int y,
                                   const tTVPFont *font) override {
                attention =
                    SDL_Rect{ x, y, 1, font ? std::max(1, font->Height) : 1 };
                UpdateAttentionPoint();
            }
            void DisableAttentionPoint() override {
                attention.reset();
                UpdateAttentionPoint();
            }
            void ZoomRectangle(tjs_int &left, tjs_int &top, tjs_int &right,
                               tjs_int &bottom) override {
                const auto first = WindowPoint(left, top);
                const auto last = WindowPoint(right, bottom);
                left = first.x;
                top = first.y;
                right = last.x;
                bottom = last.y;
            }
            void BringToFront() override {
                if(android) {
                    if(visible)
                        SelectSurface(true);
                    return;
                }
                check(SDL_RaiseWindow(window.get()));
            }
            void ShowWindowAsModal() override {
                if(modalWindow == this)
                    TVPThrowExceptionMessage(TJS_W("Window is already modal"));
                auto lifetime = shared_from_this();
                auto previousFocus = focusedWindow && focusedWindow != this
                    ? focusedWindow->shared_from_this()
                    : nullptr;
                if(previousFocus)
                    previousFocus->SetFocused(false);
                auto *previousModal = std::exchange(modalWindow, this);
                try {
                    SetVisible(true);
                    BringToFront();
                    while(Live() && GetVisible() && !Application->IsTarminate())
                        PumpFrame();
                } catch(...) {
                    modalWindow = previousModal;
                    throw;
                }
                modalWindow = previousModal;
                if(previousFocus && previousFocus->GetFormEnabled()) {
                    previousFocus->BringToFront();
                    previousFocus->SetFocused(
                        previousFocus->Owns(SDL_GetKeyboardFocus()));
                }
            }
            bool GetVisible() override { return visible; }
            void SetVisible(bool value) override {
                if(visible == value)
                    return;
                if(!android || (value && surface.visible.empty()) ||
                   (!value && Front() && surface.visible.size() == 1))
                    check(value ? SDL_ShowWindow(window.get())
                                : SDL_HideWindow(window.get()));
                if(android)
                    SelectSurface(value);
                UpdateVisibility(value);
            }
            const char *GetCaption() override { return caption.c_str(); }
            void SetCaption(const std::string &value) override {
                check(SDL_SetWindowTitle(window.get(), value.c_str()));
                if(Main())
                    krkr::launch::Title(value);
                caption = value;
            }
            void SetWidth(tjs_int w) override { SetSize(w, height); }
            void SetHeight(tjs_int h) override { SetSize(width, h); }
            void SetSize(tjs_int w, tjs_int h) override {
                // Android owns the surface size; keep the script window's
                // requested size separately from the native drawable.
                if(!android)
                    check(SDL_SetWindowSize(window.get(), w, h));
                else if(w <= 0 || h <= 0)
                    TVPThrowExceptionMessage(
                        TJS_W("Window size must be positive"));
                width = w;
                height = h;
            }
            void GetSize(tjs_int &w, tjs_int &h) override {
                w = width;
                h = height;
            }
            tjs_int GetWidth() const override { return width; }
            tjs_int GetHeight() const override { return height; }
            void GetWinSize(tjs_int &w, tjs_int &h) override {
                if(android)
                    check(SDL_GetWindowSize(window.get(), &w, &h));
                else
                    GetSize(w, h);
            }
            void SetPosition(tjs_int x, tjs_int y) override {
#if defined(TVP_PLATFORM_ANDROID)
                requestedLeft = x;
                requestedTop = y;
#else
                check(SDL_SetWindowPosition(window.get(), x, y));
#endif
            }
            void SetLeft(tjs_int x) override { SetPosition(x, GetTop()); }
            void SetTop(tjs_int y) override { SetPosition(GetLeft(), y); }
            tjs_int GetLeft() const override {
#if defined(TVP_PLATFORM_ANDROID)
                return requestedLeft;
#else
                int x;
                check(SDL_GetWindowPosition(window.get(), &x, nullptr));
                return x;
#endif
            }
            tjs_int GetTop() const override {
#if defined(TVP_PLATFORM_ANDROID)
                return requestedTop;
#else
                int y;
                check(SDL_GetWindowPosition(window.get(), nullptr, &y));
                return y;
#endif
            }
            void SetMinSize(tjs_int w, tjs_int h) override {
                // SDL records Android size constraints even though the final
                // native resize cannot be performed on this Activity.
                const bool applied =
                    SDL_SetWindowMinimumSize(window.get(), w, h);
                check(applied ||
                      (android && w == GetMinWidth() && h == GetMinHeight()));
            }
            void SetMaxSize(tjs_int w, tjs_int h) override {
                const bool applied =
                    SDL_SetWindowMaximumSize(window.get(), w, h);
                check(applied ||
                      (android && w == GetMaxWidth() && h == GetMaxHeight()));
            }
            void SetMinWidth(tjs_int w) override {
                SetMinSize(w, GetMinHeight());
            }
            void SetMinHeight(tjs_int h) override {
                SetMinSize(GetMinWidth(), h);
            }
            void SetMaxWidth(tjs_int w) override {
                SetMaxSize(w, GetMaxHeight());
            }
            void SetMaxHeight(tjs_int h) override {
                SetMaxSize(GetMaxWidth(), h);
            }
            tjs_int GetMinWidth() const override {
                int w;
                check(SDL_GetWindowMinimumSize(window.get(), &w, nullptr));
                return w;
            }
            tjs_int GetMinHeight() const override {
                int h;
                check(SDL_GetWindowMinimumSize(window.get(), nullptr, &h));
                return h;
            }
            tjs_int GetMaxWidth() const override {
                int w;
                check(SDL_GetWindowMaximumSize(window.get(), &w, nullptr));
                return w;
            }
            tjs_int GetMaxHeight() const override {
                int h;
                check(SDL_GetWindowMaximumSize(window.get(), nullptr, &h));
                return h;
            }
            void SetBorderStyle(tTVPBorderStyle style) override {
                if(style < bsNone || style > bsSizeToolWin)
                    TVPThrowExceptionMessage(
                        TJS_W("Invalid window border style"));
                if(!android) {
                    check(SDL_SetWindowBordered(window.get(), style != bsNone));
                    check(SDL_SetWindowResizable(window.get(),
                                                 style == bsSizeable ||
                                                     style == bsSizeToolWin));
                }
                borderStyle = style;
            }
            tTVPBorderStyle GetBorderStyle() const override {
                return borderStyle;
            }
            void SetStayOnTop(bool enabled) override {
                check(SDL_SetWindowAlwaysOnTop(window.get(), enabled));
            }
            bool GetStayOnTop() const override {
                return SDL_GetWindowFlags(window.get()) &
                    SDL_WINDOW_ALWAYS_ON_TOP;
            }
            void SetFullScreenMode(bool enabled) override {
                if(android)
                    scriptFullScreen = enabled;
                else
                    check(SDL_SetWindowFullscreen(window.get(), enabled));
                dirty = true;
            }
            bool GetFullScreenMode() const override {
                if(android)
                    return scriptFullScreen;
                return SDL_GetWindowFlags(window.get()) & SDL_WINDOW_FULLSCREEN;
            }
            void SetFocusable(bool enabled) override {
                check(SDL_SetWindowFocusable(window.get(), enabled));
            }
            bool GetFocusable() const override {
                return !(SDL_GetWindowFlags(window.get()) &
                         SDL_WINDOW_NOT_FOCUSABLE);
            }
            void SetMouseCursorState(tTVPMouseCursorState state) override {
                MouseCursorState = state;
                if(showKeyboardCursor)
                    dirty = true;
                UpdateCursorVisibility();
            }
            void HideMouseCursor() override {
                if(MouseCursorState == mcsVisible)
                    SetMouseCursorState(mcsTempHidden);
            }
            void SetZoom(tjs_int numer, tjs_int denom) override {
                if(numer <= 0 || denom <= 0)
                    TVPThrowExceptionMessage(
                        TJS_W("Window zoom must be positive"));
                const auto scaledWidth =
                    static_cast<std::int64_t>(layerWidth) * numer / denom;
                const auto scaledHeight =
                    static_cast<std::int64_t>(layerHeight) * numer / denom;
                if(scaledWidth < 1 || scaledHeight < 1 ||
                   scaledWidth > std::numeric_limits<int>::max() ||
                   scaledHeight > std::numeric_limits<int>::max())
                    TVPThrowExceptionMessage(
                        TJS_W("Window zoom is out of range"));
                SetSize(static_cast<int>(scaledWidth),
                        static_cast<int>(scaledHeight));
                const auto gcd = std::gcd(numer, denom);
                ZoomNumer = numer / gcd;
                ZoomDenom = denom / gcd;
            }
            void UpdateDrawBuffer(iTVPTexture2D *source) override {
                if(!source)
                    return;
                lastSourceLease.ResetPresent(*source);
                lastSource = source;
                // 引擎交来的源纹理是双驻留纹理时，先把待上传的脏矩形冲上去。
                // GetPresentationFrame() 只检查"GPU 纹理是否存在"，CPU 侧新画的
                // 像素不会自动生效——不冲就会把上一帧的 GPU 内容当成这一帧呈现
                // （旧帧），而退回软件帧又要整帧上传（1280x720 = 3.6MB/帧）。
                // 冲脏矩形只搬真正变过的矩形，已经同步时是空操作。
                if(auto *hybrid =
                       dynamic_cast<krkr::sdl::gpu::HybridTexture *>(source)) {
                    hybrid->EnsureGpu();
                }
                auto presentation = source->GetPresentationFrame();
                if(gpuMode && !CanOverlapPresent() && !RetireGpuFrame())
                    throw std::runtime_error(SDL_GetError());
                if(std::holds_alternative<render::SdlGpuFrame>(presentation)) {
                    const auto *gpuFrame =
                        std::get_if<render::SdlGpuFrame>(&presentation);
                    // 默认窗口走 SDL_Renderer，用不了 GPU 句柄：改取软件帧
                    // （混合纹理内部会按需物化），不能就此不画。
                    if(!gpuMode) {
                        render::TransferSourceScope transferSource(
                            render::TransferSource::Present);
                        presentation = source->GetSoftwarePresentationFrame();
                    } else if(!gpuFrame->texture) {
                        return;
                    } else if(gpuFrame->device != SharedPresentDeviceHandle()) {
                        // 跨设备使用纹理是 SDL 的未定义行为（Metal 上常常"能
                        // 跑"）。帧里带了 device 就必须核对：不一致时记一条
                        // 日志并退回软件帧，而不是静默按 UB 走。
                        static bool warnedForeignFrame = false;
                        if(!warnedForeignFrame) {
                            warnedForeignFrame = true;
                            std::fprintf(
                                stderr,
                                "[gpu] 回退 present：SdlGpuFrame 的 device 不是"
                                "共享设备，改用软件帧\n");
                        }
                        {
                            render::TransferSourceScope transferSource(
                                render::TransferSource::Present);
                            presentation =
                                source->GetSoftwarePresentationFrame();
                        }
                    } else if(gpuFrame->width != source->GetWidth() ||
                              gpuFrame->height != source->GetHeight()) {
                        // 尺寸只写不读的后果是呈现 UV 与 letterbox 按错误尺寸
                        // 计算；先核对，不一致就退回软件帧而不是静默错位。
                        static bool warnedSizeMismatch = false;
                        if(!warnedSizeMismatch) {
                            warnedSizeMismatch = true;
                            std::fprintf(
                                stderr,
                                "[gpu] 回退 present：SdlGpuFrame 尺寸 %ux%u 与"
                                "纹理 %ux%u 不符，改用软件帧\n",
                                gpuFrame->width, gpuFrame->height,
                                source->GetWidth(), source->GetHeight());
                        }
                        {
                            render::TransferSourceScope transferSource(
                                render::TransferSource::Present);
                            presentation =
                                source->GetSoftwarePresentationFrame();
                        }
                    } else {
                        // 源纹理归引擎所有，只持呈现引用；呈现时直接用它的
                        // 句柄。
                        gpuSourceLease.ResetPresent(*source);
                        gpuSourceTexture = gpuFrame->texture;
                        gpuSourceWidth = gpuFrame->width;
                        gpuSourceHeight = gpuFrame->height;
                        gpuUpload.reset();
                        texture.reset();
                        textureWidth = 0;
                        textureHeight = 0;
                        dirty = true;
                        return;
                    }
                }
                if(!RetireGpuFrame())
                    throw std::runtime_error(SDL_GetError());
                gpuSourceLease.Reset();
                gpuSourceTexture = nullptr;
                const auto *frame =
                    std::get_if<render::RGBAFrame>(&presentation);
                if(!frame)
                    throw std::runtime_error(
                        "SDL3 requires a software RGBA frame");
                if(!frame->width || !frame->height)
                    return;
                if(frame->width > std::numeric_limits<int>::max() / 4u ||
                   frame->height >
                       static_cast<unsigned>(std::numeric_limits<int>::max()))
                    throw std::runtime_error("SDL3 frame is too large");
                if(gpuMode) {
                    // GPU 呈现：没有 SDL_Renderer 可上传，改用 GPU 纹理。
                    gpuSourceTexture = UploadSoftwareFrame(*frame);
                    if(gpuSourceTexture) {
                        texture.reset();
                        textureWidth = 0;
                        textureHeight = 0;
                        dirty = true;
                    }
                    return;
                }
                if(!texture || textureWidth != frame->width ||
                   textureHeight != frame->height) {
                    TexturePtr replacement(
                        SDL_CreateTexture(renderer.get(),
                                          SDL_PIXELFORMAT_RGBA32,
                                          SDL_TEXTUREACCESS_STREAMING,
                                          frame->width, frame->height),
                        SDL_DestroyTexture);
                    check(replacement != nullptr);
                    check(SDL_SetTextureBlendMode(replacement.get(),
                                                  SDL_BLENDMODE_NONE));
                    check(SDL_SetTextureScaleMode(replacement.get(),
                                                  SDL_SCALEMODE_NEAREST));
                    texture = std::move(replacement);
                    textureWidth = frame->width;
                    textureHeight = frame->height;
                }
                void *pixels;
                int pitch;
                check(SDL_LockTexture(texture.get(), nullptr, &pixels, &pitch));
                auto *row = static_cast<unsigned char *>(pixels);
                for(unsigned y = 0; y < frame->height; ++y)
                    std::memcpy(row + static_cast<std::ptrdiff_t>(pitch) * y,
                                frame->Row(y), 4u * frame->width);
                SDL_UnlockTexture(texture.get());
                dirty = true;
            }
            void InvalidateClose() override {
                if(focusedWindow == this) {
                    focusedWindow = nullptr;
                    gamepads.CancelInput();
                    input::sharedState().releaseAll();
                    if(!SDL_CursorVisible())
                        SDL_ShowCursor();
                }
                if(android)
                    SelectSurface(false);
                native = nullptr;
                for(const auto &video : videos) {
                    video->advance = {};
                    video->picture.reset();
                    video->gpuPicture.reset();
                }
                videos.clear();
                texture.reset();
                ShutdownGpu();
                renderer.reset();
                window.reset();
            }
            bool GetWindowActive() override {
                return GetFormEnabled() && focused && !minimized;
            }
            void HandleGamepadKey(const Gamepads::Transition &transition) {
                const auto key = transition.key;
                auto &state = input::sharedState();
                const auto button = input::mouseKeyButton(key);
                if(transition.down) {
                    state.press(key);
                    state.press(VK_PADANY);
                    ++heldPadKeys;
                    const bool asMouse = mouseKeysEnabled &&
                        (button || (key >= VK_PADLEFT && key <= VK_PADDOWN));
                    padMouseKeys[key] = asMouse;
                    if(!asMouse)
                        InternalKeyDown(key, ShiftFlags());
                    else if(button)
                        PressKeyboardMouseButton(button);
                    else
                        TickBeat();
                } else if(state.release(key)) {
                    if(--heldPadKeys == 0)
                        state.release(VK_PADANY);
                    if(!padMouseKeys[key]) {
                        TVPPostInputEvent(
                            new tTVPOnKeyUpInputEvent(native, key, ShiftFlags(),
                                                      transition.cancellation));
                    } else {
                        padMouseKeys.reset(key);
                        if(button)
                            ReleaseKeyboardButton(button,
                                                  transition.cancellation);
                    }
                }
            }
            void Close() override {
                if(!Live() || closePending)
                    return;
                auto lifetime = shared_from_this();
                auto *owner = native->GetOwnerNoAddRef();
                tTJSVariant canClose(true);
                static ttstr eventName(TJS_W("onCloseQuery"));
                closePending = programClosing = true;
                try {
                    TVPPostEvent(owner, owner, eventName, 0, TVP_EPT_IMMEDIATE,
                                 1, &canClose);
                } catch(...) {
                    closePending = programClosing = false;
                    throw;
                }
                closePending = programClosing = false;
            }
            void RequestClose() {
                if(!GetFormEnabled() || closePending)
                    return;
                closePending = true;
                TVPPostInputEvent(new tTVPOnCloseInputEvent(native));
            }
            void OnCloseQueryCalled(bool allowed) override {
                if(!closePending)
                    return;
                closePending = false;
                if(allowed && native) {
                    if(modalWindow == this || (!programClosing && !Main())) {
                        SetVisible(false);
                        return;
                    }
                    if(!programClosing && Main())
                        krkr::launch::Event("user_close");
                    auto *owner = native->GetOwnerNoAddRef();
                    owner->Invalidate(0, nullptr, nullptr, owner);
                }
            }
            void InternalKeyDown(tjs_uint16 key, tjs_uint32 shift) override {
                TVPPostInputEvent(
                    new tTVPOnKeyDownInputEvent(native, key, shift));
            }
            void OnKeyUp(tjs_uint16 key, int shift) override {
                TVPPostInputEvent(
                    new tTVPOnKeyUpInputEvent(native, key, shift));
            }
            void OnKeyPress(tjs_uint16 key, int, bool, bool) override {
                if(mouseKeysEnabled && input::mouseKeyButton(key))
                    return;
                TVPPostInputEvent(new tTVPOnKeyPressInputEvent(native, key));
            }
            tTVPImeMode GetDefaultImeMode() const override {
                return defaultIme;
            }
            void SetDefaultImeMode(tTVPImeMode mode, bool reset) override {
                defaultIme = mode;
                if(reset)
                    ResetImeMode();
            }
            void SetImeMode(tTVPImeMode mode) override {
                if(mode == imDontCare)
                    return;
                imeMode = mode;
                UpdateTextInput();
            }
            void ResetImeMode() override { SetImeMode(defaultIme); }
            void UpdateWindow(tTVPUpdateType) override {
                RequestRepaint();
                TVPDeliverWindowUpdateEvents();
            }
            void SetVisibleFromScript(bool value) override {
                SetVisible(value);
            }
            void SetUseMouseKey(bool enabled) override {
                if(mouseKeysEnabled == enabled)
                    return;
                mouseKeysEnabled = enabled;
                nextMouseKeyStep = 0;
                if(enabled)
                    return;
                StopKeyboardCursor();
                for(std::size_t index = 0; index < keyboardButtons.size();
                    ++index)
                    if(std::exchange(keyboardButtons[index], false))
                        UpdateMouseButton(index, 1, true);
            }
            bool GetUseMouseKey() const override { return mouseKeysEnabled; }
            void ResetMouseVelocity() override { mouseVelocity.clear(); }
            void ResetTouchVelocity(tjs_int id) override {
                touchVelocity.end(id);
            }
            void SetEnableTouch(bool enabled) override {
                if(touchEnabled && !enabled)
                    QueueTouchCancellation();
                if(enabled && std::exchange(touchMousePressed, false))
                    UpdateMouseButton(mbLeft, 1, true);
                touchEnabled = enabled;
            }
            bool GetEnableTouch() const override { return touchEnabled; }
            bool HasTouchDevice() const override {
                int count = 0;
                auto *devices = SDL_GetTouchDevices(&count);
                bool supported = false;
                for(int i = 0; devices && i < count; ++i)
                    if(SDL_GetTouchDeviceType(devices[i]) ==
                       SDL_TOUCH_DEVICE_DIRECT) {
                        supported = true;
                        break;
                    }
                SDL_free(devices);
                return supported;
            }
            tjs_int GetTouchPointCount() const override {
                return static_cast<tjs_int>(contacts.size());
            }
            tjs_real GetTouchPointStartX(tjs_int index) const override {
                const auto *contact = ContactAt(index);
                return contact ? contact->start.x : 0;
            }
            tjs_real GetTouchPointStartY(tjs_int index) const override {
                const auto *contact = ContactAt(index);
                return contact ? contact->start.y : 0;
            }
            tjs_real GetTouchPointX(tjs_int index) const override {
                const auto *contact = ContactAt(index);
                return contact ? contact->position.x : 0;
            }
            tjs_real GetTouchPointY(tjs_int index) const override {
                const auto *contact = ContactAt(index);
                return contact ? contact->position.y : 0;
            }
            tjs_int GetTouchPointID(tjs_int index) const override {
                const auto *contact = ContactAt(index);
                return contact ? contact->id : 0;
            }
            bool GetTouchVelocity(tjs_int id, float &x, float &y,
                                  float &speed) const override {
                return touchVelocity.getVelocity(id, x, y, speed);
            }
            bool GetMouseVelocity(float &x, float &y,
                                  float &speed) const override {
                if(!mouseVelocity.getVelocity(x, y)) {
                    speed = 0;
                    return false;
                }
                speed = std::hypot(x, y);
                return true;
            }
            void TickVideos(Uint64 now) {
                // 视频帧会覆盖上一帧上传过的 GPU 纹理，先等上一帧提交完成。
                if(gpuMode && !videos.empty() && !RetireGpuFrame())
                    return;
                const auto elapsed = now - std::exchange(lastVideoTick, now);
                const auto snapshot = videos;
                for(const auto &video : snapshot)
                    if(auto advance = video->advance)
                        advance(static_cast<float>(elapsed) /
                                SDL_NS_PER_SECOND);
            }

            void TickBeat() override {
                if(!mouseKeysEnabled || !GetWindowActive())
                    return;
                const auto now = SDL_GetTicks();
                if(now < nextMouseKeyStep)
                    return;
                const auto down = [&](tjs_uint16 key) {
                    for(std::size_t i = 0; i < heldKeys.size(); ++i)
                        if(mouseKeyBindings[i] && heldKeys[i] == key)
                            return 1;
                    return 0;
                };
                const int step = (ShiftFlags() & ssShift) ? 8 : 2;
                const int dx = ((down(0x27) || padMouseKeys[VK_PADRIGHT]) -
                                (down(0x25) || padMouseKeys[VK_PADLEFT])) *
                    step;
                const int dy = ((down(0x28) || padMouseKeys[VK_PADDOWN]) -
                                (down(0x26) || padMouseKeys[VK_PADUP])) *
                    step;
                if(dx || dy) {
                    nextMouseKeyStep = now + 24;
                    MoveKeyboardCursor(dx, dy);
                }
            }

            void DrawFpsSoftware() {
                const char *text = rates.text;
                const float textWidth = static_cast<float>(
                    std::strlen(text) * SDL_DEBUG_TEXT_FONT_CHARACTER_SIZE);
                const SDL_FRect background{
                    kFpsOverlayBackgroundX, kFpsOverlayBackgroundY,
                    textWidth + (kFpsOverlayTextX - kFpsOverlayBackgroundX) * 2,
                    kFpsOverlayBackgroundHeight
                };
                float previousScaleX = 1.0f, previousScaleY = 1.0f;
                check(SDL_GetRenderScale(renderer.get(), &previousScaleX,
                                         &previousScaleY));
                check(SDL_SetRenderScale(
                    renderer.get(),
                    previousScaleX * static_cast<float>(kFpsOverlayScale),
                    previousScaleY * static_cast<float>(kFpsOverlayScale)));
                check(SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255));
                check(SDL_RenderFillRect(renderer.get(), &background));
                check(SDL_SetRenderDrawColor(renderer.get(), kFpsOverlayColorR,
                                             kFpsOverlayColorG,
                                             kFpsOverlayColorB, 255));
                check(SDL_RenderDebugText(renderer.get(), kFpsOverlayTextX,
                                          kFpsOverlayTextY, text));
                check(SDL_SetRenderScale(renderer.get(), previousScaleX,
                                         previousScaleY));
            }

            void RecordUpdate(Uint64 elapsed) { rates.RecordUpdate(elapsed); }

            void TickFps(bool swap) {
                if(!showFps || !swap || !rates.Sample(SDL_GetTicksNS()))
                    return;
                // 即使引擎没有新画面，数值变化也要触发一次窗口重绘；这在
                // !dirty 提前返回之前执行。
                dirty = true;
                if(!gpuMode)
                    return;
                if(gpuFps.Render(rates.text)) {
                    fpsOverlayPending = true;
                } else if(!fpsOverlayErrorLogged) {
                    fpsOverlayErrorLogged = true;
                    G_CoreLog.error("FPS overlay update failed: {}",
                                    SDL_GetError());
                }
            }

            void Present(bool swap = true) {
                TickFps(swap);
                if(!Live() || !Front() || !visible || minimized || !dirty)
                    return;
                if(gpuMode) {
                    KRKR2_ZONE("engine.present.gpu");
                    if(PresentGpu(swap) && swap && showFps)
                        ++rates.presented;
                    return;
                }
                KRKR2_ZONE("engine.present.sdl");
                check(SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0, 255));
                check(SDL_RenderClear(renderer.get()));
                if(texture) {
                    const SDL_FRect crop{ 0, 0,
                                          static_cast<float>(std::min<unsigned>(
                                              layerWidth, textureWidth)),
                                          static_cast<float>(std::min<unsigned>(
                                              layerHeight, textureHeight)) };
                    check(SDL_RenderTexture(renderer.get(), texture.get(),
                                            &crop, nullptr));
                }
                if(!videos.empty() || showKeyboardCursor) {
                    const SDL_Rect clip{ 0, 0, layerWidth, layerHeight };
                    check(SDL_SetRenderClipRect(renderer.get(), &clip));
                    for(const auto &video : videos) {
                        if(video->visible && video->pictureVisible &&
                           video->picture && video->bounds.w > 0 &&
                           video->bounds.h > 0)
                            check(SDL_RenderTexture(renderer.get(),
                                                    video->picture.get(),
                                                    nullptr, &video->bounds));
                    }
                    if(showKeyboardCursor && MouseCursorState == mcsVisible) {
#if defined(TVP_PLATFORM_ANDROID)
                        const float size = 6.0f + cursorScale * 18.0f;
#else
                        constexpr float size = 12.0f;
#endif
                        const SDL_FPoint pointer[] = {
                            { float(mouseX), mouseY + size },
                            { float(mouseX), float(mouseY) },
                            { mouseX + size * (2.0f / 3.0f),
                              mouseY + size * (2.0f / 3.0f) },
                        };
                        check(SDL_SetRenderDrawColor(renderer.get(), 255, 255,
                                                     255, 255));
                        check(SDL_RenderLines(renderer.get(), pointer, 3));
                    }
                    check(SDL_SetRenderClipRect(renderer.get(), nullptr));
                }
                if(showFps && swap) {
                    DrawFpsSoftware();
                }
                if(swap) {
                    check(SDL_RenderPresent(renderer.get()));
                    ReportFrame();
                    if(showFps)
                        ++rates.presented;
                }
                // Mesa may have acquired the previous Wayland buffer before
                // the resize. Commit again with the newly allocated buffer.
                dirty = std::exchange(drawableCommitPending, false);
            }

            // 与 SDL_LOGICAL_PRESENTATION_LETTERBOX 一致的等比居中矩形。
            // 参数是**物理像素**（swapchain / 离屏目标空间），不是输入事件的
            // 逻辑坐标；输入映射见 LayerPoint/WindowPoint 与 WindowMapping.h。
            SDL_Rect Letterbox(int ww, int wh) const {
                const float scale =
                    std::min(static_cast<float>(ww) / layerWidth,
                             static_cast<float>(wh) / layerHeight);
                const int w = std::max(1, static_cast<int>(layerWidth * scale));
                const int h =
                    std::max(1, static_cast<int>(layerHeight * scale));
                return SDL_Rect{ (ww - w) / 2, (wh - h) / 2, w, h };
            }

            // 参考帧：把引擎当前的软件帧（图层尺寸）直接写成 BMP，与呈现
            // 后端无关，用作窗口截帧的比对基准。
            bool CaptureReference(const std::string &path) {
                krkr::control::Frame frame;
                if(!CopySoftwareFrame(frame))
                    return false;
                const int w = static_cast<int>(frame.width);
                const int h = static_cast<int>(frame.height);
                std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>
                    surface(SDL_CreateSurfaceFrom(w, h, SDL_PIXELFORMAT_RGBA32,
                                                  frame.rgba.data(), w * 4),
                            SDL_DestroySurface);
                return surface && SDL_SaveBMP(surface.get(), path.c_str());
            }

            // 引擎软件帧（图层尺寸），与无头宿主哈希的是同一份像素，因此
            // 两种宿主的帧哈希可以直接比较。窗口像素仍由 Capture 负责：
            // GPU 呈现路径没有等价的 CPU 副本。
            bool CopySoftwareFrame(krkr::control::Frame &out) const {
                if(!lastSource)
                    return false;
                render::TransferSourceScope transferSource(
                    render::TransferSource::FrameCapture);
                const auto presentation =
                    lastSource->GetSoftwarePresentationFrame();
                const auto *rgba =
                    std::get_if<render::RGBAFrame>(&presentation);
                if(!rgba || !rgba->width || !rgba->height)
                    return false;
                const std::size_t rowBytes =
                    static_cast<std::size_t>(rgba->width) * 4u;
                out.rgba.resize(rowBytes * rgba->height);
                for(unsigned y = 0; y < rgba->height; ++y)
                    std::memcpy(out.rgba.data() + rowBytes * y, rgba->Row(y),
                                rowBytes);
                out.width = rgba->width;
                out.height = rgba->height;
                ++out.serial;
                out.hash = krkr::control::HashPixels(out.rgba);
                return true;
            }

            // GPU 模式的截帧：swapchain 纹理不能采样，所以把源纹理重绘到
            // 一张离屏目标再下载。这样窗口路径也能拿到与呈现同一份绘制的像素。
            bool CaptureGpu(const std::string &path) {
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!dev || !gpuSourceTexture)
                    return false;
                // 截帧目标是物理像素，与 swapchain 同空间；不要改成逻辑尺寸。
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(window.get(), &ww, &wh);
                if(ww <= 0 || wh <= 0)
                    return false;
                SDL_GPUTextureCreateInfo ti{};
                ti.type = SDL_GPU_TEXTURETYPE_2D;
                ti.format = SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM;
                ti.usage = SDL_GPU_TEXTUREUSAGE_COLOR_TARGET;
                ti.width = static_cast<Uint32>(ww);
                ti.height = static_cast<Uint32>(wh);
                ti.layer_count_or_depth = 1;
                ti.num_levels = 1;
                ti.sample_count = SDL_GPU_SAMPLECOUNT_1;
                SDL_GPUTexture *target = SDL_CreateGPUTexture(dev, &ti);
                if(!target)
                    return false;
                SDL_GPUTransferBufferCreateInfo bi{};
                bi.usage = SDL_GPU_TRANSFERBUFFERUSAGE_DOWNLOAD;
                bi.size =
                    static_cast<Uint32>(ww) * static_cast<Uint32>(wh) * 4u;
                SDL_GPUTransferBuffer *rb =
                    SDL_CreateGPUTransferBuffer(dev, &bi);
                if(!rb) {
                    SDL_ReleaseGPUTexture(dev, target);
                    return false;
                }
                SDL_GPUCommandBuffer *cmd =
                    frame_stats::AcquireGPUCommandBuffer(dev);
                if(!cmd) {
                    SDL_ReleaseGPUTransferBuffer(dev, rb);
                    SDL_ReleaseGPUTexture(dev, target);
                    return false;
                }
                SDL_GPUColorTargetInfo clearInfo{};
                clearInfo.texture = target;
                clearInfo.load_op = SDL_GPU_LOADOP_CLEAR;
                clearInfo.store_op = SDL_GPU_STOREOP_STORE;
                clearInfo.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
                SDL_GPURenderPass *rp = frame_stats::BeginGPURenderPass(
                    cmd, &clearInfo, 1, nullptr);
                SDL_EndGPURenderPass(rp);
                const auto box = Letterbox(ww, wh);
                gpuDevice->PresentHandleInto(cmd, gpuSourceTexture, target,
                                             box.x, box.y, box.w, box.h);
                if(CaptureOverlayEnabled()) {
                    // 与 PresentGpu 同一条叠加路径，只是目标换成离屏 RGBA8。
                    const krkr::sdl::gpu::PresentTarget present{
                        target, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
                    };
                    const float scale =
                        std::min(static_cast<float>(ww) / layerWidth,
                                 static_cast<float>(wh) / layerHeight);
                    const auto snapshot = RecordPresent(present, box, scale,
                                                        false, false, ww, wh);
                    SDL_GPUColorTargetInfo overlayInfo{};
                    overlayInfo.texture = target;
                    overlayInfo.load_op = SDL_GPU_LOADOP_LOAD;
                    overlayInfo.store_op = SDL_GPU_STOREOP_STORE;
                    SDL_GPURenderPass *overlayPass =
                        frame_stats::BeginGPURenderPass(cmd, &overlayInfo, 1,
                                                        nullptr);
                    if(overlayPass) {
                        ReplayPresent(*gpuDevice, overlayPass, snapshot);
                        SDL_EndGPURenderPass(overlayPass);
                    }
                }
                SDL_GPUCopyPass *cp = frame_stats::BeginGPUCopyPass(cmd);
                SDL_GPUTextureRegion region{};
                region.texture = target;
                region.w = static_cast<Uint32>(ww);
                region.h = static_cast<Uint32>(wh);
                region.d = 1;
                SDL_GPUTextureTransferInfo down{};
                down.transfer_buffer = rb;
                down.pixels_per_row = static_cast<Uint32>(ww);
                down.rows_per_layer = static_cast<Uint32>(wh);
                if(auto *stats = frame_stats::current)
                    stats->gpu.readbackBytes +=
                        static_cast<unsigned long long>(ww) * wh * 4;
                SDL_DownloadFromGPUTexture(cp, &region, &down);
                SDL_EndGPUCopyPass(cp);
                SDL_GPUFence *fence =
                    gpu::SubmitAndAcquireFenceWithPendingUploads(cmd);
                bool saved = false;
                if(fence) {
                    krkr::frame_stats::Measure(
                        &krkr::frame_stats::Counters::readbackWait,
                        SDL_WaitForGPUFences, dev, true, &fence, 1);
                    SDL_ReleaseGPUFence(dev, fence);
                    void *mapped = SDL_MapGPUTransferBuffer(dev, rb, false);
                    if(mapped) {
                        std::unique_ptr<SDL_Surface,
                                        decltype(&SDL_DestroySurface)>
                            surface(SDL_CreateSurfaceFrom(
                                        ww, wh, SDL_PIXELFORMAT_RGBA32, mapped,
                                        ww * 4),
                                    SDL_DestroySurface);
                        saved =
                            surface && SDL_SaveBMP(surface.get(), path.c_str());
                        SDL_UnmapGPUTransferBuffer(dev, rb);
                    }
                }
                SDL_ReleaseGPUTransferBuffer(dev, rb);
                SDL_ReleaseGPUTexture(dev, target);
                return saved;
            }

            // 关窗时的 GPU 资源顺序：先等上一帧提交完成，再释放本窗口持有的
            // 纹理，最后把窗口从共享设备上解绑。设备本身归进程所有（引擎合成
            // 还在用它），这里不 Reset；SDL 句柄由宿主退出时统一释放。
            void ShutdownGpu() {
                if(!gpuDevice)
                    return;
                RetireGpuFrame();
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                gpuFps.Destroy(dev);
                fpsOverlayPending = false;
                fpsOverlayHasContent = false;
                gpuSourceLease.Reset();
                gpuSourceTexture = nullptr;
                gpuUpload.reset();
                cursorTexture.reset();
                if(dev && gpuMode && window && window.use_count() == 1)
                    SDL_ReleaseWindowFromGPUDevice(dev, window.get());
                gpuDevice = nullptr;
                gpuMode = false;
            }

            // 帧首回收已完成提交。双帧满时只等待最早一帧。
            void RetirePresent() {
                RetireGpuFrame(CanOverlapPresent() ? 1 : 0);
            }

            bool reportedFrame = false;
            void ReportFrame() {
                if(!reportedFrame && Main()) {
                    reportedFrame = true;
                    krkr::launch::Event("first_frame");
                }
            }
            bool RetireGpuFrame(unsigned keep = 0) {
                if(!presentCount)
                    return true;
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!dev)
                    return false;
                while(presentCount) {
                    auto &slot = pendingPresents[presentHead];
                    if(SDL_QueryGPUFence(dev, slot.fence)) {
                        if(auto *stats = frame_stats::current)
                            ++stats->presentReady;
                    } else if(presentCount <= keep) {
                        break;
                    } else if(!frame_stats::Measure(
                                  &frame_stats::Counters::presentWait,
                                  SDL_WaitForGPUFences, dev, true, &slot.fence,
                                  1) &&
                              !SDL_WaitForGPUIdle(dev)) {
                        return false;
                    }
                    SDL_ReleaseGPUFence(dev, slot.fence);
                    slot.fence = nullptr;
                    slot.source.Reset();
                    presentHead ^= 1u;
                    --presentCount;
                    ReportFrame();
                }
                return true;
            }

            // 引擎交来 CPU 帧（软件合成、或引擎纹理属于另一个 GPU 设备）时，
            // 上传成一张 GPU 纹理。返回可直接采样的句柄，失败返回 nullptr。
            void *UploadSoftwareFrame(const render::RGBAFrame &frame) {
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!dev || !frame.width || !frame.height)
                    return nullptr;
                const int w = static_cast<int>(frame.width);
                const int h = static_cast<int>(frame.height);
                if(w <= 0 || h <= 0)
                    return nullptr;
                if(!gpuUpload || static_cast<int>(gpuUpload->GetWidth()) != w ||
                   static_cast<int>(gpuUpload->GetHeight()) != h) {
                    gpuUpload.reset();
                    gpuUpload = std::make_unique<krkr::sdl::gpu::Texture>(
                        *gpuDevice, w, h, nullptr, 0, true);
                }
                const int rowBytes = w * 4;
                const bool contiguous = frame.pixels && !frame.readRow &&
                    frame.pitch >= static_cast<std::ptrdiff_t>(rowBytes);
                if(contiguous) {
                    gpuUpload->Update(frame.pixels, TVPTextureFormat::RGBA,
                                      static_cast<int>(frame.pitch),
                                      tTVPRect(0, 0, w, h));
                } else {
                    // 行读取器或负 pitch：先整理成紧密排列的行。
                    gpuUploadStaging.resize(static_cast<size_t>(rowBytes) *
                                            static_cast<size_t>(h));
                    for(int y = 0; y < h; ++y)
                        std::memcpy(gpuUploadStaging.data() +
                                        static_cast<size_t>(y) * rowBytes,
                                    frame.Row(static_cast<unsigned>(y)),
                                    rowBytes);
                    gpuUpload->Update(gpuUploadStaging.data(),
                                      TVPTextureFormat::RGBA, rowBytes,
                                      tTVPRect(0, 0, w, h));
                }
                if(!gpuUpload->Upload()) {
                    gpuUpload.reset();
                    return nullptr;
                }
                krkr::sdl::gpu::NotePresentUpload();
                return gpuUpload->GpuHandle();
            }

            // 视频叠加层：IYUV 三平面 → RGBA → GPU 纹理。SDL 的 YUV→RGB 与
            // SDL_Renderer 的 YUV 着色器用同一套 BT.601 limited 系数，因此两
            // 个后端的视频画面一致。
            void PresentVideoGpu(VideoTrack &track,
                                 const video::Yuv420Frame &frame,
                                 const video::Bounds &bounds) {
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!dev || frame.width <= 0 || frame.height <= 0 || !frame.y ||
                   !frame.u || !frame.v)
                    return;
                const int w = frame.width;
                const int h = frame.height;
                const int cw = (w + 1) / 2;
                const int ch = (h + 1) / 2;
                const size_t yBytes =
                    static_cast<size_t>(w) * static_cast<size_t>(h);
                const size_t cBytes =
                    static_cast<size_t>(cw) * static_cast<size_t>(ch);
                // SDL_ConvertPixelsAndColorspace 要求 IYUV 三平面在一个连续
                // 缓冲里紧密排列，而播放器给的三个指针各带 linesize。
                track.gpuPlanes.resize(yBytes + 2 * cBytes);
                for(int y = 0; y < h; ++y)
                    std::memcpy(track.gpuPlanes.data() +
                                    static_cast<size_t>(y) * w,
                                frame.y + static_cast<size_t>(y) * w, w);
                for(int y = 0; y < ch; ++y) {
                    std::memcpy(track.gpuPlanes.data() + yBytes +
                                    static_cast<size_t>(y) * cw,
                                frame.u + static_cast<size_t>(y) * cw, cw);
                    std::memcpy(track.gpuPlanes.data() + yBytes + cBytes +
                                    static_cast<size_t>(y) * cw,
                                frame.v + static_cast<size_t>(y) * cw, cw);
                }
                track.gpuRgba.resize(static_cast<size_t>(w) *
                                     static_cast<size_t>(h) * 4u);
                if(!SDL_ConvertPixelsAndColorspace(
                       w, h, SDL_PIXELFORMAT_IYUV, SDL_COLORSPACE_BT601_LIMITED,
                       0, track.gpuPlanes.data(), w, SDL_PIXELFORMAT_RGBA32,
                       SDL_COLORSPACE_SRGB, 0, track.gpuRgba.data(), w * 4)) {
                    G_CoreLog.warn("video overlay conversion failed: {}",
                                   SDL_GetError());
                    return;
                }
                if(!track.gpuPicture ||
                   static_cast<int>(track.gpuPicture->GetWidth()) != w ||
                   static_cast<int>(track.gpuPicture->GetHeight()) != h) {
                    // 换尺寸才可能撞上在途命令缓冲；每帧都换的话这里会等到
                    // GPU 空闲，正常播放只在首帧发生一次。
                    if(track.gpuPicture && !RetireGpuFrame())
                        krkr::frame_stats::Measure(
                            &krkr::frame_stats::Counters::wait,
                            SDL_WaitForGPUIdle, dev);
                    track.gpuPicture =
                        std::make_unique<krkr::sdl::gpu::Texture>(
                            *gpuDevice, w, h, nullptr, 0, true);
                }
                track.gpuPicture->Update(track.gpuRgba.data(),
                                         TVPTextureFormat::RGBA, w * 4,
                                         tTVPRect(0, 0, w, h));
                if(!track.gpuPicture->Upload()) {
                    track.gpuPicture.reset();
                    return;
                }
                track.bounds = { float(bounds.left), float(bounds.top),
                                 float(bounds.width), float(bounds.height) };
                dirty = true;
            }

            // 视频叠加层在窗口上的目标矩形：与主画面同一 letterbox 变换。
            // 截帧是否把叠加层（视频、虚拟光标）一起合成进去。
            //
            // 默认关：既有对拍基线（window_parity 的 reference/window 两组）
            // 只比较引擎图层内容，开与关会改变截帧像素，所以必须显式打开。
            // 打开后 GPU 路径在离屏目标上走与 PresentGpu 相同的叠加绘制，
            // 软件路径在 renderer 目标纹理上按同一 letterbox 比例补画。
            static bool CaptureOverlayEnabled() {
                static const bool enabled =
                    krkr::sdl::EnvSwitchEnabled("KRKR2_CAPTURE_OVERLAY", false);
                return enabled;
            }

            // 软件呈现路径的叠加层：视频纹理与虚拟光标。GPU 路径见
            // RecordVideo/RecordCursor；两边的映射都用 MapLayerRect，保证
            // 叠加层与图层在同一 letterbox 比例下对齐。
            void DrawOverlaySoftware(const SDL_Rect &box, float scale) {
                const SDL_Rect clip{ 0, 0, box.w, box.h };
                check(SDL_SetRenderClipRect(renderer.get(), &clip));
                for(const auto &video : videos) {
                    if(!video->visible || !video->pictureVisible ||
                       !video->picture || video->bounds.w <= 0 ||
                       video->bounds.h <= 0)
                        continue;
                    const auto &bounds = video->bounds;
                    const SDL_FRect dst{
                        static_cast<float>(box.x +
                                           std::lround(bounds.x * scale)),
                        static_cast<float>(box.y +
                                           std::lround(bounds.y * scale)),
                        static_cast<float>(std::max(
                            1,
                            static_cast<int>(std::lround(bounds.w * scale)))),
                        static_cast<float>(std::max(
                            1, static_cast<int>(std::lround(bounds.h * scale))))
                    };
                    check(SDL_RenderTexture(
                        renderer.get(), video->picture.get(), nullptr, &dst));
                }
                if(showKeyboardCursor && MouseCursorState == mcsVisible) {
#if defined(TVP_PLATFORM_ANDROID)
                    const float size = 6.0f + cursorScale * 18.0f;
#else
                    constexpr float size = 12.0f;
#endif
                    const SDL_FPoint pointer[] = {
                        { float(box.x + std::lround(mouseX * scale)),
                          float(box.y + std::lround(mouseY * scale)) + size },
                        { float(box.x + std::lround(mouseX * scale)),
                          float(box.y + std::lround(mouseY * scale)) },
                        { float(box.x + std::lround(mouseX * scale)) +
                              size * (2.0f / 3.0f),
                          float(box.y + std::lround(mouseY * scale)) +
                              size * (2.0f / 3.0f) },
                    };
                    check(SDL_SetRenderDrawColor(renderer.get(), 255, 255, 255,
                                                 255));
                    check(SDL_RenderLines(renderer.get(), pointer, 3));
                }
                check(SDL_SetRenderClipRect(renderer.get(), nullptr));
            }

            static krkr::sdl::gpu::PresentRect MapLayerRect(const SDL_Rect &box,
                                                            float scale,
                                                            float x, float y,
                                                            float w, float h) {
                return krkr::sdl::gpu::PresentRect{
                    box.x + static_cast<int>(std::lround(x * scale)),
                    box.y + static_cast<int>(std::lround(y * scale)),
                    std::max(1, static_cast<int>(std::lround(w * scale))),
                    std::max(1, static_cast<int>(std::lround(h * scale)))
                };
            }

            template <typename Emit>
            void RecordVideo(const Emit &emit, const SDL_Rect &box,
                             float scale) {
                if(box.w <= 0 || box.h <= 0)
                    return;
                // 与软件路径一致：裁剪到图层区域，不出界。
                const krkr::sdl::gpu::PresentRect clip{ box.x, box.y, box.w,
                                                        box.h };
                for(const auto &video : videos) {
                    if(!video->visible || !video->pictureVisible ||
                       !video->gpuPicture || video->bounds.w <= 0 ||
                       video->bounds.h <= 0)
                        continue;
                    const auto &bounds = video->bounds;
                    // SDL 纹理默认线性缩放；软件后端的视频纹理没有显式改过
                    // 缩放方式，这里跟随，边界像素才与软件后端一致。
                    emit({ video->gpuPicture->GpuHandle(),
                           MapLayerRect(box, scale, bounds.x, bounds.y,
                                        bounds.w, bounds.h),
                           clip, krkr::sdl::gpu::PresentFilter::Linear,
                           false });
                }
            }

            // 虚拟光标：软件路径用 SDL_RenderLines 画两条白线，这里生成一张
            // 带透明边缘的小纹理再按 alpha 叠加。几何与软件路径一致。
            template <typename Emit>
            void RecordCursor(const Emit &emit, const SDL_Rect &box,
                              float scale) {
                if(!showKeyboardCursor || MouseCursorState != mcsVisible ||
                   box.w <= 0 || box.h <= 0)
                    return;
#if defined(TVP_PLATFORM_ANDROID)
                const float size = 6.0f + cursorScale * 18.0f;
#else
                constexpr float size = 12.0f;
#endif
                const float tail = size * (2.0f / 3.0f);
                const int xs[3] = { mouseX, mouseX,
                                    mouseX + static_cast<int>(tail) };
                const int ys[3] = { mouseY + static_cast<int>(size), mouseY,
                                    mouseY + static_cast<int>(tail) };
                const auto minMax = [](const int *values, int count) {
                    int low = values[0], high = values[0];
                    for(int i = 1; i < count; ++i) {
                        low = std::min(low, values[i]);
                        high = std::max(high, values[i]);
                    }
                    return std::pair<int, int>{ low, high };
                };
                const auto [minX, maxX] = minMax(xs, 3);
                const auto [minY, maxY] = minMax(ys, 3);
                if(maxX < 0 || maxY < 0 || minX >= layerWidth ||
                   minY >= layerHeight)
                    return;
                const int width =
                    std::min(maxX, layerWidth - 1) - std::max(minX, 0) + 1;
                const int height =
                    std::min(maxY, layerHeight - 1) - std::max(minY, 0) + 1;
                if(width <= 0 || height <= 0)
                    return;
                const int originX = std::max(minX, 0);
                const int originY = std::max(minY, 0);
                if(!cursorTexture || cursorWidth != width ||
                   cursorHeight != height) {
                    cursorTexture.reset();
                    cursorTexture = std::make_unique<krkr::sdl::gpu::Texture>(
                        *gpuDevice, width, height, nullptr, 0, false);
                    cursorWidth = width;
                    cursorHeight = height;
                    cursorPixels.assign(static_cast<size_t>(width) *
                                            static_cast<size_t>(height) * 4u,
                                        0);
                    const auto toLocal = [](int v, int origin) {
                        return v - origin;
                    };
                    RasterLine(cursorPixels, width, height,
                               toLocal(xs[0], originX), toLocal(ys[0], originY),
                               toLocal(xs[1], originX),
                               toLocal(ys[1], originY));
                    RasterLine(cursorPixels, width, height,
                               toLocal(xs[1], originX), toLocal(ys[1], originY),
                               toLocal(xs[2], originX),
                               toLocal(ys[2], originY));
                    cursorTexture->Update(cursorPixels.data(),
                                          TVPTextureFormat::RGBA, width * 4,
                                          tTVPRect(0, 0, width, height));
                    if(!cursorTexture->Upload()) {
                        cursorTexture.reset();
                        return;
                    }
                }
                const krkr::sdl::gpu::PresentRect clip{ box.x, box.y, box.w,
                                                        box.h };
                emit({ cursorTexture->GpuHandle(),
                       MapLayerRect(box, scale, float(originX), float(originY),
                                    float(width), float(height)),
                       clip, krkr::sdl::gpu::PresentFilter::Nearest, true });
            }

            static void ReplayPresent(gpu::Device &device,
                                      SDL_GPURenderPass *pass,
                                      const gpu::PresentSnapshot &snapshot) {
                frame_stats::Timer timer(
                    &frame_stats::Counters::snapshotReplay);
                snapshot.Replay([&](const gpu::PresentTarget &target,
                                    const gpu::PresentCommand &draw) {
                    if(auto *stats = frame_stats::current)
                        ++stats->presentCommands;
                    device.PresentIntoPass(pass, draw.texture, target, draw.dst,
                                           draw.clip, draw.filter, draw.blend);
                });
            }

            gpu::PresentSnapshot RecordPresent(gpu::PresentTarget target,
                                               const SDL_Rect &box, float scale,
                                               bool mainImage, bool fps, int ww,
                                               int wh) {
                frame_stats::Timer timer(&frame_stats::Counters::snapshotBuild);
                return gpu::PresentSnapshot(target, [&](const auto &emit) {
                    if(mainImage && gpuSourceTexture) {
                        const gpu::PresentRect rect{ box.x, box.y, box.w,
                                                     box.h };
                        emit({ gpuSourceTexture, rect, rect,
                               gpu::PresentFilter::Nearest, false });
                    }
                    RecordVideo(emit, box, scale);
                    RecordCursor(emit, box, scale);
                    // FPS 使用整个窗口的裁剪区，不受图层留边影响。
                    if(fps)
                        emit({ gpuFps.texture,
                               { 0, 0, kFpsOverlayWidth * kFpsOverlayScale,
                                 kFpsOverlayHeight * kFpsOverlayScale },
                               { 0, 0, ww, wh },
                               gpu::PresentFilter::Nearest,
                               true });
                });
            }

            // GPU 呈现：单个 render pass 完成清屏 + 主画面（letterbox）+
            // 视频叠加层 + 虚拟光标 + FPS，提交 swapchain。没有源帧时也提交
            // 一帧纯黑，避免窗口停在未定义内容上（白屏）。文字纹理的更新走
            // render pass 之前的 copy pass；拿不到 swapchain 或尺寸为 0 时
            // 整帧跳过，不消耗待上传的文字。
            bool PresentGpu(bool swap) {
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!dev)
                    return false;
                const bool overlap = CanOverlapPresent();
                if((presentCount == 2 || !overlap) &&
                   !RetireGpuFrame(overlap ? 1 : 0))
                    return false;
                SDL_GPUCommandBuffer *cmd =
                    frame_stats::AcquireGPUCommandBuffer(dev);
                if(!cmd)
                    return false;
                SDL_GPUTexture *target = nullptr;
                if(!krkr::frame_stats::Measure(
                       &krkr::frame_stats::Counters::acquire,
                       SDL_AcquireGPUSwapchainTexture, cmd, window.get(),
                       &target, nullptr, nullptr)) {
                    gpu::SubmitWithPendingUploads(cmd);
                    return false;
                }
                if(!target) {
                    gpu::SubmitWithPendingUploads(cmd);
                    return false;
                }
                // 交换链是物理像素：这里的 letterbox 与输入映射用的逻辑
                // 尺寸是两套空间，不能互换。
                int ww = 0, wh = 0;
                SDL_GetWindowSizeInPixels(window.get(), &ww, &wh);
                if(ww <= 0 || wh <= 0) {
                    gpu::SubmitWithPendingUploads(cmd);
                    return false;
                }
                const bool drawFps =
                    showFps && swap && gpuFps.texture && gpuFps.renderer;
                bool uploadedFps = false;
                if(drawFps && fpsOverlayPending) {
                    if(gpuFps.Upload(dev, cmd)) {
                        uploadedFps = true;
                    } else if(!fpsOverlayErrorLogged) {
                        fpsOverlayErrorLogged = true;
                        G_CoreLog.error("FPS overlay upload failed: {}",
                                        SDL_GetError());
                    }
                }
                // swapchain 的格式由驱动决定（Metal 上是 B8G8R8A8），管线必须
                // 按它创建，不能写死 RGBA8。
                const auto format =
                    SDL_GetGPUSwapchainTextureFormat(dev, window.get());
                // 自证一次：真的拿到 swapchain 并按其格式建了管线，
                // 便于在没有截图工具的环境里确认 GPU 呈现生效。
                static bool announced = false;
                if(!announced) {
                    announced = true;
                    G_CoreLog.info("sdlgpu present: swapchain "
                                   "format={} size={}x{}",
                                   static_cast<int>(format), ww, wh);
                }
                const krkr::sdl::gpu::PresentTarget present{
                    target, static_cast<unsigned>(format)
                };
                const auto box = Letterbox(ww, wh);
                const float scale =
                    std::min(static_cast<float>(ww) / layerWidth,
                             static_cast<float>(wh) / layerHeight);
                const auto snapshot = RecordPresent(
                    present, box, scale, true,
                    drawFps && (fpsOverlayHasContent || uploadedFps), ww, wh);
                SDL_GPUColorTargetInfo clearInfo{};
                clearInfo.texture = target;
                clearInfo.load_op = SDL_GPU_LOADOP_CLEAR;
                clearInfo.store_op = SDL_GPU_STOREOP_STORE;
                clearInfo.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
                SDL_GPURenderPass *rp = frame_stats::BeginGPURenderPass(
                    cmd, &clearInfo, 1, nullptr);
                if(!rp) {
                    gpu::SubmitWithPendingUploads(cmd);
                    return false;
                }
                ReplayPresent(*gpuDevice, rp, snapshot);
                SDL_EndGPURenderPass(rp);
                // 帧首或复用资源前再回收，提交时不等待。
                SDL_GPUFence *fence =
                    gpu::SubmitAndAcquireFenceWithPendingUploads(cmd);
                if(!fence)
                    return false;
                if(uploadedFps) {
                    fpsOverlayPending = false;
                    fpsOverlayHasContent = true;
                }
                auto &slot = pendingPresents[(presentHead + presentCount) % 2];
                slot.fence = fence;
                slot.overlap = overlap;
                if(overlap)
                    slot.source.ResetPresent(*lastSource);
                ++presentCount;
                if(auto *stats = frame_stats::current)
                    stats->presentDepth =
                        std::max(stats->presentDepth, presentCount);
                dirty = false;
                return true;
            }

            bool Capture(const std::string &path) {
                if(!Live())
                    return false;
                dirty = true;
                Present(false);
                if(gpuMode)
                    return CaptureGpu(path);
                // 与 GPU 模式对齐：在窗口像素尺寸的离屏目标上按同样的
                // letterbox 重绘再读回，避免两种后端读到不同分辨率的输出。
                if(auto *tex = texture.get()) {
                    int ww = 0, wh = 0;
                    SDL_GetWindowSizeInPixels(window.get(), &ww, &wh);
                    std::unique_ptr<SDL_Texture, decltype(&SDL_DestroyTexture)>
                        target(SDL_CreateTexture(
                                   renderer.get(), SDL_PIXELFORMAT_RGBA32,
                                   SDL_TEXTUREACCESS_TARGET, ww, wh),
                               SDL_DestroyTexture);
                    if(target &&
                       SDL_SetRenderTarget(renderer.get(), target.get())) {
                        check(SDL_SetRenderDrawColor(renderer.get(), 0, 0, 0,
                                                     255));
                        check(SDL_RenderClear(renderer.get()));
                        const auto box = Letterbox(ww, wh);
                        const SDL_FRect dst{ static_cast<float>(box.x),
                                             static_cast<float>(box.y),
                                             static_cast<float>(box.w),
                                             static_cast<float>(box.h) };
                        check(SDL_RenderTexture(renderer.get(), tex, nullptr,
                                                &dst));
                        if(CaptureOverlayEnabled()) {
                            const float scale =
                                std::min(static_cast<float>(ww) / layerWidth,
                                         static_cast<float>(wh) / layerHeight);
                            DrawOverlaySoftware(box, scale);
                        }
                        std::unique_ptr<SDL_Surface,
                                        decltype(&SDL_DestroySurface)>
                            shot(SDL_RenderReadPixels(renderer.get(), nullptr),
                                 SDL_DestroySurface);
                        SDL_SetRenderTarget(renderer.get(), nullptr);
                        const bool saved =
                            shot && SDL_SaveBMP(shot.get(), path.c_str());
                        check(SDL_RenderPresent(renderer.get()));
                        return saved;
                    }
                    SDL_SetRenderTarget(renderer.get(), nullptr);
                }
                std::unique_ptr<SDL_Surface, decltype(&SDL_DestroySurface)>
                    surface(SDL_RenderReadPixels(renderer.get(), nullptr),
                            SDL_DestroySurface);
                const bool saved =
                    surface && SDL_SaveBMP(surface.get(), path.c_str());
                check(SDL_RenderPresent(renderer.get()));
                return saved;
            }

            void Handle(const SDL_Event &event) {
                if(!Live() || !Front())
                    return;
                const auto id = SDL_GetWindowID(window.get());
                switch(event.type) {
                    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
                        if(event.window.windowID == id)
                            RequestClose();
                        break;
                    case SDL_EVENT_WINDOW_FOCUS_GAINED:
                    case SDL_EVENT_WINDOW_FOCUS_LOST:
                        if(event.window.windowID == id)
                            SetFocused(event.type ==
                                       SDL_EVENT_WINDOW_FOCUS_GAINED);
                        break;
                    case SDL_EVENT_WINDOW_SHOWN:
                    case SDL_EVENT_WINDOW_HIDDEN:
                        if(!android && event.window.windowID == id)
                            UpdateVisibility(
                                !(SDL_GetWindowFlags(window.get()) &
                                  SDL_WINDOW_HIDDEN));
                        break;
                    case SDL_EVENT_WINDOW_MINIMIZED:
                    case SDL_EVENT_WINDOW_MAXIMIZED:
                    case SDL_EVENT_WINDOW_RESTORED:
                        if(event.window.windowID == id) {
                            minimized =
                                event.type == SDL_EVENT_WINDOW_MINIMIZED;
                            if(minimized) {
                                droppedFiles.clear();
                                QueueTouchCancellation();
                            }
                            SetFocused(SDL_GetWindowFlags(window.get()) &
                                       SDL_WINDOW_INPUT_FOCUS);
                            dirty = true;
                        }
                        break;
                    case SDL_EVENT_WINDOW_RESIZED:
                        if(event.window.windowID == id) {
                            if(!android) {
                                width = event.window.data1;
                                height = event.window.data2;
                            }
                            dirty = true;
                            drawableCommitPending = wayland;
                            UpdatePresentation();
                            TVPPostInputEvent(
                                new tTVPOnResizeInputEvent(native));
                        }
                        break;
                    case SDL_EVENT_WINDOW_EXPOSED:
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
                    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                        if(event.window.windowID == id) {
                            if(!texture)
                                RequestRepaint();
                            dirty = true;
                            drawableCommitPending = wayland;
                            UpdatePresentation();
                        }
                        break;
#if defined(TVP_PLATFORM_ANDROID)
                    case SDL_EVENT_WILL_ENTER_BACKGROUND:
                        SetFocused(false);
                        break;
                    case SDL_EVENT_DID_ENTER_FOREGROUND:
                        SetFocused(SDL_GetWindowFlags(window.get()) &
                                   SDL_WINDOW_INPUT_FOCUS);
                        dirty = true;
                        break;
                    case SDL_EVENT_RENDER_DEVICE_RESET:
                        if(event.render.windowID == id) {
                            texture.reset();
                            for(const auto &video : videos)
                                video->picture.reset();
                            RequestRepaint();
                            dirty = true;
                        }
                        break;
#endif
                    case SDL_EVENT_KEY_DOWN:
                    case SDL_EVENT_KEY_UP:
                        if(event.key.windowID == id && GetWindowActive())
                            HandleKey(event.key);
                        break;
                    case SDL_EVENT_TEXT_INPUT:
                        if(event.text.windowID == id && GetWindowActive() &&
                           SDL_TextInputActive(window.get())) {
                            if(auto units =
                                   input::decodeTextInput(event.text.text))
                                for(auto unit : *units)
                                    OnKeyPress(unit, 0, false, false);
                        }
                        break;
                    case SDL_EVENT_TEXT_EDITING:
                        // 组串在 Windows 由 IME 自绘，Wayland 需要宿主渲染。
                        // 这里只记录状态，便于排查"输入法不出字"。
                        if(event.edit.windowID == id && GetWindowActive()) {
                            G_EngineLog.debug(
                                "IME composition [{}..{}] {}", event.edit.start,
                                event.edit.start + event.edit.length,
                                event.edit.text ? event.edit.text : "");
                        }
                        break;
                    case SDL_EVENT_WINDOW_MOUSE_LEAVE:
                        if(event.window.windowID == id && !PointerHeld())
                            UpdatePointerInside(false);
                        break;
                    case SDL_EVENT_MOUSE_MOTION:
                        if(event.motion.windowID == id && GetWindowActive() &&
                           (!touchEnabled ||
                            event.motion.which != SDL_TOUCH_MOUSEID)) {
                            const auto warp = std::exchange(keyboardWarp, {});
                            if(warp && event.motion.x == warp->x &&
                               event.motion.y == warp->y)
                                break;
                            StopKeyboardCursor();
                            const bool inside =
                                SetPointer(event.motion.x, event.motion.y);
                            if(MouseCursorState == mcsTempHidden)
                                SetMouseCursorState(mcsVisible);
                            TrackLeftDrag(event.motion.x, event.motion.y);
                            if(inside || PointerHeld())
                                TVPPostInputEvent(
                                    new tTVPOnMouseMoveInputEvent(
                                        native, mouseX, mouseY, ShiftFlags()),
                                    TVP_EPT_DISCARDABLE);
                        }
                        break;
                    case SDL_EVENT_MOUSE_BUTTON_DOWN:
                    case SDL_EVENT_MOUSE_BUTTON_UP:
                        if(event.button.windowID == id && GetWindowActive() &&
                           (!touchEnabled ||
                            event.button.which != SDL_TOUCH_MOUSEID))
                            HandleButton(event.button);
                        break;
                    case SDL_EVENT_MOUSE_WHEEL:
                        if(event.wheel.windowID == id && GetWindowActive())
                            HandleWheel(event.wheel);
                        break;
                    case SDL_EVENT_DROP_BEGIN:
                    case SDL_EVENT_DROP_FILE:
                    case SDL_EVENT_DROP_COMPLETE:
                        if(event.drop.windowID == id)
                            HandleDrop(event.drop);
                        break;
                    case SDL_EVENT_FINGER_DOWN:
                    case SDL_EVENT_FINGER_MOTION:
                    case SDL_EVENT_FINGER_UP:
                    case SDL_EVENT_FINGER_CANCELED:
                        if(event.tfinger.windowID == id && touchEnabled &&
                           GetFormEnabled() && !minimized) {
                            auto touch = event.tfinger;
                            tjs_int surfaceWidth, surfaceHeight;
                            GetWinSize(surfaceWidth, surfaceHeight);
                            if(gpuMode) {
                                const auto p =
                                    LayerPoint(touch.x * surfaceWidth,
                                               touch.y * surfaceHeight);
                                touch.x = p.x;
                                touch.y = p.y;
                            } else {
                                check(SDL_RenderCoordinatesFromWindow(
                                    renderer.get(), touch.x * surfaceWidth,
                                    touch.y * surfaceHeight, &touch.x,
                                    &touch.y));
                            }
                            TVPPostInputEvent(new TouchInput(*this, touch));
                        }
                        break;
                }
            }

        private:
            void UpdatePresentation() {
                if(gpuMode)
                    return; // GPU 模式自行计算留边，见 PresentGpu
                check(SDL_SetRenderLogicalPresentation(
                    renderer.get(), layerWidth, layerHeight,
                    SDL_LOGICAL_PRESENTATION_LETTERBOX));
                UpdateAttentionPoint();
            }

            void UpdateVisibility(bool shown) {
                if(visible == shown)
                    return;
                visible = shown;
                droppedFiles.clear();
                if(visible) {
                    RequestRepaint();
                    drawableCommitPending = wayland;
                } else
                    QueueTouchCancellation();
                SetFocused(SDL_GetWindowFlags(window.get()) &
                           SDL_WINDOW_INPUT_FOCUS);
                dirty = true;
            }

            void SetFocused(bool active) {
                active = active && Front() && GetFormEnabled() && !minimized;
                if(focused == active)
                    return;
                if(active && focusedWindow && focusedWindow != this)
                    focusedWindow->SetFocused(false);
                focused = active;
                if(active) {
                    focusedWindow = this;
                } else if(focusedWindow == this) {
                    focusedWindow = nullptr;
                    ReleaseInput();
                    QueueTouchCancellation();
                }
                UpdateCursorVisibility();
                UpdateTextInput();
                TVPPostInputEvent(
                    new tTVPOnWindowActivateEvent(native, active));
            }

            void UpdateCursorVisibility() {
                const bool show = !focused ||
                    (MouseCursorState == mcsVisible && !showKeyboardCursor);
                if(SDL_CursorVisible() != show)
                    check(show ? SDL_ShowCursor() : SDL_HideCursor());
            }

            // 输入映射用**逻辑坐标**：SDL 鼠标/触摸事件给的是 points，对应
            // SDL_GetWindowSize。渲染（PresentGpu/CaptureGpu 的 swapchain 与
            // 离屏目标）用 SDL_GetWindowSizeInPixels，Retina 2x 屏上两者差
            // 一倍；混用会让点击落到左上方向约一半的位置（"点按钮没反应"）。
            // 映射本身在 WindowMapping.h，纯函数，单测直接断言。
            input::PointerPosition LayerPoint(float wx, float wy) const {
                if(gpuMode) {
                    int ww = 0, wh = 0;
                    SDL_GetWindowSize(window.get(), &ww, &wh);
                    const auto point = krkr::sdl::MapWindowToLayer(
                        static_cast<float>(ww), static_cast<float>(wh),
                        layerWidth, layerHeight, wx, wy);
                    return input::PointerPosition{ point.x, point.y };
                }
                input::PointerPosition point;
                check(SDL_RenderCoordinatesFromWindow(renderer.get(), wx, wy,
                                                      &point.x, &point.y));
                return point;
            }

            input::PointerPixel WindowPoint(float x, float y) const {
                if(gpuMode) {
                    // 与 SDL_LOGICAL_PRESENTATION_LETTERBOX 相同的映射：
                    // 等比缩放后居中；尺寸同样取逻辑坐标（鼠标 warp 与 IME
                    // 区域都用这个空间）。
                    int ww = 0, wh = 0;
                    SDL_GetWindowSize(window.get(), &ww, &wh);
                    const auto point = krkr::sdl::MapLayerToWindow(
                        static_cast<float>(ww), static_cast<float>(wh),
                        layerWidth, layerHeight, x, y);
                    return input::PointerPixel{
                        static_cast<std::int32_t>(point.x),
                        static_cast<std::int32_t>(point.y)
                    };
                }
                input::PointerPosition point;
                check(SDL_RenderCoordinatesToWindow(renderer.get(), x, y,
                                                    &point.x, &point.y));
                return input::pointerPixel(point);
            }
            void UpdateAttentionPoint() {
                if(!SDL_TextInputActive(window.get()))
                    return;
                if(!attention) {
                    check(SDL_SetTextInputArea(window.get(), nullptr, 0));
                    return;
                }
                const auto &point = *attention;
                const auto start = WindowPoint(point.x, point.y);
                const auto end = WindowPoint(point.x + float(point.w),
                                             point.y + float(point.h));
                const SDL_Rect area{ start.x, start.y,
                                     std::max(1, end.x - start.x),
                                     std::max(1, end.y - start.y) };
                check(SDL_SetTextInputArea(window.get(), &area, 0));
            }

            void UpdateTextInput() {
                const bool requested = GetWindowActive() &&
                    imeMode != imDisable && imeMode != imClose;
                if(requested != SDL_TextInputActive(window.get())) {
                    check(requested ? SDL_StartTextInput(window.get())
                                    : SDL_StopTextInput(window.get()));
                    G_EngineLog.debug("IME text input {} (mode={})",
                                      requested ? "on" : "off",
                                      static_cast<int>(imeMode));
                }
                if(requested)
                    UpdateAttentionPoint();
            }

            void RequestRepaint() {
                if(native) {
                    native->NotifyWindowExposureToLayer(
                        tTVPRect(0, 0, layerWidth, layerHeight));
                    native->RequestUpdate();
                }
            }

            static unsigned ShiftFlags() {
                return input::legacyShiftFlags(input::sharedState());
            }
            const Contact *ContactAt(tjs_int index) const {
                return index >= 0 &&
                        static_cast<std::size_t>(index) < contacts.size()
                    ? &contacts[index]
                    : nullptr;
            }
            void QueueTouchCancellation() {
                if(touchEnabled || !contacts.empty())
                    TVPPostInputEvent(new TouchInput(*this, std::nullopt));
            }
            void CancelTouches() {
                while(Live() && !contacts.empty()) {
                    const auto contact = contacts.back();
                    contacts.pop_back();
                    native->OnTouchUp(contact.position.x, contact.position.y, 0,
                                      0, contact.id, true);
                }
                scaling = rotating = false;
            }
            void DeliverTouch(const SDL_TouchFingerEvent &event) {
                if(!touchEnabled || !GetFormEnabled())
                    return;
                auto contact =
                    std::find_if(contacts.begin(), contacts.end(),
                                 [&](const Contact &point) {
                                     return point.device == event.touchID &&
                                         point.finger == event.fingerID;
                                 });
                const bool validPosition =
                    std::isfinite(event.x) && std::isfinite(event.y);
                const auto tick =
                    static_cast<tjs_uint32>(event.timestamp / SDL_NS_PER_MS);
                const SDL_FPoint position{ event.x, event.y };
                if(event.type == SDL_EVENT_FINGER_DOWN) {
                    if(contact != contacts.end() || !validPosition ||
                       event.x < 0 || event.y < 0 || event.x >= layerWidth ||
                       event.y >= layerHeight)
                        return;
                    do {
                        nextContact =
                            nextContact == std::numeric_limits<tjs_int>::max()
                            ? 1
                            : nextContact + 1;
                    } while(std::any_of(contacts.begin(), contacts.end(),
                                        [&](const Contact &active) {
                                            return active.id == nextContact;
                                        }));
                    contacts.push_back({ event.touchID, event.fingerID,
                                         nextContact, position, position });
                    touchVelocity.start(nextContact);
                    touchVelocity.update(nextContact, tick, event.x, event.y);
                    native->OnTouchDown(event.x, event.y, 0, 0, nextContact);
                } else if(contact != contacts.end()) {
                    if(validPosition) {
                        contact->position = position;
                        touchVelocity.update(contact->id, tick, position.x,
                                             position.y);
                    }
                    const auto point = *contact;
                    if(event.type == SDL_EVENT_FINGER_MOTION) {
                        if(!validPosition)
                            return;
                        native->OnTouchMove(position.x, position.y, 0, 0,
                                            point.id);
                        if(Live() && touchEnabled)
                            UpdateGestures();
                    } else {
                        contacts.erase(contact);
                        scaling = rotating = false;
                        native->OnTouchUp(
                            point.position.x, point.position.y, 0, 0, point.id,
                            event.type == SDL_EVENT_FINGER_CANCELED);
                    }
                } else {
                    return;
                }
                if(Live() && touchEnabled && contacts.size() >= 2)
                    native->OnMultiTouch();
            }
            void UpdateGestures() {
                if(contacts.size() != 2 ||
                   contacts[0].device != contacts[1].device)
                    return;
                const auto first = contacts[0];
                const auto second = contacts[1];
                const auto sx = second.start.x - first.start.x;
                const auto sy = second.start.y - first.start.y;
                const auto dx = second.position.x - first.position.x;
                const auto dy = second.position.y - first.position.y;
                const auto start = std::hypot(sx, sy);
                const auto distance = std::hypot(dx, dy);
                const auto cx = (first.position.x + second.position.x) * 0.5;
                const auto cy = (first.position.y + second.position.y) * 0.5;
                if(scaling ||
                   std::abs(distance - start) > TouchScaleThreshold) {
                    const auto firstUpdate = !std::exchange(scaling, true);
                    native->OnTouchScaling(start, distance, cx, cy,
                                           firstUpdate ? 1 : 0);
                }
                const auto travel =
                    std::hypot(first.position.x - first.start.x,
                               first.position.y - first.start.y) +
                    std::hypot(second.position.x - second.start.x,
                               second.position.y - second.start.y);
                if(Live() && touchEnabled &&
                   (rotating || travel > TouchRotateThreshold)) {
                    const auto firstUpdate = !std::exchange(rotating, true);
                    native->OnTouchRotate(std::atan2(sy, sx),
                                          std::atan2(dy, dx), distance, cx, cy,
                                          firstUpdate ? 1 : 0);
                }
            }
            void HandleDrop(const SDL_DropEvent &drop) {
                if(!GetFormEnabled() || minimized ||
                   drop.type == SDL_EVENT_DROP_BEGIN) {
                    droppedFiles.clear();
                    return;
                }
                if(drop.type == SDL_EVENT_DROP_FILE) {
                    if(drop.data && *drop.data)
                        droppedFiles.push_back(
                            TVPNormalizeStorageName(ttstr(drop.data)));
                    return;
                }
                auto files = std::exchange(droppedFiles, {});
                if(files.empty())
                    return;
                auto release = [](iTJSDispatch2 *object) { object->Release(); };
                std::unique_ptr<iTJSDispatch2, decltype(release)> array(
                    TJSCreateArrayObject(), release);
                for(std::size_t index = 0; index < files.size(); ++index) {
                    const tTJSVariant path(files[index]);
                    array->PropSetByNum(TJS_MEMBERENSURE, index, &path,
                                        array.get());
                }
                TVPPostInputEvent(new tTVPOnFileDropInputEvent(
                    native, tTJSVariant(array.get(), array.get())));
            }
            static bool PointerHeld() {
                const auto &state = input::sharedState();
                return std::any_of(
                    buttonKeys.begin(), buttonKeys.end(),
                    [&](unsigned key) { return state.isDown(key); });
            }
            void UpdatePointerInside(bool inside) {
                if(pointerInside == inside)
                    return;
                pointerInside = inside;
                if(inside) {
                    TVPPostInputEvent(new tTVPOnMouseEnterInputEvent(native));
                } else {
                    TVPPostInputEvent(new tTVPOnMouseLeaveInputEvent(native));
                    TVPPostInputEvent(
                        new tTVPOnMouseOutOfWindowInputEvent(native));
                }
            }
            bool SetPointer(float x, float y) {
                const input::PointerPosition position = LayerPoint(x, y);
                const auto pixel = input::pointerPixel(position);
                mouseX = pixel.x;
                mouseY = pixel.y;
                mouseVelocity.addMovement(TVPGetRoughTickCount32(), position.x,
                                          position.y);
                const bool inside = position.x >= 0 && position.y >= 0 &&
                    position.x < layerWidth && position.y < layerHeight;
                UpdatePointerInside(inside);
                return inside;
            }
            void StopKeyboardCursor() {
                keyboardWarp.reset();
                if(std::exchange(showKeyboardCursor, false)) {
                    dirty = true;
                    UpdateCursorVisibility();
                }
            }
            void MoveKeyboardCursor(int dx, int dy) {
                const auto x = std::clamp(mouseX + dx, 0, layerWidth - 1);
                const auto y = std::clamp(mouseY + dy, 0, layerHeight - 1);
                if(x == mouseX && y == mouseY && pointerInside)
                    return;
                if(MouseCursorState == mcsTempHidden)
                    SetMouseCursorState(mcsVisible);
                const auto windowPoint = WindowPoint(x, y);
                if(!wayland && !android) {
                    keyboardWarp = windowPoint;
                    SetCursorPos(x, y);
                } else {
                    showKeyboardCursor = true;
                    UpdateCursorVisibility();
                    dirty = true;
                }
                mouseX = x;
                mouseY = y;
                TrackLeftDrag(windowPoint.x, windowPoint.y);
                mouseVelocity.addMovement(TVPGetRoughTickCount32(), x, y);
                UpdatePointerInside(true);
                TVPPostInputEvent(
                    new tTVPOnMouseMoveInputEvent(native, x, y, ShiftFlags()),
                    TVP_EPT_DISCARDABLE);
            }
            void PressKeyboardMouseButton(unsigned button) {
                const auto index =
                    static_cast<std::size_t>(*mouseButton(button));
                MoveKeyboardCursor(0, 0);
                keyboardButtons[index] = true;
                UpdateMouseButton(index, 1);
            }
            void ReleaseKeyboardButton(unsigned button, bool cancelled) {
                const auto index =
                    static_cast<std::size_t>(*mouseButton(button));
                if(padMouseKeys[button == input::key::leftMouse ? VK_PAD1
                                                                : VK_PAD2])
                    return;
                for(std::size_t i = 0; i < heldKeys.size(); ++i)
                    if(mouseKeyBindings[i] &&
                       input::mouseKeyButton(heldKeys[i]) == button)
                        return;
                if(std::exchange(keyboardButtons[index], false))
                    UpdateMouseButton(index, 1, cancelled);
            }
            void TrackLeftDrag(float x, float y) {
                // Measure in native window points, independent of the layer
                // scale.
                if(leftPress &&
                   (std::abs(x - leftPress->x) > 4 ||
                    std::abs(y - leftPress->y) > 4))
                    leftPress.reset();
            }
            void HandleKey(const SDL_KeyboardEvent &event) {
                const auto scancode = static_cast<unsigned>(event.scancode);
                if(!scancode || scancode >= heldKeys.size())
                    return;
                auto &key = heldKeys[scancode];
                auto &state = input::sharedState();
                if(event.down) {
                    if(event.repeat) {
                        if(key && !mouseKeyBindings[scancode])
                            InternalKeyDown(key, ShiftFlags() | ssRepeat);
                        return;
                    }
                    if(key)
                        return;
                    key = virtualKey(event);
                    if(key && !state.isDown(key)) {
                        state.press(key);
                        const auto button = input::mouseKeyButton(key);
                        mouseKeyBindings[scancode] = mouseKeysEnabled &&
                            (button || (key >= 0x25 && key <= 0x28));
                        if(!mouseKeyBindings[scancode]) {
                            InternalKeyDown(key, ShiftFlags());
                        } else if(button) {
                            PressKeyboardMouseButton(button);
                        } else {
                            TickBeat();
                        }
                    }
                } else if(key) {
                    const auto released = key;
                    key = 0;
                    const bool consumed =
                        std::exchange(mouseKeyBindings[scancode], false);
                    if(std::find(heldKeys.begin(), heldKeys.end(), released) ==
                           heldKeys.end() &&
                       state.release(released) && !consumed)
                        OnKeyUp(released, ShiftFlags());
                    if(consumed) {
                        // SDL_ResetKeyboard posts artificial releases before
                        // it posts the focus-lost event.
                        const bool cancelled = !event.raw && !event.which;
                        if(const auto button = input::mouseKeyButton(released))
                            ReleaseKeyboardButton(button, cancelled);
                    }
                }
            }
            void HandleButton(const SDL_MouseButtonEvent &event) {
                unsigned key;
                switch(event.button) {
                    case SDL_BUTTON_LEFT:
                        key = buttonKeys[mbLeft];
                        break;
                    case SDL_BUTTON_RIGHT:
                        key = buttonKeys[mbRight];
                        break;
                    case SDL_BUTTON_MIDDLE:
                        key = buttonKeys[mbMiddle];
                        break;
                    case SDL_BUTTON_X1:
                        key = buttonKeys[mbX1];
                        break;
                    case SDL_BUTTON_X2:
                        key = buttonKeys[mbX2];
                        break;
                    default:
                        return;
                }
                const auto button = *mouseButton(key);
                const auto index = static_cast<std::size_t>(button);
                auto &pressed =
                    button == mbLeft && event.which == SDL_TOUCH_MOUSEID
                    ? touchMousePressed
                    : physicalButtons[index];
                if(event.down == pressed)
                    return;
                const bool inside = SetPointer(event.x, event.y);
                if(event.down && !inside)
                    return;
                pressed = event.down;
                if(button == mbLeft)
                    TrackLeftDrag(event.x, event.y);
                const auto previousPress = leftPress;
                UpdateMouseButton(index, event.clicks);
                if(button == mbLeft && event.down && !previousPress &&
                   leftPress)
                    leftPress = SDL_FPoint{ event.x, event.y };
            }
            void UpdateMouseButton(std::size_t index, unsigned clicks,
                                   bool cancelled = false) {
                const auto key = buttonKeys[index];
                const auto button = static_cast<tTVPMouseButton>(index);
                const bool down = physicalButtons[index] ||
                    (index < keyboardButtons.size() &&
                     keyboardButtons[index]) ||
                    (button == mbLeft && touchMousePressed);
                auto &state = input::sharedState();
                if(down == state.isDown(key))
                    return;
                if(down) {
                    state.press(key);
                    if(button == mbLeft) {
                        const auto point = WindowPoint(mouseX, mouseY);
                        leftPress =
                            SDL_FPoint{ float(point.x), float(point.y) };
                    }
                    TVPPostInputEvent(new tTVPOnMouseDownInputEvent(
                        native, mouseX, mouseY, button,
                        ShiftFlags() | (clicks == 2 ? ssDouble : 0)));
                } else {
                    state.release(key);
                    if(button == mbLeft) {
                        if(!cancelled && pointerInside && leftPress) {
                            if(clicks == 2)
                                TVPPostInputEvent(
                                    new tTVPOnDoubleClickInputEvent(
                                        native, mouseX, mouseY));
                            else
                                TVPPostInputEvent(new tTVPOnClickInputEvent(
                                    native, mouseX, mouseY));
                        }
                        leftPress.reset();
                    }
                    TVPPostInputEvent(new tTVPOnMouseUpInputEvent(
                        native, mouseX, mouseY, button, ShiftFlags(),
                        cancelled));
                }
            }
            void HandleWheel(const SDL_MouseWheelEvent &event) {
                if(!SetPointer(event.mouse_x, event.mouse_y) ||
                   !std::isfinite(event.y))
                    return;
                const double direction =
                    event.direction == SDL_MOUSEWHEEL_FLIPPED ? -1 : 1;
                const double raw = direction * event.y * 120 + wheelRemainder;
                const auto delta = static_cast<int>(
                    std::clamp(raw, double(std::numeric_limits<int>::min()),
                               double(std::numeric_limits<int>::max())));
                wheelRemainder = raw - std::trunc(raw);
                if(delta)
                    TVPPostInputEvent(new tTVPOnMouseWheelInputEvent(
                        native, ShiftFlags(), delta, mouseX, mouseY));
            }
            void ReleaseInput() {
                gamepads.CancelInput();
                leftPress.reset();
                wheelRemainder = 0;
                StopKeyboardCursor();
                physicalButtons.fill(false);
                keyboardButtons.fill(false);
                touchMousePressed = false;
                nextMouseKeyStep = 0;
                ResetMouseVelocity();
                for(auto key : input::sharedState().releaseAll()) {
                    if(const auto button = mouseButton(key)) {
                        TVPPostInputEvent(new tTVPOnMouseUpInputEvent(
                            native, mouseX, mouseY, *button, ShiftFlags(),
                            true));
                    } else if(key != VK_PADANY) {
                        bool consumed = padMouseKeys[key];
                        for(std::size_t i = 0; i < heldKeys.size(); ++i)
                            consumed |=
                                mouseKeyBindings[i] && heldKeys[i] == key;
                        if(!consumed)
                            TVPPostInputEvent(new tTVPOnKeyUpInputEvent(
                                native, key, ShiftFlags(), true));
                    }
                }
                heldKeys.fill(0);
                mouseKeyBindings.fill(false);
                padMouseKeys.reset();
                heldPadKeys = 0;
                native->PostReleaseCaptureEvent();
                UpdatePointerInside(false);
            }
        };

        struct Session {
            VideoSubsystem video;
            Gamepads gamepads;
            AndroidSurface surface;
            std::vector<std::shared_ptr<Window>> windows;
            bool startedWindow = false;
            bool foreground = false;
            // Control mode: events keep flowing, but the engine only advances
            // when a JSON-RPC command asks for frames.
            bool paused = false;
            bool controlMode = false;
            long long frameCount = 0;
            bool measureUpdates = false;
            int exitCode = 0;
#if defined(TVP_PLATFORM_ANDROID)
            bool background = false;
            Uint64 frameInterval = 0;
            Uint64 nextFrame = 0;
#endif
            bool ending = false;
#if KRKR2_ENABLE_UI_TEST_DRIVER
            std::filesystem::path gamepadContractRequest;
            std::filesystem::path touchContractRequest;
#endif
        };

        Session *session = nullptr;

        Window *ControlTarget() {
            if(modalWindow)
                return modalWindow;
            if(focusedWindow)
                return focusedWindow;
            const auto main =
                std::find_if(session->windows.begin(), session->windows.end(),
                             [](const auto &window) { return window->Main(); });
            if(main != session->windows.end())
                return main->get();
            return session->windows.empty() ? nullptr
                                            : session->windows.back().get();
        }

        // 控制通道的窗口宿主实现：JSON-RPC 方法表与无头宿主共用 control
        // 模块，这里只决定"推进几帧、截图给谁、命令作用在哪个窗口"。
        class ControlBridge final : public krkr::control::Host {
        public:
            ControlBridge() {
                ops.stepFrames = [this](int count) { StepFrames(count); };
                ops.requestQuit = [this](int code) { RequestQuit(code); };
                ops.live = [] {
                    return session && !session->windows.empty() &&
                        !session->ending;
                };
                ops.frameCount = [] {
                    return session ? session->frameCount : 0;
                };
                ops.target = [] {
                    auto *target = ControlTarget();
                    return target ? target->EngineWindow() : nullptr;
                };
                ops.frame = [this] { return &frame; };
                ops.screenshot = [](const std::string &path, int) {
                    auto *target = ControlTarget();
                    if(!target)
                        throw std::runtime_error("No live window");
                    if(!target->Capture(path))
                        throw std::runtime_error("Cannot write screenshot: " +
                                                 path);
                };
                // 引擎软件帧（图层尺寸）：与无头宿主同一份像素，检查点哈希
                // 因此可以在两种宿主之间直接比较。
                ops.screenshotFrame = [this](const std::string &path,
                                             int scale) {
                    Snapshot();
                    krkr::control::WriteBmp(path, frame, scale);
                };
            }

            void StepFrames(int count) override {
                const bool previous = session->paused;
                session->paused = false;
                for(int i = 0;
                    i < count && !session->ending && !session->windows.empty();
                    ++i)
                    PumpFrame();
                session->paused = previous;
                Snapshot();
            }

            void RequestQuit(int code) override {
                session->exitCode = code;
                session->ending = true;
            }

            nlohmann::json Dispatch(const std::string &method,
                                    const nlohmann::json &params) override {
                return krkr::control::DispatchCommand(ops, method, params);
            }

            // 命令结果描述最近一次 step 呈现的帧。
            void Snapshot() {
                auto *target = ControlTarget();
                if(!target)
                    return;
                // 复用同一个缓冲：每次新建会重新分配并清零 5MB 像素缓冲。
                (void)target->CopySoftwareFrame(frame);
            }

        private:
            krkr::control::HostOps ops;
            krkr::control::Frame frame;
        };

        struct WindowFrameStats {
            std::optional<frame_stats::Counters> sample;
            frame_stats::Counters *previous = frame_stats::current;

            WindowFrameStats() {
                static const bool enabled =
                    EnvSwitchEnabled("KRKR2_FRAME_STATS", false);
                if(enabled) {
                    krkr::resource_stats::enabled = true;
                    frame_stats::current = &sample.emplace();
                }
            }
            ~WindowFrameStats() { frame_stats::current = previous; }

            void Report(long long frame) const {
                if(!sample)
                    return;
                krkr::frame_stats::ReportCounters(stderr, frame, *sample);
            }
        };

        void PumpFrame() {
            WindowFrameStats diagnostics;
            PumpNativeDialogs();
            auto &windows = session->windows;
#if KRKR2_ENABLE_UI_TEST_DRIVER
            if(!session->gamepadContractRequest.empty())
                TVPUpdateSDLGamepadContract(session->gamepadContractRequest);
            if(!session->touchContractRequest.empty()) {
                const auto main = std::find_if(
                    windows.begin(), windows.end(),
                    [](const auto &window) { return window->Main(); });
                if(main != windows.end() &&
                   TVPSubmitSDLTouchContract(session->touchContractRequest,
                                             (*main)->Id()))
                    session->touchContractRequest.clear();
            }
#endif
            SDL_Event event;
            std::vector<Gamepads::Transition> padTransitions;
#if defined(TVP_PLATFORM_ANDROID)
            const auto start = SDL_GetTicksNS();
            const auto remaining =
                session->nextFrame > start ? session->nextFrame - start : 0;
            const auto timeout = session->background
                ? 100
                : static_cast<int>((remaining + SDL_NS_PER_MS - 1) /
                                   SDL_NS_PER_MS);
#else
            // 控制模式步进时不留在帧节拍上：命令推进多少帧就跑多少帧，
            // 与无头宿主同一口径。等待命令（paused）时仍等 16ms，窗口事件
            // 照常处理，不会把主线程空转成忙等。
            const int timeout =
                session->controlMode && !session->paused ? 0 : 16;
#endif
            if(krkr::frame_stats::Measure(
                   &krkr::frame_stats::Counters::eventWait,
                   SDL_WaitEventTimeout, &event, timeout)) {
                do {
#if defined(TVP_PLATFORM_ANDROID)
                    if(event.type == SDL_EVENT_TERMINATING) {
                        session->ending = true;
                        return;
                    }
                    if(event.type == SDL_EVENT_WILL_ENTER_BACKGROUND)
                        session->background = true;
                    if(event.type == SDL_EVENT_DID_ENTER_FOREGROUND)
                        session->background = false;
#endif
                    if(event.type == SDL_EVENT_QUIT) {
                        const auto main = std::find_if(
                            windows.begin(), windows.end(),
                            [](const auto &window) { return window->Main(); });
                        if(modalWindow)
                            modalWindow->RequestClose();
                        else if(!session->surface.visible.empty())
                            session->surface.visible.back()->RequestClose();
                        else if(main != windows.end())
                            (*main)->RequestClose();
                        else if(focusedWindow)
                            focusedWindow->RequestClose();
                    } else {
                        auto *target =
                            focusedWindow && focusedWindow->GetWindowActive()
                            ? focusedWindow
                            : nullptr;
                        if(session->gamepads.Handle(event, target != nullptr,
                                                    padTransitions)) {
                            if(target)
                                for(const auto &transition : padTransitions)
                                    target->HandleGamepadKey(transition);
                            padTransitions.clear();
                        } else {
                            for(const auto &window : windows)
                                window->Handle(event);
                        }
                    }
                } while(SDL_PollEvent(&event));
            }
            auto *keyboardFocus = SDL_GetKeyboardFocus();
            const bool active =
                std::any_of(windows.begin(), windows.end(),
                            [keyboardFocus](const auto &window) {
                                return window->Owns(keyboardFocus);
                            });
#if defined(TVP_PLATFORM_ANDROID)
            const bool foreground = active && !session->background;
#else
            const bool foreground = active;
#endif
            if(session->foreground != foreground) {
                session->foreground = foreground;
                if(foreground)
                    TVPOnHostForeground();
                else
                    TVPOnHostBackground();
            }
            // 控制模式下窗口事件照常处理，但没有任何命令时不推进引擎：
            // 一帧只由 step 命令带来，与无头宿主同一套时间线。
            if(session->paused)
                return;
#if defined(TVP_PLATFORM_ANDROID)
            const auto frame = SDL_GetTicksNS();
            if(session->background || frame < session->nextFrame)
                return;
            session->nextFrame =
                std::max(frame, session->nextFrame) + session->frameInterval;
#endif
            // 按窗口回收呈现引用，避免重复提交时超出在途上限。
            for(const auto &window : windows)
                window->RetirePresent();
            // 截帧模式下时间由宿主步进，与 headless 口径一致：一帧等于一格
            // 游戏时间，定时器也按同一格推进。
            if(krkr::virtualclock::Enabled()) {
                krkr::virtualclock::Advance(1000 / 60);
                TVPAdvanceVirtualTimers();
                TVPAdvanceNullAudio(1000 / 60);
            }
            const auto updateStart =
                session->measureUpdates ? SDL_GetTicksNS() : 0;
            frame_stats::Measure(&frame_stats::Counters::update,
                                 TVPUpdateEngineFrame);
            ++session->frameCount;
            const auto now = SDL_GetTicksNS();
            const auto snapshot = windows;
            for(const auto &window : snapshot) {
                if(session->measureUpdates)
                    window->RecordUpdate(now - updateStart);
                window->TickVideos(now);
                frame_stats::Timer timer(&frame_stats::Counters::present);
                window->Present();
            }
            diagnostics.Report(session->frameCount);
            // 验证钩子：KRKR2_CAPTURE=<路径> 时，绘制若干帧后截一帧。
            {
                static const char *capturePath = std::getenv("KRKR2_CAPTURE");
                static int frames = 0;
                static bool captured = false;
                if(capturePath && !captured && !snapshot.empty()) {
                    const int threshold = [] {
                        const char *v = std::getenv("KRKR2_CAPTURE_FRAMES");
                        return v ? std::atoi(v) : 30;
                    }();
                    // 固定窗口尺寸：两种后端得到同样的像素尺寸，便于逐像素
                    // 对比（否则重采样会引入假差异）。
                    static bool sized = false;
                    if(!sized) {
                        sized = true;
                        if(const char *sz = std::getenv("KRKR2_CAPTURE_SIZE")) {
                            int w = 0, h = 0;
                            if(std::sscanf(sz, "%dx%d", &w, &h) == 2 && w > 0 &&
                               h > 0)
                                SDL_SetWindowSize(snapshot.front()->Native(), w,
                                                  h);
                        }
                    }
                    // 合成输入：无外部交互时推进到有内容的场景。
                    static bool advanced = false;
                    if(!advanced && frames >= threshold / 2) {
                        advanced = true;
                        SDL_Window *win = snapshot.front()->Native();
                        const SDL_WindowID id = SDL_GetWindowID(win);
                        if(const char *key = std::getenv("KRKR2_AUTOKEY")) {
                            SDL_Keycode code = std::strcmp(key, "return") == 0
                                ? SDLK_RETURN
                                : std::strcmp(key, "space") == 0 ? SDLK_SPACE
                                                                 : SDLK_UNKNOWN;
                            if(code != SDLK_UNKNOWN) {
                                SDL_Event down{};
                                down.type = SDL_EVENT_KEY_DOWN;
                                down.key.windowID = id;
                                down.key.key = code;
                                down.key.scancode =
                                    SDL_GetScancodeFromKey(code, nullptr);
                                SDL_PushEvent(&down);
                                SDL_Event up = down;
                                up.type = SDL_EVENT_KEY_UP;
                                SDL_PushEvent(&up);
                            }
                        }
                        if(const char *clk = std::getenv("KRKR2_AUTOCLICK")) {
                            float x = 0, y = 0;
                            if(std::sscanf(clk, "%f,%f", &x, &y) == 2) {
                                SDL_Event down{};
                                down.type = SDL_EVENT_MOUSE_BUTTON_DOWN;
                                down.button.windowID = id;
                                down.button.button = SDL_BUTTON_LEFT;
                                down.button.down = true;
                                down.button.clicks = 1;
                                down.button.x = x;
                                down.button.y = y;
                                SDL_PushEvent(&down);
                                SDL_Event up = down;
                                up.type = SDL_EVENT_MOUSE_BUTTON_UP;
                                up.button.down = false;
                                SDL_PushEvent(&up);
                            }
                        }
                    }
                    if(++frames >= threshold) {
                        captured = true;
                        const bool ok = snapshot.front()->Capture(capturePath);
                        int cw = 0, chh = 0;
                        SDL_GetWindowSizeInPixels(snapshot.front()->Native(),
                                                  &cw, &chh);
                        G_CoreLog.info("capture {}: {} ({}x{})", capturePath,
                                       ok ? "ok" : "failed", cw, chh);
                        if(const char *refPath =
                               std::getenv("KRKR2_CAPTURE_REFERENCE")) {
                            const bool refOk =
                                snapshot.front()->CaptureReference(refPath);
                            G_CoreLog.info("reference {}: {}", refPath,
                                           refOk ? "ok" : "failed");
                        }
                    }
                }
            }
            windows.erase(std::remove_if(windows.begin(), windows.end(),
                                         [](const auto &window) {
                                             return !window->Live();
                                         }),
                          windows.end());
        }
    } // namespace

    void Capture(const std::string &path,
                 std::function<void(bool)> completion) {
        bool saved = false;
        if(session) {
            auto *target = focusedWindow;
            if(!target && !session->windows.empty())
                target = session->windows.front().get();
            if(target)
                saved = target->Capture(path);
        }
        completion(saved);
    }

    int DrawOnce(int interval) {
        static krkr::event::ModalFramePacer pacer;
        const int drawn = pacer.DrawIfDue(
            SDL_GetTicks(), interval,
            [] {
                if(session) {
                    const auto windows = session->windows;
                    for(const auto &window : windows)
                        window->Present();
                }
            },
            [] {});
        // 验证钩子：KRKR2_CAPTURE=<路径> 时，窗口绘制若干帧后截一帧并退出，
        // 用于在没有外部截图工具的环境里核对窗口呈现结果。
        static const char *capturePath = std::getenv("KRKR2_CAPTURE");
        static int captureFrames = 0;
        static bool captured = false;
        if(capturePath && session && !captured && drawn) {
            const int threshold = [] {
                const char *v = std::getenv("KRKR2_CAPTURE_FRAMES");
                return v ? std::atoi(v) : 30;
            }();
            if(++captureFrames >= threshold) {
                captured = true;
                const bool ok = session->windows.empty()
                    ? false
                    : session->windows.front()->Capture(capturePath);
                G_CoreLog.info("capture {}: {}", capturePath,
                               ok ? "ok" : "failed");
            }
        }
        return drawn;
    }

    bool Active() { return session != nullptr; }

    iWindowLayer *CreateGameWindow(tTJSNI_Window *owner) {
        auto window = std::make_shared<Window>(owner, session->gamepads,
                                               session->surface);
        session->windows.push_back(window);
        session->startedWindow = true;
        return window.get();
    }

    bool GetScreenSize(int &width, int &height) {
        const auto *mode = SDL_GetDesktopDisplayMode(SDL_GetPrimaryDisplay());
        if(!mode)
            return false;
        width = mode->w;
        height = mode->h;
        return true;
    }

    std::unique_ptr<video::Presentation>
    CreateVideoPresentation(iWindowLayer &window,
                            video::FrameCallback onFrame) {
        return static_cast<Window &>(window).CreateVideoPresentation(
            std::move(onFrame));
    }


    int Run(const std::string &game, const settings::RunSettings &options) {
        int result = 1;
        try {
            Session host;
            host.measureUpdates = settings::RequireSettings()->render.showFps;
            // The desktop entry installs native providers before CLI archive
            // validation. Keep that same scope for configuration and cleanup.
            krkr::host::RequireWritableStorage();
            // GPU 是唯一渲染后端（t5）：设备不可用在启动阶段失败（非零退出），
            // 不回落 CPU 合成。
            krkr::render::RequireGpuBackend();
            session = &host;
            try {
                TVPMainThreadID = std::this_thread::get_id();
                // stdout carries the protocol in control mode; the desktop
                // entry already redirected logs, this keeps a direct caller
                // from corrupting the stream.
                if(options.control)
                    TVPRedirectLogsToStderr();
                TVPInitNativeDialogBackend();
                TVPInitNativeClipboardBackend();
                {
                    const auto configuredLanguage =
                        settings::RequireSettings()->locale.userLanguage;
                    krkr::i18n::SetLanguage(configuredLanguage.empty()
                                                ? TVPGetCurrentLanguage()
                                                : configuredLanguage);
                }
#if defined(TVP_PLATFORM_ANDROID)
                const auto &android = settings::RequireSettings()->android;
                host.frameInterval =
                    SDL_NS_PER_SECOND / std::max(1, android.fpsLimit);
                if(android.keepScreenAlive)
                    SDL_DisableScreenSaver();
                else
                    SDL_EnableScreenSaver();
#endif
                // 截帧模式需要可复现的运行：让引擎只看到虚拟时钟，每帧固定
                // 推进一格，动画/淡入的进度就只取决于帧号，两种后端才能逐帧
                // 对比。正常窗口运行不受影响。
                if(std::getenv("KRKR2_CAPTURE")) {
                    krkr::virtualclock::Enable(0);
                    G_CoreLog.info("capture mode: virtual clock enabled");
                }
                // 控制通道按命令推进：与无头宿主一样让引擎只看虚拟时钟、
                // 固定随机源并关掉音频设备，命令序列才能复现同一条时间线。
                // --virtual-clock：窗口宿主也按帧推进固定一格的虚拟时钟，
                // 动画与计时只取决于帧号（控制通道与无头宿主本来就如此）。
                if(options.seed || options.control || options.virtualClock) {
                    const auto seed =
                        static_cast<std::uint32_t>(options.seed.value_or(0));
                    krkr::determinism::Enable(seed);
                    TJS::TJSSetRandomSeed(seed);
                    krkr::virtualclock::Enable(0);
                    if(options.control)
                        TVPUseNullAudioRenderer();
                    G_CoreLog.info(
                        "deterministic run: seed {} virtual clock {}", seed,
                        options.virtualClock ? "forced" : "on");
                }
                Application->StartApplication(ttstr(game));
#if KRKR2_ENABLE_UI_TEST_DRIVER
                const auto contractRequest =
                    [&](const tjs_char *option,
                        const char *filename) -> std::filesystem::path {
                    tTJSVariant enabled;
                    if(!TVPGetCommandLine(option, &enabled) ||
                       ttstr(enabled) != TJS_W("yes"))
                        return {};
                    const auto root = std::filesystem::u8path(game);
                    if(!std::filesystem::is_regular_file(
                           root / "interaction-fixture.json"))
                        throw std::runtime_error(
                            "SDL input driver requires an isolated fixture");
                    return root / filename;
                };
                host.gamepadContractRequest = contractRequest(
                    TJS_W("-sdl-gamepad-contract"), "sdl-pad-input.txt");
                host.touchContractRequest = contractRequest(
                    TJS_W("-sdl-touch-contract"), "sdl-touch-input.txt");
#endif
                if(options.control) {
                    // 窗口照常存在并处理自己的事件，引擎只在命令到来时前进。
                    host.controlMode = true;
                    host.paused = true;
                    ControlBridge bridge;
                    krkr::control::Channel channel(bridge);
                    // 命令到达时用用户事件唤醒空闲的事件等待，否则每条命令
                    // 都要多等一次 16ms 的 SDL_WaitEventTimeout。
                    channel.SetWakeup([] {
                        SDL_Event wake{};
                        wake.type = SDL_EVENT_USER;
                        SDL_PushEvent(&wake);
                    });
                    bridge.Snapshot();
                    while(!host.windows.empty() && !host.ending) {
                        if(channel.Closed())
                            break;
                        // 先派发再空闲等事件：否则每条命令之间都会先付一次
                        // 16ms 的事件等待，逐帧 step 时每帧凭空慢 16ms。
                        if(channel.TryDispatch())
                            continue;
                        PumpFrame();
                    }
                    result = host.exitCode;
                    if(!host.startedWindow && !host.ending) {
                        std::fprintf(stderr,
                                     "krkr2: SDL3 startup created no game "
                                     "window\n");
                        result = 1;
                    }
                } else {
                    long long remaining = options.frames;
                    while(!host.windows.empty() && !host.ending &&
                          (remaining < 0 || remaining > 0)) {
                        PumpFrame();
                        if(remaining > 0)
                            --remaining;
                    }
                    if(host.startedWindow)
                        result = 0;
                    else if(!host.ending)
                        std::fprintf(stderr,
                                     "krkr2: SDL3 startup created no game "
                                     "window\n");
                }
                if(Application->IsTarminate())
                    TVPUpdateEngineFrame();
            } catch(const std::exception &error) {
                std::fprintf(stderr, "krkr2: %s\n", error.what());
#if defined(TVP_PLATFORM_ANDROID)
                ShowMessage(error.what(), "KrKr2", {});
#endif
            }
            // Invalidate engine windows before destroying their host forms.
            CloseNativeDialogs();
            TVPSystemUninit();
        } catch(const std::exception &error) {
            std::fprintf(stderr, "krkr2: %s\n", error.what());
#if defined(TVP_PLATFORM_ANDROID)
            ShowMessage(error.what(), "KrKr2", {});
#endif
            result = 1;
        }
        session = nullptr;
        focusedWindow = modalWindow = nullptr;
        // 引擎与窗口都已销毁，这时才能释放共享设备（内部先等 GPU 空闲）。
        // software 后端从未创建过设备，这里是空操作。
        krkr::sdl::gpu::ResetSharedDevice();
        return result;
    }
} // namespace krkr::sdl
