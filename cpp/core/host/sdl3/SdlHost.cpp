#include "GpuDiagnostics.h"
#include "launch/DialogChannel.h"
#include "launch/LauncherEvents.h"
#include "launch/cli/SettingSpec.h"
#include "TVPPlatform.h"
#include "SdlHost.h"
#include "DialogEvents.h"
#include "DesktopFramePacer.h"
#include "FrameRates.h"
#include "FirstFrameGate.h"
#include "SdlGamepads.h"
#include "EnvSwitch.h"
#include "Krkr2Profile.h"
#include "SdlGpu.h"
#include "PresentSnapshot.h"
#include "WindowMapping.h"
#include "NativeDialogs.h"
#include "RenderPostProcess.h"

#include <krkr2/BuildInfo.hpp>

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

#if defined(TVP_PLATFORM_ANDROID)
namespace krkr::android {
    void NotifyFirstFrame();
    void PumpGameMenu(tTJSNI_Window *foreground);
} // namespace krkr::android
#endif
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
#include <exception>
#include <filesystem>
#include <limits>
#include <unordered_map>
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
void TVPUpdateSDLDialogContract(const std::filesystem::path &request);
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

        bool UsesAndroid() {
            const auto *driver = SDL_GetCurrentVideoDriver();
            return driver && std::strcmp(driver, "android") == 0;
        }

        // 1 像素宽直线（Bresenham），与 SDL_RenderLines 画虚拟光标时的几何
        // 一致；窗口呈现没有 SDL_Renderer，只能预生成位图。颜色固定为白色，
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

        // FPS 叠加层在窗口左上角的固定几何与颜色。文字先画进离屏 surface，
        // 再上传成 GPU 纹理。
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

        // FPS 叠加层。用 SDL 自带的软件 renderer 在离屏 RGBA32 surface 上用
        // SDL_RenderDebugText 生成文字与透明底，再在呈现命令缓冲的 copy pass
        // 里上传到独立纹理；呈现时只多一个 alpha 混合 quad。不触碰引擎纹理。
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
                krkr::render_metrics::RecordUpload(
                    krkr::render_metrics::TransferKind::Texture,
                    static_cast<std::uint64_t>(kFpsOverlayWidth) *
                        kFpsOverlayHeight * 4u);
                SDL_EndGPUCopyPass(copy);
                return true;
            }
        };

        class Window;
        void PumpFrame();
        Window *focusedWindow = nullptr;
        Window *modalWindow = nullptr;
        std::weak_ptr<Window> lastMenuWindow;

        // All accesses are on the SDL/engine thread. Registration is scoped
        // to the child swapchain, which must be released before its parent.
        std::unordered_map<SDL_Window *, ModelessDialog *> modelessDialogs;

        void CloseModelessDialogs(SDL_Window *owner = nullptr) {
            for(auto it = modelessDialogs.begin();
                it != modelessDialogs.end();) {
                if(owner && SDL_GetWindowParent(it->first) != owner) {
                    ++it;
                    continue;
                }
                auto *dialog = it->second;
                it = modelessDialogs.erase(it);
                dialog->OwnerClosing();
            }
        }

        // A script callback can open another dialog, hide the game window
        // or destroy it. Detach just the dialogs on this engine-thread stack
        // before SDL recursively hides/destroys their claimed swapchains.
        struct ModalDialogBatch {
            inline static ModalDialogBatch *current = nullptr;
            SDL_Window *dialog;
            ModalDialogBatch *previous;
            bool stop = false;
            std::vector<DialogEvent> events;
            std::exception_ptr error;

            explicit ModalDialogBatch(SDL_Window *child) :
                dialog(child), previous(std::exchange(current, this)) {}
            ModalDialogBatch(const ModalDialogBatch &) = delete;
            ModalDialogBatch &operator=(const ModalDialogBatch &) = delete;
            ~ModalDialogBatch() { current = previous; }

            static void Detach(SDL_Window *parent) {
                if(!parent)
                    return;
                for(auto *batch = current; batch; batch = batch->previous) {
                    auto *child = batch->dialog;
                    if(!child || SDL_GetWindowParent(child) != parent)
                        continue;
                    SDL_SetWindowModal(child, false);
                    SDL_SetWindowParent(child, nullptr);
                    batch->stop = true;
                }
            }
        };

#if defined(TVP_PLATFORM_ANDROID)
        bool menuOpen = false;
#endif

        // Android 的 Activity 只有一个
        // Surface。脚本窗口保留各自的帧和输入状态。
        struct AndroidSurface {
            std::weak_ptr<SDL_Window> native;
            std::vector<Window *> visible;
#if defined(TVP_PLATFORM_ANDROID)
            FirstFrameGate firstFrame;
#endif
        };

        class Window final : public iWindowLayer,
                             public std::enable_shared_from_this<Window> {
            using WindowPtr = std::shared_ptr<SDL_Window>;

            struct VideoTrack {
                video::FrameCallback advance;
                // 视频帧先按 SDL 的 YUV→RGBA 公式转成 RGBA 再上传到 GPU
                // 纹理，呈现时与主画面一起画进 swapchain。
                std::unique_ptr<krkr::sdl::gpu::Texture> gpuPicture;
                std::vector<std::uint8_t> gpuPlanes;
                std::vector<std::uint8_t> gpuRgba;
                SDL_FRect bounds{};
                bool visible = true;
                bool pictureVisible = true;

                // 视频补帧状态：保留前后两帧纹理及其亮度签名，最后一帧的
                // 中间结果与（flow 模式）运动场也复用。
                struct FrameSlot {
                    std::uint64_t serial = 0;
                    std::unique_ptr<krkr::sdl::gpu::Texture> texture;
                    int width = 0, height = 0;
                    VideoLumaSignature luma{};
                    bool hasLuma = false;
                };
                FrameSlot frames[2];
                int currentSlot = 0, nextSlot = 1;
                std::unique_ptr<krkr::sdl::gpu::Texture> interpTexture;
                std::unique_ptr<krkr::sdl::gpu::Texture> motionTexture;
                int interpWidth = 0, interpHeight = 0;
                void *frameTexture = nullptr;
                bool interpActive = false;
                bool interpSceneCut = false;
                float interpPhase = 0.0f;
                std::uint64_t lastSerial = 0;
                float lastPhase = -1.0f;
                bool lastInterpActive = false;
                bool lastSceneCut = false;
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

                video::FrameInterpolationMode Interpolation() const override {
                    if(auto window = owner.lock())
                        return window->frameInterpolation;
                    return video::FrameInterpolationMode::Off;
                }

                void Present(const video::Yuv420Frame &frame,
                             const video::Yuv420Frame *next,
                             const video::FrameTiming &timing,
                             const video::Bounds &bounds) override {
                    auto window = owner.lock();
                    if(!window || !window->Live())
                        return;
                    window->PresentVideoGpu(*track, frame, next, timing,
                                            bounds);
                }
            };

            tTJSNI_Window *native;
            Gamepads &gamepads;
            AndroidSurface &surface;
            WindowPtr window;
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
                    videos.empty() && !showKeyboardCursor && !superResolution;
            }
            // FPS 叠加层（仅 showFps 时分配）：文字 surface 的内容
            // 只在整数变化时重画，pending 表示下一次有效呈现前需要先上传。
            GpuFpsOverlay gpuFps;
            bool fpsOverlayPending = false;
            bool fpsOverlayHasContent = false;
            bool fpsOverlayErrorLogged = false;
            // 虚拟光标：预生成一张带透明边缘的小 RGBA 纹理再按 alpha 叠上去。
            std::unique_ptr<krkr::sdl::gpu::Texture> cursorTexture;
            std::vector<std::uint8_t> cursorPixels;
            int cursorWidth = 0, cursorHeight = 0;
            void *gpuSourceTexture = nullptr;
            unsigned gpuSourceWidth = 0;
            unsigned gpuSourceHeight = 0;
            // 超分离屏目标（scratch 用于 EASU/Lanczos 中间结果，output 是最终
            // 结果）。只在启用且真正放大时分配。
            std::unique_ptr<krkr::sdl::gpu::Texture> superResolutionScratch;
            std::unique_ptr<krkr::sdl::gpu::Texture> superResolutionOutput;
            int superResolutionWidth = 0, superResolutionHeight = 0;
            render::TextureLease gpuSourceLease;
            // 最近一次引擎帧的来源，供参考帧截取（与呈现后端无关）。
            render::TextureLease lastSourceLease;
            iTVPTexture2D *lastSource = nullptr;
            std::vector<std::shared_ptr<VideoTrack>> videos;
            std::vector<ttstr> droppedFiles;
            Uint64 lastVideoTick = SDL_GetTicksNS();
            std::string caption = "krkr2";
            int width = 640, height = 480;
            int layerWidth = 640, layerHeight = 480;
            int mouseX = 0, mouseY = 0;
            bool visible = false, focused = false, minimized = false;
            bool pointerInside = false;
            bool dirty = true, closePending = false;
            bool layerFramePending = false;
            const bool wayland = UsesWayland();
            const bool android = UsesAndroid();
#if defined(TVP_PLATFORM_ANDROID)
            std::array<int, 10> lastGeometry{};
            std::optional<LayerMapping> presentedMapping;
#endif
            // Android 的原生 Surface 始终全屏，脚本窗口各自从窗口模式开始。
            bool scriptFullScreen = false;
            const std::shared_ptr<const settings::Settings> active =
                settings::CurrentSettings();
            bool showFps = active && active->render.showFps;
            const settings::SuperResolutionMode superResolutionMode = active
                ? active->render.superResolution
                : settings::SuperResolutionMode::Off;
            const float superResolutionSharpness =
                active ? active->render.srSharpness : 0.5f;
            const video::FrameInterpolationMode frameInterpolation = !active
                ? video::FrameInterpolationMode::Off
                : active->render.frameInterpolation ==
                    settings::FrameInterpolationMode::Blend
                ? video::FrameInterpolationMode::Blend
                : active->render.frameInterpolation ==
                    settings::FrameInterpolationMode::Flow
                ? video::FrameInterpolationMode::Flow
                : video::FrameInterpolationMode::Off;
            const bool superResolution =
                superResolutionMode != settings::SuperResolutionMode::Off;
            FrameRates rates{ SDL_GetTicksNS() };
#if defined(TVP_PLATFORM_ANDROID)
            int requestedLeft = 0, requestedTop = 0;
            float cursorScale = std::clamp(
                active ? active->android.cursorScale : 0.5f, 0.0f, 1.0f);
#endif
            bool programClosing = false;
            std::array<tjs_uint16, SDL_SCANCODE_COUNT> heldKeys{};
            std::array<bool, SDL_SCANCODE_COUNT> mouseKeyBindings{};
            std::bitset<0x200> padMouseKeys;
            unsigned heldPadKeys = 0;
            std::array<bool, 5> physicalButtons{};
            std::array<bool, 2> keyboardButtons{};
            bool touchMousePressed = false;
            bool touchMouseEnabled = true;
            bool touchMouseActive = false;
            tjs_int touchMouseContactId = 0;
            unsigned touchMouseClicks = 1;
            bool hasLastTouchMouseClick = false;
            Uint32 lastTouchMouseClickTick = 0;
            tjs_int lastTouchMouseClickX = 0;
            tjs_int lastTouchMouseClickY = 0;
            bool multiTouchActive = false;
            bool multiTouchMoved = false;
            bool multiTouchPressed = false;
            tTVPMouseButton multiTouchButton = mbLeft;
            SDL_FPoint multiTouchPoint{};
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
                // 所有平台直接呈现共享 GPU 设备的合成帧。设备或窗口
                // 认领失败时不回退，直接非零退出。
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
                    G_CoreLog.error("sdlgpu present unavailable: {}", why);
                    // 窗口在启动脚本里创建，这里的异常会被脚本管理器捕获
                    // 并继续（最终 exit 0），所以呈现初始化失败必须直接
                    // 以非零码退出。
                    std::fprintf(stderr, "GPU presentation unavailable: %s\n",
                                 why.c_str());
                    std::fflush(stderr);
                    std::exit(krkr::launch::FinishDesktopLaunch(1));
                }
                if(showFps && !PrepareFps())
                    G_CoreLog.error("FPS overlay unavailable: {}",
                                    SDL_GetError());
                SetPaintBoxSize(layerWidth, layerHeight);
#if defined(TVP_PLATFORM_ANDROID)
                SetUseMouseKey(active && active->android.virtualMouse);
#endif
                krkr::launch::CaptureLogWindow(window.get());
            }

            // 供主循环的验证钩子（固定尺寸、合成输入）使用。
            SDL_Window *Native() const { return window.get(); }
            tTJSNI_Window *EngineWindow() const { return native; }
            bool Live() const { return native != nullptr; }
            bool ReadyForMenu() {
                return presented && GetFormEnabled() && Front() && !minimized;
            }
            bool PrepareFps() {
                if(gpuFps.texture)
                    return true;
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!gpuFps.Create(dev) || !gpuFps.Render(rates.text)) {
                    gpuFps.Destroy(dev);
                    return false;
                }
                fpsOverlayPending = true;
                return true;
            }
            void CancelDialogInput() {
                droppedFiles.clear();
                ReleaseInput();
                QueueTouchCancellation();
            }
#if defined(TVP_PLATFORM_ANDROID)
            void MenuVisibilityChanged(bool open) {
                if(open) {
                    CancelDialogInput();
                }
                UpdateTextInput();
            }
            void ApplyLiveSetting(const std::string &key,
                                  const settings::Settings &next) {
                if(key == "show_fps")
                    showFps = next.render.showFps;
                else if(key == "vcursor_scale")
                    cursorScale = next.android.cursorScale;
                else if(key == "virtual_mouse")
                    SetUseMouseKey(next.android.virtualMouse);
                dirty = true;
            }
#endif
            bool Main() const { return Live() && native->IsMainWindow(); }
            SDL_WindowID Id() const { return SDL_GetWindowID(window.get()); }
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
                const auto px =
                    WindowPoint(static_cast<float>(x), static_cast<float>(y));
                const float windowX = static_cast<float>(px.x);
                const float windowY = static_cast<float>(px.y);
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
                if(!value)
                    ModalDialogBatch::Detach(window.get());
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
                if(!CanOverlapPresent() && !RetireGpuFrame())
                    throw std::runtime_error(SDL_GetError());
                if(std::holds_alternative<render::SdlGpuFrame>(presentation)) {
                    const auto *gpuFrame =
                        std::get_if<render::SdlGpuFrame>(&presentation);
                    if(!gpuFrame->texture) {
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
                        dirty = layerFramePending = true;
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
                gpuSourceTexture = UploadSoftwareFrame(*frame);
                gpuSourceWidth = frame->width;
                gpuSourceHeight = frame->height;
                if(gpuSourceTexture)
                    dirty = layerFramePending = true;
            }
            void InvalidateClose() override {
                ModalDialogBatch::Detach(window.get());
                if(window)
                    CloseModelessDialogs(window.get());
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
                    video->gpuPicture.reset();
                }
                videos.clear();
                ShutdownGpu();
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
                if(touchEnabled && !enabled) {
                    QueueTouchCancellation();
                    ResetMultiTouchMouse();
                }
                if(enabled && std::exchange(touchMousePressed, false))
                    UpdateMouseButton(mbLeft, 1, true);
                touchEnabled = enabled;
            }
            bool GetEnableTouch() const override { return touchEnabled; }
            void SetTouchMouseEnabled(bool enabled) override {
                if(touchMouseEnabled == enabled)
                    return;
                if(touchEnabled && !enabled)
                    CancelTouchMouse();
                touchMouseEnabled = enabled;
            }
            bool GetTouchMouseEnabled() const override {
                return touchMouseEnabled;
            }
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
                if(!videos.empty() && !RetireGpuFrame())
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

            void RecordUpdate(Uint64 elapsed) { rates.RecordUpdate(elapsed); }

            void TickFps(bool swap) {
                if(!Live())
                    return;
                const bool logRates =
                    EnvSwitchEnabled("KRKR2_FRAME_STATS", false);
                if((!showFps && !logRates) || !swap ||
                   !rates.Sample(SDL_GetTicksNS()))
                    return;
                if(logRates) {
                    std::fprintf(stderr,
                                 "[frame-rates] fps=%u ups=%u update_ms=%.2f\n",
                                 rates.fps, rates.ups, rates.updateMs);
                }
                if(!showFps)
                    return;
                // The overlay is created with the window and released in
                // ShutdownGpu; do not try to redraw it when creation failed
                // or after the window has begun tearing down.
                if(!gpuFps.renderer || !gpuFps.surface)
                    return;
                // 即使引擎没有新画面，数值变化也要触发一次窗口重绘；这在
                // !dirty 提前返回之前执行。
                dirty = true;
                if(gpuFps.Render(rates.text)) {
                    fpsOverlayPending = true;
                } else if(!fpsOverlayErrorLogged) {
                    fpsOverlayErrorLogged = true;
                    G_CoreLog.error("FPS overlay update failed: {}",
                                    SDL_GetError());
                }
            }

            // 只报告成功提交的新图层画面。单独重绘光标、视频或 FPS 仍按原
            // 口径计入 presented，但不让静态窗口进入连续动画节拍。
            bool Present(bool swap = true) {
                if(!Live())
                    return false;
                TickFps(swap);
                if(!Front() || !visible || minimized || !dirty)
                    return false;
                KRKR2_ZONE("engine.present.gpu");
                if(!PresentGpu(swap) || !swap)
                    return false;
                ++rates.presented;
                return std::exchange(layerFramePending, false);
            }

            // SDL 安全区相对整个 Surface，已经扣除了系统在窗口外保留的区域。
            // 只把与 Surface 重叠的部分换算到本轮实际绘制的物理目标。
            PresentationLayout Letterbox(int pw, int ph, int ww, int wh) const {
                WindowArea safe{ 0, 0, pw, ph };
                SDL_Rect rect{};
                if(android && SDL_GetWindowSafeArea(window.get(), &rect))
                    safe = SafePixelArea(
                        ww, wh, { rect.x, rect.y, rect.w, rect.h }, pw, ph);
                return FitLayer(safe, layerWidth, layerHeight);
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
                int logicalW = ww, logicalH = wh;
                if(android)
                    SDL_GetWindowSize(window.get(), &logicalW, &logicalH);
                const auto layout = Letterbox(ww, wh, logicalW, logicalH);
                const auto &box = layout.box;
                void *mainTexture = gpuSourceTexture;
                ApplySuperResolution(cmd, box.w, box.h, mainTexture);
                const krkr::sdl::gpu::PresentTarget mainTarget{
                    target, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
                };
                const krkr::sdl::gpu::PresentRect mainRect{ box.x, box.y, box.w,
                                                            box.h };
                gpuDevice->PresentInto(
                    cmd, mainTexture, mainTarget, mainRect, mainRect,
                    krkr::sdl::gpu::PresentFilter::Linear, false);
                if(CaptureOverlayEnabled()) {
                    PrepareVideoInterpolation(cmd);
                    // 与 PresentGpu 同一条叠加路径，只是目标换成离屏 RGBA8。
                    const krkr::sdl::gpu::PresentTarget present{
                        target, SDL_GPU_TEXTUREFORMAT_R8G8B8A8_UNORM
                    };
                    const auto snapshot =
                        RecordPresent(present, layout, false, false);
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
                krkr::render_metrics::RecordDownload(
                    krkr::render_metrics::TransferKind::Texture,
                    static_cast<std::uint64_t>(ww) * wh * 4u);
                SDL_EndGPUCopyPass(cp);
                SDL_GPUFence *fence =
                    gpu::SubmitAndAcquireFenceWithPendingUploads(
                        cmd, krkr::render_metrics::SubmitReason::Capture);
                bool saved = false;
                if(fence) {
                    krkr::render_metrics::MeasureFenceWait(
                        krkr::render_metrics::FenceReason::Capture, [&] {
                            return krkr::frame_stats::Measure(
                                &krkr::frame_stats::Counters::readbackWait,
                                SDL_WaitForGPUFences, dev, true, &fence, 1);
                        });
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
                superResolutionScratch.reset();
                superResolutionOutput.reset();
                superResolutionWidth = superResolutionHeight = 0;
                for(const auto &video : videos) {
                    for(auto &slot : video->frames) {
                        slot.texture.reset();
                        slot.serial = 0;
                        slot.hasLuma = false;
                    }
                    video->interpTexture.reset();
                    video->motionTexture.reset();
                    video->frameTexture = nullptr;
                    video->interpActive = false;
                }
                if(dev && window && window.use_count() == 1)
                    SDL_ReleaseWindowFromGPUDevice(dev, window.get());
                gpuDevice = nullptr;
            }

            // 帧首回收已完成提交。双帧满时只等待最早一帧。
            void RetirePresent() {
                RetireGpuFrame(CanOverlapPresent() ? 1 : 0);
            }

            FirstFrameGate reportedFrame;
            bool presented = false;
            void ReportFrame() {
                presented = true;
#if defined(TVP_PLATFORM_ANDROID)
                // 副窗口也可先完成共享交换链上的呈现。加载页只随
                // 当前有效前台窗口首帧移除，不依赖脚本主窗口。
                const auto events =
                    ReportFirstFrame(reportedFrame, &surface.firstFrame, Main(),
                                     Live(), Front());
#else
                const auto events = ReportFirstFrame(reportedFrame, nullptr,
                                                     Main(), Live(), Front());
#endif
                if(events.mainWindow)
                    krkr::launch::Event("first_frame");
#if defined(TVP_PLATFORM_ANDROID)
                if(events.androidSurface)
                    krkr::android::NotifyFirstFrame();
#endif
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
                    } else {
                        const bool done =
                            krkr::render_metrics::MeasureFenceWait(
                                krkr::render_metrics::FenceReason::Retire, [&] {
                                    return frame_stats::Measure(
                                        &frame_stats::Counters::presentWait,
                                        SDL_WaitForGPUFences, dev, true,
                                        &slot.fence, 1);
                                });
                        if(!done && !SDL_WaitForGPUIdle(dev))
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

            // 视频叠加层：IYUV 三平面 → RGBA → GPU 纹理（BT.601 limited →
            // sRGB）。
            bool ConvertVideoFrame(VideoTrack &track,
                                   const video::Yuv420Frame &frame) {
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!dev || frame.width <= 0 || frame.height <= 0 || !frame.y ||
                   !frame.u || !frame.v)
                    return false;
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
                    return false;
                }
                return true;
            }

            bool UploadVideoTexture(
                VideoTrack &track,
                std::unique_ptr<krkr::sdl::gpu::Texture> &texture,
                const video::Yuv420Frame &frame) {
                auto *dev = static_cast<SDL_GPUDevice *>(gpuDevice->Handle());
                if(!ConvertVideoFrame(track, frame))
                    return false;
                const int w = frame.width;
                const int h = frame.height;
                if(!texture || static_cast<int>(texture->GetWidth()) != w ||
                   static_cast<int>(texture->GetHeight()) != h) {
                    // 换尺寸才可能撞上在途命令缓冲；每帧都换的话这里会等到
                    // GPU 空闲，正常播放只在首帧发生一次。
                    if(texture && !RetireGpuFrame())
                        krkr::render_metrics::MeasureIdleWait([&] {
                            return krkr::frame_stats::Measure(
                                &krkr::frame_stats::Counters::wait,
                                SDL_WaitForGPUIdle, dev);
                        });
                    texture = std::make_unique<krkr::sdl::gpu::Texture>(
                        *gpuDevice, w, h, nullptr, 0, true);
                }
                texture->Update(track.gpuRgba.data(), TVPTextureFormat::RGBA,
                                w * 4, tTVPRect(0, 0, w, h));
                if(!texture->Upload()) {
                    texture.reset();
                    return false;
                }
                return true;
            }

            void PresentVideoGpu(VideoTrack &track,
                                 const video::Yuv420Frame &frame,
                                 const video::Yuv420Frame *next,
                                 const video::FrameTiming &timing,
                                 const video::Bounds &bounds) {
                if(frameInterpolation == video::FrameInterpolationMode::Off) {
                    track.frameTexture = nullptr;
                    if(!UploadVideoTexture(track, track.gpuPicture, frame))
                        return;
                    track.bounds = { float(bounds.left), float(bounds.top),
                                     float(bounds.width),
                                     float(bounds.height) };
                    dirty = true;
                    return;
                }
                if(timing.phase < 0.0f || timing.phase > 1.0f)
                    return;
                // 选择/提升当前帧纹理，保留另一槽作为下一帧。
                int current = track.currentSlot;
                int nextSlot = track.nextSlot;
                if(track.frames[current].serial != frame.serial) {
                    if(track.frames[nextSlot].serial == frame.serial) {
                        std::swap(current, nextSlot);
                    } else {
                        if(!UploadVideoTexture(
                               track, track.frames[current].texture, frame))
                            return;
                        track.frames[current].serial = frame.serial;
                        BuildVideoLumaSignature(frame.y, frame.width,
                                                frame.height, frame.width,
                                                track.frames[current].luma);
                        track.frames[current].hasLuma = true;
                        track.frames[current].width = frame.width;
                        track.frames[current].height = frame.height;
                    }
                }
                if(next && timing.hasNext &&
                   track.frames[nextSlot].serial != next->serial &&
                   track.frames[current].serial != next->serial) {
                    if(!UploadVideoTexture(
                           track, track.frames[nextSlot].texture, *next))
                        return;
                    track.frames[nextSlot].serial = next->serial;
                    BuildVideoLumaSignature(next->y, next->width, next->height,
                                            next->width,
                                            track.frames[nextSlot].luma);
                    track.frames[nextSlot].hasLuma = true;
                    track.frames[nextSlot].width = next->width;
                    track.frames[nextSlot].height = next->height;
                }
                track.currentSlot = current;
                track.nextSlot = nextSlot;
                auto &currentFrame = track.frames[current];
                auto &nextFrame = track.frames[nextSlot];
                const bool hasNext = next && timing.hasNext &&
                    nextFrame.serial == next->serial && nextFrame.texture &&
                    currentFrame.texture;
                const bool sceneCut = hasNext && currentFrame.hasLuma &&
                    nextFrame.hasLuma &&
                    IsVideoSceneCut(currentFrame.luma, nextFrame.luma);
                const float phase = std::clamp(timing.phase, 0.0f, 1.0f);
                bool active = hasNext && timing.running && phase > 0.0f &&
                    phase < 1.0f && !sceneCut;
                if(active) {
                    const int w = currentFrame.width;
                    const int h = currentFrame.height;
                    if(nextFrame.width != w || nextFrame.height != h)
                        active = false;
                    if(active &&
                       (!track.interpTexture || track.interpWidth != w ||
                        track.interpHeight != h)) {
                        if(track.interpTexture && !RetireGpuFrame())
                            return;
                        track.interpTexture =
                            std::make_unique<krkr::sdl::gpu::Texture>(
                                *gpuDevice, w, h, nullptr, 0, false);
                        if(!track.interpTexture->EnsureAllocated()) {
                            track.interpTexture.reset();
                            active = false;
                        } else {
                            track.interpWidth = w;
                            track.interpHeight = h;
                        }
                    }
                    if(active &&
                       frameInterpolation ==
                           video::FrameInterpolationMode::Flow) {
                        const int mw = (w + 15) / 16;
                        const int mh = (h + 15) / 16;
                        if(!track.motionTexture ||
                           static_cast<int>(track.motionTexture->GetWidth()) !=
                               mw ||
                           static_cast<int>(track.motionTexture->GetHeight()) !=
                               mh) {
                            if(track.motionTexture && !RetireGpuFrame())
                                return;
                            track.motionTexture =
                                std::make_unique<krkr::sdl::gpu::Texture>(
                                    *gpuDevice, mw, mh, nullptr, 0, false);
                            if(!track.motionTexture->EnsureAllocated()) {
                                track.motionTexture.reset();
                                active = false;
                            }
                        }
                    }
                }
                const bool boundsChanged =
                    track.bounds.x != float(bounds.left) ||
                    track.bounds.y != float(bounds.top) ||
                    track.bounds.w != float(bounds.width) ||
                    track.bounds.h != float(bounds.height);
                track.bounds = { float(bounds.left), float(bounds.top),
                                 float(bounds.width), float(bounds.height) };
                track.frameTexture = currentFrame.texture
                    ? currentFrame.texture->GpuHandle()
                    : nullptr;
                const bool changed = track.lastSerial != frame.serial ||
                    track.lastInterpActive != active ||
                    track.lastSceneCut != sceneCut ||
                    (active && track.lastPhase != phase) || boundsChanged;
                track.interpActive = active;
                track.interpSceneCut = sceneCut;
                track.interpPhase = phase;
                track.lastSerial = frame.serial;
                track.lastPhase = phase;
                track.lastInterpActive = active;
                track.lastSceneCut = sceneCut;
                if(changed)
                    dirty = true;
            }

            void PrepareVideoInterpolation(SDL_GPUCommandBuffer *cmd) {
                if(frameInterpolation == video::FrameInterpolationMode::Off)
                    return;
                for(const auto &video : videos) {
                    auto &track = *video;
                    const auto &current = track.frames[track.currentSlot];
                    const auto &next = track.frames[track.nextSlot];
                    track.frameTexture = current.texture
                        ? current.texture->GpuHandle()
                        : nullptr;
                    if(!video->visible || !video->pictureVisible ||
                       !track.interpActive || !current.texture ||
                       !next.texture || !track.interpTexture)
                        continue;
                    if(current.width != next.width ||
                       current.height != next.height)
                        continue;
                    const int w = current.width;
                    const int h = current.height;
                    const bool flow = frameInterpolation ==
                        video::FrameInterpolationMode::Flow;
                    if(flow && !track.motionTexture)
                        continue;
                    const auto start = krkr::render_metrics::Clock::now();
                    const bool ok = gpuDevice->FrameInterpolation(
                        cmd, current.texture->GpuHandle(),
                        next.texture->GpuHandle(),
                        track.interpTexture->GpuHandle(),
                        flow ? track.motionTexture->GpuHandle() : nullptr, w, h,
                        track.interpPhase, flow);
                    const auto ns = krkr::render_metrics::ElapsedNs(start);
                    unsigned long long bytes =
                        static_cast<unsigned long long>(w) *
                        static_cast<unsigned long long>(h) * 4u;
                    if(flow && track.motionTexture)
                        bytes += static_cast<unsigned long long>(
                                     track.motionTexture->GetWidth()) *
                            static_cast<unsigned long long>(
                                     track.motionTexture->GetHeight()) *
                            4u;
                    krkr::render_metrics::RecordFrameInterpolation(
                        ok, ok ? (flow ? 2u : 1u) : 0u, ns, bytes);
                    if(ok)
                        track.frameTexture = track.interpTexture->GpuHandle();
                }
            }

            bool ApplySuperResolution(SDL_GPUCommandBuffer *cmd, int dstW,
                                      int dstH, void *&texture) {
                if(!superResolution || !cmd || !gpuSourceTexture)
                    return false;
                const int srcW = gpuSourceWidth
                    ? static_cast<int>(gpuSourceWidth)
                    : layerWidth;
                const int srcH = gpuSourceHeight
                    ? static_cast<int>(gpuSourceHeight)
                    : layerHeight;
                if(!SuperResolutionApplies(srcW, srcH, dstW, dstH))
                    return false;
                if(!superResolutionScratch || !superResolutionOutput ||
                   superResolutionWidth != dstW ||
                   superResolutionHeight != dstH) {
                    if(superResolutionScratch && !RetireGpuFrame())
                        return false;
                    superResolutionScratch =
                        std::make_unique<krkr::sdl::gpu::Texture>(
                            *gpuDevice, dstW, dstH, nullptr, 0, false);
                    superResolutionOutput =
                        std::make_unique<krkr::sdl::gpu::Texture>(
                            *gpuDevice, dstW, dstH, nullptr, 0, false);
                    if(!superResolutionScratch->EnsureAllocated() ||
                       !superResolutionOutput->EnsureAllocated()) {
                        superResolutionScratch.reset();
                        superResolutionOutput.reset();
                        return false;
                    }
                    superResolutionWidth = dstW;
                    superResolutionHeight = dstH;
                }
                const auto mode = superResolutionMode ==
                        settings::SuperResolutionMode::Lanczos
                    ? krkr::sdl::gpu::Device::SuperResolutionMode::Lanczos
                    : krkr::sdl::gpu::Device::SuperResolutionMode::Fsr1;
                const auto start = krkr::render_metrics::Clock::now();
                const bool ok = gpuDevice->SuperResolution(
                    cmd, gpuSourceTexture, srcW, srcH,
                    superResolutionScratch->GpuHandle(),
                    superResolutionOutput->GpuHandle(), dstW, dstH, mode,
                    superResolutionSharpness);
                const auto ns = krkr::render_metrics::ElapsedNs(start);
                if(ok) {
                    texture = superResolutionOutput->GpuHandle();
                    const unsigned passes = mode ==
                                krkr::sdl::gpu::Device::SuperResolutionMode::
                                    Lanczos ||
                            superResolutionSharpness > 0.0f
                        ? 2u
                        : 1u;
                    const unsigned long long bytes =
                        static_cast<unsigned long long>(superResolutionWidth) *
                        static_cast<unsigned long long>(superResolutionHeight) *
                        8u;
                    krkr::render_metrics::RecordSuperResolution(passes, ns,
                                                                bytes);
                }
                return ok;
            }

            // 视频叠加层在窗口上的目标矩形：与主画面同一 letterbox 变换。
            // 截帧是否把叠加层（视频、虚拟光标）一起合成进去。
            //
            // 默认关：既有对拍基线（window_parity 的 reference/window 两组）
            // 只比较引擎图层内容，开与关会改变截帧像素，所以必须显式打开。
            // 打开后在离屏目标上走与 PresentGpu 相同的叠加绘制。
            static bool CaptureOverlayEnabled() {
                static const bool enabled =
                    krkr::sdl::EnvSwitchEnabled("KRKR2_CAPTURE_OVERLAY", false);
                return enabled;
            }

            gpu::PresentRect MapLayerRect(const PresentationLayout &layout,
                                          float x, float y, float w,
                                          float h) const {
                const auto &box = layout.box;
                const float sx =
                    android ? float(box.w) / layerWidth : layout.scale;
                const float sy =
                    android ? float(box.h) / layerHeight : layout.scale;
                return krkr::sdl::gpu::PresentRect{
                    box.x + static_cast<int>(std::lround(x * sx)),
                    box.y + static_cast<int>(std::lround(y * sy)),
                    std::max(1, static_cast<int>(std::lround(w * sx))),
                    std::max(1, static_cast<int>(std::lround(h * sy)))
                };
            }

            template <typename Emit>
            void RecordVideo(const Emit &emit,
                             const PresentationLayout &layout) {
                const auto &box = layout.box;
                if(box.w <= 0 || box.h <= 0)
                    return;
                // 裁剪到图层区域，不出界。
                const krkr::sdl::gpu::PresentRect clip{ box.x, box.y, box.w,
                                                        box.h };
                for(const auto &video : videos) {
                    void *texture = video->frameTexture
                        ? video->frameTexture
                        : (video->gpuPicture ? video->gpuPicture->GpuHandle()
                                             : nullptr);
                    if(!video->visible || !video->pictureVisible || !texture ||
                       video->bounds.w <= 0 || video->bounds.h <= 0)
                        continue;
                    const auto &bounds = video->bounds;
                    // SDL 纹理默认线性缩放；软件后端的视频纹理没有显式改过
                    // 缩放方式，这里跟随，边界像素才与软件后端一致。
                    emit({ texture,
                           MapLayerRect(layout, bounds.x, bounds.y, bounds.w,
                                        bounds.h),
                           clip, krkr::sdl::gpu::PresentFilter::Linear,
                           false });
                }
            }

            // 虚拟光标：软件路径用 SDL_RenderLines 画两条白线，这里生成一张
            // 带透明边缘的小纹理再按 alpha 叠加。几何与软件路径一致。
            template <typename Emit>
            void RecordCursor(const Emit &emit,
                              const PresentationLayout &layout) {
                const auto &box = layout.box;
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
                       MapLayerRect(layout, float(originX), float(originY),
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
                                               const PresentationLayout &layout,
                                               bool mainImage, bool fps,
                                               void *mainTexture = nullptr) {
                frame_stats::Timer timer(&frame_stats::Counters::snapshotBuild);
                const auto &box = layout.box;
                const auto &safe = layout.safe;
                return gpu::PresentSnapshot(target, [&](const auto &emit) {
                    if(mainImage &&
                       (mainTexture ? mainTexture : gpuSourceTexture)) {
                        const gpu::PresentRect rect{ box.x, box.y, box.w,
                                                     box.h };
                        emit({ mainTexture ? mainTexture : gpuSourceTexture,
                               rect, rect, gpu::PresentFilter::Linear, false });
                    }
                    RecordVideo(emit, layout);
                    RecordCursor(emit, layout);
                    // FPS 保留在安全区左上角，不受图层留边影响。
                    if(fps)
                        emit({ gpuFps.texture,
                               { safe.x, safe.y,
                                 kFpsOverlayWidth * kFpsOverlayScale,
                                 kFpsOverlayHeight * kFpsOverlayScale },
                               { safe.x, safe.y, safe.w, safe.h },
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
                if(swap)
                    krkr::render_metrics::RecordPresentAttempt();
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
                Uint32 swapWidth = 0, swapHeight = 0;
                const auto acquireStart = swap
                    ? krkr::render_metrics::Clock::now()
                    : krkr::render_metrics::Clock::time_point{};
                const bool acquired = krkr::frame_stats::Measure(
                    &krkr::frame_stats::Counters::acquire,
                    SDL_AcquireGPUSwapchainTexture, cmd, window.get(), &target,
                    &swapWidth, &swapHeight);
                if(swap) {
                    krkr::render_metrics::RecordPresentAcquire(
                        krkr::render_metrics::ElapsedNs(acquireStart));
                }
                if(!acquired) {
                    gpu::SubmitWithPendingUploads(
                        cmd, krkr::render_metrics::SubmitReason::Present);
                    return false;
                }
                if(!target) {
                    gpu::SubmitWithPendingUploads(
                        cmd, krkr::render_metrics::SubmitReason::Present);
                    return false;
                }
                // 交换链是物理像素：这里的 letterbox 与输入映射用的逻辑
                // 尺寸是两套空间，不能互换。
                int ww = static_cast<int>(swapWidth),
                    wh = static_cast<int>(swapHeight);
                if(!android)
                    SDL_GetWindowSizeInPixels(window.get(), &ww, &wh);
                if(ww <= 0 || wh <= 0) {
                    gpu::SubmitWithPendingUploads(
                        cmd, krkr::render_metrics::SubmitReason::Present);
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
                int logicalW = ww, logicalH = wh;
                if(android)
                    SDL_GetWindowSize(window.get(), &logicalW, &logicalH);
                const auto layout = Letterbox(ww, wh, logicalW, logicalH);
                const auto &box = layout.box;
                void *mainTexture = gpuSourceTexture;
                ApplySuperResolution(cmd, box.w, box.h, mainTexture);
                PrepareVideoInterpolation(cmd);
                const auto snapshot = RecordPresent(
                    present, layout, true,
                    drawFps && (fpsOverlayHasContent || uploadedFps),
                    mainTexture);
                SDL_GPUColorTargetInfo clearInfo{};
                clearInfo.texture = target;
                clearInfo.load_op = SDL_GPU_LOADOP_CLEAR;
                clearInfo.store_op = SDL_GPU_STOREOP_STORE;
                clearInfo.clear_color = SDL_FColor{ 0.0f, 0.0f, 0.0f, 1.0f };
                SDL_GPURenderPass *rp = frame_stats::BeginGPURenderPass(
                    cmd, &clearInfo, 1, nullptr);
                if(!rp) {
                    gpu::SubmitWithPendingUploads(
                        cmd, krkr::render_metrics::SubmitReason::Present);
                    return false;
                }
                ReplayPresent(*gpuDevice, rp, snapshot);
                SDL_EndGPURenderPass(rp);
                // 帧首或复用资源前再回收，提交时不等待。
                SDL_GPUFence *fence =
                    gpu::SubmitAndAcquireFenceWithPendingUploads(
                        cmd, krkr::render_metrics::SubmitReason::Present);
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
#if defined(TVP_PLATFORM_ANDROID)
                // 只使用已提交画面的映射。换链过渡帧与离屏截帧不覆盖输入状态。
                if(swap && android) {
                    const auto &s = layout.safe;
                    const std::array<int, 10> geometry{
                        logicalW, logicalH, ww,  wh,         s.x,
                        s.y,      s.w,      s.h, layerWidth, layerHeight
                    };
                    if(lastGeometry != geometry) {
                        lastGeometry = geometry;
                        presentedMapping =
                            PresentedMapping(box, logicalW, logicalH, ww, wh,
                                             layerWidth, layerHeight);
                        const auto &m = *presentedMapping;
                        G_CoreLog.info("[SafeArea] window={}x{} "
                                       "swapchain={}x{} safe=({},{},{}x{}) "
                                       "layer={}x{} box=({},{},{}x{}) "
                                       "inputOffset=({},{}) scale=({},{})",
                                       logicalW, logicalH, ww, wh, s.x, s.y,
                                       s.w, s.h, layerWidth, layerHeight, box.x,
                                       box.y, box.w, box.h, m.offsetX,
                                       m.offsetY, m.scaleX, m.scaleY);
                        if(attention)
                            UpdateAttentionPoint();
                    }
                }
#endif
                if(swap)
                    krkr::render_metrics::RecordPresentSuccess();
                return true;
            }

            bool Capture(const std::string &path) {
                if(!Live())
                    return false;
                dirty = true;
                Present(false);
                return CaptureGpu(path);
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
                            TVPPostInputEvent(
                                new tTVPOnResizeInputEvent(native));
                        }
                        break;
                    case SDL_EVENT_WINDOW_EXPOSED:
#if defined(TVP_PLATFORM_ANDROID)
                    case SDL_EVENT_WINDOW_SAFE_AREA_CHANGED:
#endif
                    case SDL_EVENT_WINDOW_PIXEL_SIZE_CHANGED:
                    case SDL_EVENT_WINDOW_DISPLAY_SCALE_CHANGED:
                    case SDL_EVENT_WINDOW_ENTER_FULLSCREEN:
                    case SDL_EVENT_WINDOW_LEAVE_FULLSCREEN:
                        if(event.window.windowID == id) {
                            RequestRepaint();
                            dirty = true;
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
                            const auto p = LayerPoint(touch.x * surfaceWidth,
                                                      touch.y * surfaceHeight);
                            touch.x = p.x;
                            touch.y = p.y;
                            TVPPostInputEvent(new TouchInput(*this, touch));
                        }
                        break;
                }
            }

        private:
            void UpdateVisibility(bool shown) {
                if(visible == shown)
                    return;
                visible = shown;
                droppedFiles.clear();
                if(visible) {
                    RequestRepaint();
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
                    lastMenuWindow = weak_from_this();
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
            LayerMapping InputMapping() const {
                int ww = 0, wh = 0;
#if defined(TVP_PLATFORM_ANDROID)
                if(android && presentedMapping)
                    return *presentedMapping;
#endif
                SDL_GetWindowSize(window.get(), &ww, &wh);
                if(android)
                    return PresentedMapping(Letterbox(ww, wh, ww, wh).box, ww,
                                            wh, ww, wh, layerWidth,
                                            layerHeight);
                return ComputeLayerMapping(ww, wh, layerWidth, layerHeight);
            }
            input::PointerPosition LayerPoint(float wx, float wy) const {
                const auto point = MapWindowToLayer(InputMapping(), wx, wy);
                return input::PointerPosition{ point.x, point.y };
            }

            input::PointerPixel WindowPoint(float x, float y) const {
                // 等比缩放后居中；尺寸同样取逻辑坐标（鼠标 warp 与 IME
                // 区域都用这个空间）。
                const auto point = MapLayerToWindow(InputMapping(), x, y);
                return input::PointerPixel{ static_cast<std::int32_t>(point.x),
                                            static_cast<std::int32_t>(
                                                point.y) };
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
                const bool requested =
#if defined(TVP_PLATFORM_ANDROID)
                    !menuOpen &&
#endif
                    GetWindowActive() && imeMode != imDisable &&
                    imeMode != imClose;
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
                CancelTouchMouse();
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
                    static_cast<Uint32>(event.timestamp / SDL_NS_PER_MS);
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
                    SyncTouchPointer(event.x, event.y);
                    native->OnTouchDown(event.x, event.y, 0, 0, nextContact);
                    if(contacts.size() == 1) {
                        TouchMouseDown(event.x, event.y, tick, nextContact);
                    } else {
                        if(contacts.size() == 2)
                            CancelTouchMouse();
                        UpdateMultiTouchSelection();
                    }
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
                        SyncTouchPointer(position.x, position.y);
                        native->OnTouchMove(position.x, position.y, 0, 0,
                                            point.id);
                        if(Live() && touchEnabled)
                            UpdateGestures();
                        if(multiTouchActive &&
                           (AnyContactMovedBeyondTap() || scaling || rotating))
                            multiTouchMoved = true;
                        if(Live() && touchEnabled && touchMouseActive &&
                           point.id == touchMouseContactId &&
                           contacts.size() == 1)
                            TouchMouseMove(position.x, position.y);
                    } else {
                        contacts.erase(contact);
                        scaling = rotating = false;
                        const bool cancelled =
                            event.type == SDL_EVENT_FINGER_CANCELED;
                        if(cancelled && multiTouchActive)
                            multiTouchMoved = true;
                        SyncTouchPointer(point.position.x, point.position.y);
                        native->OnTouchUp(point.position.x, point.position.y, 0,
                                          0, point.id, cancelled);
                        if(touchMouseActive && point.id == touchMouseContactId)
                            TouchMouseUp(point.position.x, point.position.y,
                                         tick, cancelled);
                        if(contacts.empty() && multiTouchActive) {
                            const bool emit = !cancelled && !multiTouchMoved &&
                                (multiTouchButton == mbRight ||
                                 multiTouchButton == mbMiddle);
                            const auto button = multiTouchButton;
                            const auto tapPoint = multiTouchPoint;
                            ResetMultiTouchMouse();
                            if(emit)
                                EmitMultiTouchButton(button, tapPoint);
                        }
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
                return SetPointerLayer(position.x, position.y);
            }
            bool SetPointerLayer(float x, float y) {
                const auto pixel = input::pointerPixel({ x, y });
                mouseX = pixel.x;
                mouseY = pixel.y;
                mouseVelocity.addMovement(TVPGetRoughTickCount32(), x, y);
                const bool inside =
                    x >= 0 && y >= 0 && x < layerWidth && y < layerHeight;
                UpdatePointerInside(inside);
                return inside;
            }
            void SyncTouchPointer(float x, float y) {
                if(touchMouseEnabled)
                    return;
                const auto pixel = input::pointerPixel({ x, y });
                mouseX = pixel.x;
                mouseY = pixel.y;
            }
            void ResetMultiTouchMouse() {
                multiTouchActive = false;
                multiTouchMoved = false;
                multiTouchPressed = false;
                multiTouchButton = mbLeft;
                multiTouchPoint = {};
            }
            SDL_FPoint ContactsMidpoint() const {
                SDL_FPoint midpoint{};
                if(contacts.empty())
                    return midpoint;
                for(const auto &contact : contacts) {
                    midpoint.x += contact.position.x;
                    midpoint.y += contact.position.y;
                }
                const auto count = static_cast<float>(contacts.size());
                midpoint.x /= count;
                midpoint.y /= count;
                return midpoint;
            }
            bool AnyContactMovedBeyondTap() const {
                constexpr float kTapSlop = 16.0f;
                for(const auto &contact : contacts) {
                    const float dx = contact.position.x - contact.start.x;
                    const float dy = contact.position.y - contact.start.y;
                    if(dx * dx + dy * dy > kTapSlop * kTapSlop)
                        return true;
                }
                return false;
            }
            void UpdateMultiTouchSelection() {
                if(!touchMouseEnabled || contacts.size() > 3) {
                    ResetMultiTouchMouse();
                    return;
                }
                if(contacts.size() == 2 || contacts.size() == 3) {
                    if(!multiTouchActive) {
                        multiTouchActive = true;
                        multiTouchMoved = false;
                        multiTouchPressed = false;
                        multiTouchButton =
                            contacts.size() == 2 ? mbRight : mbMiddle;
                        multiTouchPoint = ContactsMidpoint();
                    } else if(contacts.size() == 3) {
                        multiTouchButton = mbMiddle;
                        multiTouchPoint = ContactsMidpoint();
                    }
                }
            }
            void EmitMultiTouchButton(tTVPMouseButton button,
                                      SDL_FPoint point) {
                StopKeyboardCursor();
                if(!SetPointerLayer(point.x, point.y))
                    return;
                if(MouseCursorState == mcsTempHidden)
                    SetMouseCursorState(mcsVisible);
                multiTouchButton = button;
                multiTouchPressed = true;
                UpdateMouseButton(static_cast<std::size_t>(button), 1);
                multiTouchPressed = false;
                UpdateMouseButton(static_cast<std::size_t>(button), 1);
                multiTouchButton = mbLeft;
            }
            void CancelTouchMouse() {
                touchMouseActive = false;
                hasLastTouchMouseClick = false;
                if(std::exchange(touchMousePressed, false))
                    UpdateMouseButton(mbLeft, touchMouseClicks, true);
                ResetMultiTouchMouse();
            }
            void TouchMouseDown(float x, float y, Uint32 tick,
                                tjs_int contactId) {
                if(!touchEnabled || !touchMouseEnabled || touchMouseActive ||
                   multiTouchActive)
                    return;
                StopKeyboardCursor();
                if(!SetPointerLayer(x, y))
                    return;
                if(MouseCursorState == mcsTempHidden)
                    SetMouseCursorState(mcsVisible);
                const auto windowPoint = WindowPoint(x, y);
                TrackLeftDrag(float(windowPoint.x), float(windowPoint.y));
                unsigned clicks = 1;
                if(hasLastTouchMouseClick && tick >= lastTouchMouseClickTick &&
                   tick - lastTouchMouseClickTick <= 500 &&
                   std::abs(mouseX - lastTouchMouseClickX) <= 4 &&
                   std::abs(mouseY - lastTouchMouseClickY) <= 4)
                    clicks = 2;
                touchMouseClicks = clicks;
                touchMouseActive = true;
                touchMouseContactId = contactId;
                touchMousePressed = true;
                UpdateMouseButton(mbLeft, clicks);
            }
            void TouchMouseMove(float x, float y) {
                if(!touchEnabled || !touchMouseActive || !touchMousePressed)
                    return;
                StopKeyboardCursor();
                const bool inside = SetPointerLayer(x, y);
                if(MouseCursorState == mcsTempHidden)
                    SetMouseCursorState(mcsVisible);
                const auto windowPoint = WindowPoint(x, y);
                TrackLeftDrag(float(windowPoint.x), float(windowPoint.y));
                if(inside || PointerHeld())
                    TVPPostInputEvent(new tTVPOnMouseMoveInputEvent(
                                          native, mouseX, mouseY, ShiftFlags()),
                                      TVP_EPT_DISCARDABLE);
            }
            void TouchMouseUp(float x, float y, Uint32 tick, bool cancelled) {
                if(!touchMouseActive)
                    return;
                touchMouseActive = false;
                if(!touchMousePressed)
                    return;
                SetPointerLayer(x, y);
                touchMousePressed = false;
                const bool willClick =
                    !cancelled && pointerInside && leftPress.has_value();
                if(willClick) {
                    if(touchMouseClicks >= 2) {
                        hasLastTouchMouseClick = false;
                    } else {
                        hasLastTouchMouseClick = true;
                        lastTouchMouseClickTick = tick;
                        lastTouchMouseClickX = mouseX;
                        lastTouchMouseClickY = mouseY;
                    }
                } else {
                    hasLastTouchMouseClick = false;
                }
                UpdateMouseButton(mbLeft, touchMouseClicks, cancelled);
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
                    (button == mbLeft && touchMousePressed) ||
                    (multiTouchPressed && button == multiTouchButton);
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
                touchMouseActive = false;
                hasLastTouchMouseClick = false;
                ResetMultiTouchMouse();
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
            bool launcherEvents = false;
            long long frameCount = 0;
            bool measureUpdates = false;
            int exitCode = 0;
#if defined(TVP_PLATFORM_ANDROID)
            bool background = false;
            Uint64 frameInterval = 0;
            Uint64 nextFrame = 0;
#else
            const bool paceFrames =
                EnvSwitchEnabled("KRKR2_WINDOW_FRAME_PACING", true);
            DesktopFramePacer framePacer;
#endif
            bool ending = false;
#if KRKR2_ENABLE_UI_TEST_DRIVER
            std::filesystem::path dialogContractRequest;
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
            // A close and its acknowledgment can outlive the last dialog pump.
            krkr::launch::FlushDialogOutput();
#if defined(TVP_PLATFORM_ANDROID)
            krkr::android::PumpGameMenu(CurrentMenuWindow());
#else
            if(session->launcherEvents)
                krkr::launch::PumpLauncherMenu(CurrentMenuWindow());
#endif
            auto &windows = session->windows;
#if KRKR2_ENABLE_UI_TEST_DRIVER
            if(!session->dialogContractRequest.empty())
                TVPUpdateSDLDialogContract(session->dialogContractRequest);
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
            // 控制步进仍直接轮询，等待命令、虚拟时钟和模态消息循环沿用
            // 固定等待。实时前台连续刷新时，即使超时也要先泵一次事件。
            const auto pacedWindow = session->paceFrames &&
                    !session->controlMode && !session->paused && !modalWindow &&
                    !krkr::virtualclock::Enabled() && session->foreground &&
                    focusedWindow && focusedWindow->GetWindowActive()
                ? focusedWindow->Id()
                : 0;
            int timeout = DesktopFramePacer::IdleWaitMs;
            if(session->controlMode && !session->paused)
                timeout = 0;
            else if(pacedWindow)
                timeout =
                    session->framePacer.WaitMs(pacedWindow, SDL_GetTicksNS());
#endif
            if(krkr::frame_stats::Measure(
                   &krkr::frame_stats::Counters::eventWait,
                   SDL_WaitEventTimeout, &event, timeout)) {
                do {
                    if(!modelessDialogs.empty()) {
                        const auto it = modelessDialogs.find(
                            SDL_GetWindowFromEvent(&event));
                        if(it != modelessDialogs.end()) {
                            it->second->QueueEvent(event);
                            continue;
                        }
                    }
#if defined(TVP_PLATFORM_ANDROID)
                    if(event.type == SDL_EVENT_TERMINATING) {
                        session->ending = true;
                        return;
                    }
                    if(event.type == SDL_EVENT_WILL_ENTER_BACKGROUND)
                        session->background = true;
                    if(event.type == SDL_EVENT_DID_ENTER_FOREGROUND)
                        session->background = false;
                    if(menuOpen &&
                       ((event.type >= SDL_EVENT_KEY_DOWN &&
                         event.type <= SDL_EVENT_TEXT_EDITING_CANDIDATES) ||
                        (event.type >= SDL_EVENT_MOUSE_MOTION &&
                         event.type <= SDL_EVENT_MOUSE_WHEEL) ||
                        (event.type >= SDL_EVENT_FINGER_DOWN &&
                         event.type <= SDL_EVENT_FINGER_CANCELED)))
                        continue;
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
#if defined(TVP_PLATFORM_ANDROID)
                            !menuOpen &&
#endif
                                focusedWindow &&
                                focusedWindow->GetWindowActive()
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
            const bool foreground =
                active || modelessDialogs.count(keyboardFocus);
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
#else
            const krkr::event::AnimationFrameHint animation;
            const auto workStart = pacedWindow ? SDL_GetTicksNS() : 0;
            SDL_WindowID refreshed = 0;
#endif
            static const bool renderMetricsEnabled =
                EnvSwitchEnabled("KRKR2_RENDER_METRICS", false);
            krkr::render_metrics::FrameScope renderMetrics(
                renderMetricsEnabled);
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
#if defined(TVP_PLATFORM_ANDROID)
                window->Present();
#else
                if(window->Present() && pacedWindow && animation.Requested() &&
                   foreground && window.get() == focusedWindow &&
                   window->GetWindowActive() && window->Id() == pacedWindow)
                    refreshed = pacedWindow;
#endif
            }
#if !defined(TVP_PLATFORM_ANDROID)
            session->framePacer.Record(refreshed, workStart);
#endif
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
            if(renderMetrics.Active()) {
                static bool runHeaderWritten = false;
                if(!runHeaderWritten) {
                    runHeaderWritten = true;
                    const std::string buildInfo = krkr2::build::Json();
                    krkr::render_metrics::ReportRunHeader(stderr, "sdl3",
                                                          buildInfo.c_str());
                }
                krkr::render_metrics::SampleProcessRss(
                    TVPGetSelfUsedMemoryBytes());
                krkr::render_metrics::ReportCounters(
                    stderr, session->frameCount, renderMetrics.Data());
            }
        }
    } // namespace

    void RegisterModelessDialog(SDL_Window *window, ModelessDialog &dialog) {
        modelessDialogs.emplace(window, &dialog);
    }

    void UnregisterModelessDialog(SDL_Window *window) {
        modelessDialogs.erase(window);
    }

    SDL_Window *DialogParent() {
        if(!session || session->ending)
            return nullptr;
        SDL_Window *fallback = nullptr;
        auto *focus = SDL_GetKeyboardFocus();
        // A dialog opened from a modeless child belongs to that child's
        // game window, even when another game window is first in the list.
        while(focus && modelessDialogs.count(focus))
            focus = SDL_GetWindowParent(focus);
        for(const auto &window : session->windows) {
            if(!window->GetFormEnabled())
                continue;
            auto *candidate = window->Native();
            if(SDL_GetWindowFlags(candidate) &
               (SDL_WINDOW_HIDDEN | SDL_WINDOW_MINIMIZED))
                continue;
            if(candidate == focus)
                return candidate;
            // Startup scripts can show a dialog before the first focus event.
            if(!fallback || window.get() == focusedWindow)
                fallback = candidate;
        }
        return fallback;
    }

    bool PumpDialogWait(bool entering) {
        if(!session || session->ending || Application->IsTarminate())
            return false;
        if(entering && focusedWindow)
            focusedWindow->CancelDialogInput();
        return PumpModalDialog(nullptr, {});
    }

    bool
    PumpModalDialog(SDL_Window *dialog,
                    const std::function<void(const SDL_Event &)> &dispatch) {
        if(!session || session->ending || Application->IsTarminate())
            return false;
        ModalDialogBatch batch(dialog);

        SDL_PumpEvents();
        // Keep host lifecycle events in place. Requeuing them would reorder
        // events and run SDL event watchers a second time.
        SDL_FilterEvents(
            [](void *data, SDL_Event *event) {
                auto &queue = *static_cast<ModalDialogBatch *>(data);
                const auto type = event->type;
                if(type == SDL_EVENT_QUIT) {
                    queue.stop = true;
                    return true;
                }
                if((type >= SDL_EVENT_DROP_FILE &&
                    type <= SDL_EVENT_DROP_POSITION) ||
                   (type >= SDL_EVENT_JOYSTICK_AXIS_MOTION &&
                    type <= SDL_EVENT_JOYSTICK_BUTTON_UP) ||
                   type == SDL_EVENT_TEXT_EDITING_CANDIDATES)
                    return false;
                const bool gamepad = type >= SDL_EVENT_GAMEPAD_AXIS_MOTION &&
                    type <= SDL_EVENT_GAMEPAD_BUTTON_UP;
                const bool window = type >= SDL_EVENT_WINDOW_FIRST &&
                    type <= SDL_EVENT_WINDOW_LAST;
                const bool input = (type >= SDL_EVENT_KEY_DOWN &&
                                    type <= SDL_EVENT_TEXT_INPUT) ||
                    (type >= SDL_EVENT_MOUSE_MOTION &&
                     type <= SDL_EVENT_MOUSE_WHEEL) ||
                    (type >= SDL_EVENT_FINGER_DOWN &&
                     type <= SDL_EVENT_FINGER_CANCELED);
                if(!window && !input && !gamepad)
                    return true;
                auto *target = SDL_GetWindowFromEvent(event);
                if(!gamepad && (!queue.dialog || target != queue.dialog)) {
                    if(type == SDL_EVENT_WINDOW_CLOSE_REQUESTED &&
                       std::any_of(
                           session->windows.begin(), session->windows.end(),
                           [target](const auto &w) {
                               return w->Live() && w->Native() == target;
                           }))
                        queue.stop = true;
                    return window;
                }
                if(!queue.error) {
                    try {
                        queue.events.emplace_back(*event);
                    } catch(...) {
                        // Never unwind through the locked SDL event queue.
                        queue.error = std::current_exception();
                    }
                }
                return false;
            },
            &batch);
        if(batch.error)
            std::rethrow_exception(batch.error);
        if(batch.stop)
            return false;
        std::vector<Gamepads::Transition> ignored;
        for(const auto &queued : batch.events) {
            const auto event = queued.Get();
            // Track releases during the dialog so a held control can be
            // pressed again when the game resumes.
            if(session->gamepads.Handle(event, false, ignored))
                continue;
            dispatch(event);
            if(batch.stop)
                return false;
        }
        return true;
    }

    tTJSNI_Window *CurrentMenuWindow() {
        if(!session || session->ending)
            return nullptr;
        auto target = [](Window *w) {
            return w && w->ReadyForMenu() ? w->EngineWindow() : nullptr;
        };
        if(modalWindow)
            return target(modalWindow);
#if defined(TVP_PLATFORM_ANDROID)
        if(session->background || session->surface.visible.empty())
            return nullptr;
        return target(session->surface.visible.back());
#else
        if(focusedWindow)
            return target(focusedWindow);
        // Clicking the launcher takes OS focus away from the script window.
        if(auto last = lastMenuWindow.lock(); last && last->ReadyForMenu())
            return last->EngineWindow();
        for(auto &window : session->windows)
            if(window->ReadyForMenu())
                return window->EngineWindow();
        return nullptr;
#endif
    }

#if defined(TVP_PLATFORM_ANDROID)
    void SetGameMenuOpen(bool open) {
        if(!session || std::exchange(menuOpen, open) == open)
            return;
        if(focusedWindow)
            focusedWindow->MenuVisibilityChanged(open);
        else if(open)
            session->gamepads.CancelInput();
    }

    static const launch::SettingSpec *LiveSpec(const std::string &key) {
        if(key == "fps_limit" || key == "show_fps" ||
           key == "keep_screen_alive" || key == "virtual_mouse" ||
           key == "vcursor_scale")
            for(const auto &spec : launch::SettingSpecs())
                if(spec.id == key)
                    return &spec;
        return nullptr;
    }

    std::string GameSettingValue(const std::string &key) {
        const auto *spec = LiveSpec(key);
        if(!session || !spec)
            return {};
        if(key == "virtual_mouse" && focusedWindow)
            return focusedWindow->GetUseMouseKey() ? "1" : "0";
        return spec->read(*settings::RequireSettings());
    }

    bool ApplyGameSetting(const std::string &key, const std::string &value) {
        const auto *spec = LiveSpec(key);
        if(!session || !spec)
            return false;
        auto next =
            std::make_shared<settings::Settings>(*settings::RequireSettings());
        try {
            if(spec->booleanFlag) {
                if(value != "1" && value != "0" && value != "true" &&
                   value != "false")
                    return false;
                spec->apply(*next,
                            value == "1" || value == "true" ? "true" : "false");
            } else {
                spec->apply(*next, value);
            }
        } catch(const std::invalid_argument &) {
            return false;
        }
        if(key == "show_fps" && next->render.showFps) {
            for(auto &window : session->windows)
                if(window->Live() && !window->PrepareFps())
                    return false;
        }
        if(key == "keep_screen_alive" &&
           !(next->android.keepScreenAlive ? SDL_DisableScreenSaver()
                                           : SDL_EnableScreenSaver()))
            return false;
        if(key == "fps_limit") {
            session->frameInterval = SDL_NS_PER_SECOND / next->android.fpsLimit;
            session->nextFrame = 0;
        }
        session->measureUpdates = next->render.showFps ||
            EnvSwitchEnabled("KRKR2_FRAME_STATS", false);
        for(auto &window : session->windows)
            if(window->Live())
                window->ApplyLiveSetting(key, *next);
        settings::SetActiveSettings(std::move(next));
        return true;
    }
#endif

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
            host.launcherEvents =
                settings::RequireSettings()->launch.launcherEvents;
            host.measureUpdates = settings::RequireSettings()->render.showFps ||
                EnvSwitchEnabled("KRKR2_FRAME_STATS", false);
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
                host.dialogContractRequest = contractRequest(
                    TJS_W("-sdl-dialog-contract"), "sdl-dialog-input.txt");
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
                TVPLog(TVPLogLevel::Error, "startup", error.what());
#if defined(TVP_PLATFORM_ANDROID)
                ShowMessage(error.what(), "KrKr2", {});
#endif
            }
            // Invalidate engine windows before destroying their host forms.
            CloseModelessDialogs();
            CloseNativeDialogs();
            TVPSystemUninit();
        } catch(const std::exception &error) {
            std::fprintf(stderr, "krkr2: %s\n", error.what());
            TVPLog(TVPLogLevel::Error, "startup", error.what());
#if defined(TVP_PLATFORM_ANDROID)
            ShowMessage(error.what(), "KrKr2", {});
#endif
            result = 1;
        }
        session = nullptr;
        focusedWindow = modalWindow = nullptr;
        lastMenuWindow.reset();
#if defined(TVP_PLATFORM_ANDROID)
        menuOpen = false;
#endif
        // 引擎与窗口都已销毁，这时才能释放共享设备（内部先等 GPU 空闲）。
        // software 后端从未创建过设备，这里是空操作。
        krkr::sdl::gpu::ResetSharedDevice();
        return result;
    }
} // namespace krkr::sdl
