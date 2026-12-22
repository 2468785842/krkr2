#include "HeadlessHost.h"

#include "tjsCommHead.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <stdexcept>
#include <string>
#include <thread>
#include <vector>

#include "Application.h"
#include "locale/LocaleConfigManager.h"
#include "services/WritableStorage.h"
#include "settings/Settings.h"
#include "EventIntf.h"
#include "HostFrame.h"
#include "HostLifecycle.h"
#include "InputModifiers.h"
#include "MsgI18n.h"
#include "MsgIntf.h"
#include "TVPDialog.h"
#include "RenderHost.h"
#include "RenderManager.h"
#include "StorageIntf.h"
#include "TexturePresentation.h"
#include "SysInitIntf.h"
#include "TickCount.h"
#include "TimerIntf.h"
#include "VirtualClock.h"
#include "WaveMixer.h"
#include "WindowImpl.h"
#include "WindowIntf.h"
#include "WindowLayer.h"
#include "log/TVPInitLog.h"
#include "resources/LocalAssetReader.h"

#include "Determinism.h"
#include "HostDecls.h"
#include "Platform.h"
#include "control/ControlChannel.h"
#include "control/ControlCommands.h"
#include "control/ControlState.h"
#include "tjsMath.h"
#include "tjs.h"
#if KRKR2_ENABLE_SDL3_HOST
// 无头宿主也用引擎合成设备（renderer=hardware 时），退出时与窗口宿主同样
// 显式释放那台共享 SDL_GPUDevice。
#include "EnvSwitch.h"
#include "SdlGpu.h"
#endif

extern std::string TVPLastFatalError;
extern void (*TVPEmbeddedExitHandler)(int code);
extern void TVPUnloadInternalPlugins();
extern void TVPClearEventQueuesForRestart();
extern void TVPCloseAllWindowsForRestart();
extern void TVPClearStorageForRestart();
extern void TVPStopTimersForRestart();
extern void TVPClearScnearioCache();
extern void TVPClearGraphicCache();
extern void TVPClearXP3SegmentCache();
extern void TVPClearFontCache();
extern void TVPScreenTextClear();

namespace krkr::headless {
    namespace {
        // One frame is one 60 Hz step of game time. Small enough that KAG
        // transitions keep their shape, large enough that a long wait does not
        // need thousands of frames.
        constexpr std::uint32_t kFrameStepMs = 1000 / 60;

        class HeadlessWindow;
        struct Session;

        Session *session = nullptr;

        class HeadlessWindow final : public iWindowLayer {
        public:
            explicit HeadlessWindow(tTJSNI_Window *owner) : native(owner) {}

            [[nodiscard]] bool Live() const { return native != nullptr; }

            // 无头帧的**观察点**。UpdateDrawBuffer 只冻结 GPU 快照并递增
            // frame.serial（延迟下载）；真正把像素读回、算哈希、写
            // frame.width/height/hash 都在这里发生。契约（t2 复验并加固）：
            //   * frame.serial 每次 UpdateDrawBuffer 只 +1，与是否被观察无关；
            //   * 两次观察之间提交的中间帧不下载（coalesced），下一次观察拿到
            //     的是最后一次提交的内容——与改动前"每次提交都物化"的可见
            //     结果相同，因为旧的物化也只看最后一次提交；
            //   * 观察粒度（逐帧观察 vs 一次 step 后观察）不改变 (serial, hash)
            //     序列：serial 按提交计数，hash 只取决于被观察的那一帧。
            // 下载失败抛错而不是返回上一帧——不允许把旧帧当成通过。
            [[nodiscard]] const control::Frame &Frame() {
#if KRKR2_ENABLE_SDL3_HOST
                if(pendingFrame) {
                    // 不变量：pendingFrame 只会与"已冻结的快照"同时存在，
                    // InvalidateClose 会一起清掉两者。这里再查一次，避免将来
                    // 的改动把它变成空指针解引用。
                    if(!snapshot)
                        throw std::runtime_error(
                            "Headless frame snapshot is missing");
                    if(!snapshot->DownloadFrame())
                        throw std::runtime_error(
                            "Headless frame download failed");
                    SavePixels(snapshot->GetPresentationFrame());
                    pendingFrame = false;
                    ++downloadedFrames;
                }
#endif
                return frame;
            }
            bool SavePixels(const render::TextureFrame &presentation);
            ~HeadlessWindow() override;

            void SetPaintBoxSize(tjs_int w, tjs_int h) override {
                if(w <= 0 || h <= 0)
                    return;
                width = w;
                height = h;
            }

            bool GetFormEnabled() override { return Live() && visible; }

            void SetDefaultMouseCursor() override {}
            void GetCursorPos(tjs_int &x, tjs_int &y) override {
                x = mouseX;
                y = mouseY;
            }
            void SetCursorPos(tjs_int x, tjs_int y) override {
                mouseX = x;
                mouseY = y;
            }
            void SetHintText(const ttstr &text) override { hint = text; }
            void SetAttentionPoint(tjs_int, tjs_int,
                                   const tTVPFont *) override {}
            void ZoomRectangle(tjs_int &left, tjs_int &top, tjs_int &right,
                               tjs_int &bottom) override {
                // Zoom is reported through SetZoom; the layer coordinates are
                // already in paint-box space.
                (void)left;
                (void)top;
                (void)right;
                (void)bottom;
            }
            void BringToFront() override {}
            void ShowWindowAsModal() override;

            bool GetVisible() override { return visible; }
            void SetVisible(bool value) override {
                if(visible == value)
                    return;
                visible = value;
                if(!visible)
                    QueueCancellation();
                if(native)
                    TVPPostInputEvent(
                        new tTVPOnWindowActivateEvent(native, visible));
            }

            const char *GetCaption() override { return caption.c_str(); }
            void SetCaption(const std::string &value) override {
                caption = value;
            }

            void SetWidth(tjs_int value) override { SetSize(value, height); }
            void SetHeight(tjs_int value) override { SetSize(width, value); }
            void SetSize(tjs_int w, tjs_int h) override {
                if(w > 0)
                    width = w;
                if(h > 0)
                    height = h;
            }
            void GetSize(tjs_int &w, tjs_int &h) override {
                w = width;
                h = height;
            }
            [[nodiscard]] tjs_int GetWidth() const override { return width; }
            [[nodiscard]] tjs_int GetHeight() const override { return height; }
            void GetWinSize(tjs_int &w, tjs_int &h) override {
                w = width * ZoomNumer / ZoomDenom;
                h = height * ZoomNumer / ZoomDenom;
            }
            void SetZoom(tjs_int numer, tjs_int denom) override {
                if(numer <= 0 || denom <= 0)
                    TVPThrowExceptionMessage(
                        TJS_W("Window zoom must be positive"));
                ZoomNumer = numer;
                ZoomDenom = denom;
            }

            void UpdateDrawBuffer(iTVPTexture2D *source) override;

            void InvalidateClose() override {
                native = nullptr;
                frame = {};
#if KRKR2_ENABLE_SDL3_HOST
                // 待观察帧与快照必须一起清：只剩 pendingFrame 会让 Frame()
                // 走到空快照上（见 Frame() 的不变量检查）。
                snapshot.reset();
                pendingFrame = false;
#endif
            }
            bool GetWindowActive() override { return GetFormEnabled(); }
            void Close() override;
            void OnCloseQueryCalled(bool allowed) override;

            void InternalKeyDown(tjs_uint16 key, tjs_uint32 shift) override {
                if(native)
                    TVPPostInputEvent(
                        new tTVPOnKeyDownInputEvent(native, key, shift));
            }
            void OnKeyUp(tjs_uint16 key, int shift) override {
                if(native)
                    TVPPostInputEvent(
                        new tTVPOnKeyUpInputEvent(native, key, shift));
            }
            void OnKeyPress(tjs_uint16 key, int, bool, bool) override {
                if(native)
                    TVPPostInputEvent(
                        new tTVPOnKeyPressInputEvent(native, key));
            }

            tTVPImeMode GetDefaultImeMode() const override { return imDisable; }
            void SetDefaultImeMode(tTVPImeMode, bool) override {}
            void SetImeMode(tTVPImeMode) override {}
            void ResetImeMode() override {}

            void UpdateWindow(tTVPUpdateType) override {
                if(!native)
                    return;
                native->NotifyWindowExposureToLayer(
                    tTVPRect(0, 0, width, height));
                native->RequestUpdate();
                TVPDeliverWindowUpdateEvents();
            }

            void SetVisibleFromScript(bool value) override {
                SetVisible(value);
            }
            void SetUseMouseKey(bool value) override {
                mouseKeysEnabled = value;
            }
            [[nodiscard]] bool GetUseMouseKey() const override {
                return mouseKeysEnabled;
            }
            void ResetMouseVelocity() override {}
            void ResetTouchVelocity(tjs_int) override {}
            bool GetMouseVelocity(float &x, float &y,
                                  float &speed) const override {
                x = y = speed = 0;
                return false;
            }
            void TickBeat() override {}

            void RequestClose();
            void QueueCancellation();

            tTJSNI_Window *native;
            control::Frame frame;
#if KRKR2_ENABLE_SDL3_HOST
            std::unique_ptr<krkr::sdl::gpu::Texture> snapshot;
            bool pendingFrame = false;
#endif
            // 延迟下载的诊断计数（只在 KRKR2_GPU_STATS=1 的析构日志里读）：
            // submitted = 走延迟路径的 UpdateDrawBuffer 次数；
            // downloaded = 真正下载过像素的 Frame() 次数；
            // eager = 退回软件帧、当场取像素的次数（快照路径没生效的帧）。
            long long submittedFrames = 0;
            long long downloadedFrames = 0;
            long long eagerFrames = 0;
            std::string caption = "krkr2";
            ttstr hint;
            tjs_int width = 640;
            tjs_int height = 480;
            tjs_int mouseX = 0;
            tjs_int mouseY = 0;
            bool visible = true;
            bool pointerInside = false;
            bool mouseKeysEnabled = false;
            bool closePending = false;
        };

        void WriteBmp(const std::filesystem::path &path,
                      const control::Frame &frame, int scale);

        struct Session final : control::Host {
            std::vector<std::shared_ptr<HeadlessWindow>> windows;
            HeadlessWindow *modal = nullptr;
            HeadlessWindow *focused = nullptr;
            bool startedWindow = false;
            bool ending = false;
            long long frameCount = 0;
            int exitCode = 0;
            control::HostOps ops;

            Session() {
                ops.stepFrames = [this](int count) { StepFrames(count); };
                ops.requestQuit = [this](int code) { RequestQuit(code); };
                ops.live = [this] { return Live(); };
                ops.frameCount = [this] { return frameCount; };
                ops.target = [this] {
                    auto *target = Target();
                    return target ? target->native : nullptr;
                };
                ops.frame = [this] {
                    auto *target = Target();
                    return target ? &target->Frame() : nullptr;
                };
                ops.screenshot = [this](const std::string &path, int scale) {
                    auto *target = Target();
                    if(!target)
                        throw std::runtime_error("No live window");
                    WriteBmp(std::filesystem::u8path(path), target->Frame(),
                             scale);
                };
                // 无头宿主的 "window" 本来就是引擎软件帧，两个目标等价。
                ops.screenshotFrame = ops.screenshot;
                ops.pointer = [this](int x, int y) {
                    if(auto *target = Target()) {
                        target->mouseX = x;
                        target->mouseY = y;
                        target->pointerInside = true;
                    }
                };
            }

            [[nodiscard]] bool Live() const { return !windows.empty(); }

            [[nodiscard]] HeadlessWindow *Main() const {
                for(const auto &window : windows)
                    if(window->Live() && window->native->IsMainWindow())
                        return window.get();
                return windows.empty() ? nullptr : windows.back().get();
            }

            [[nodiscard]] HeadlessWindow *Target() const {
                return modal ? modal : Main();
            }

            void PumpFrame() {
                if(ending)
                    return;
                // The engine only ever observes the virtual clock, so a frame
                // is exactly one step of game time no matter how long the host
                // took to run it. Timers and audio follow the same step.
                // (An embedded session runs on the real clock, with real
                // timers and sound: nothing to advance by hand.)
                if(krkr::virtualclock::Enabled()) {
                    krkr::virtualclock::Advance(kFrameStepMs);
                    TVPAdvanceVirtualTimers();
                    TVPAdvanceNullAudio(kFrameStepMs);
                }
                TVPUpdateEngineFrame();
                ++frameCount;
                windows.erase(std::remove_if(windows.begin(), windows.end(),
                                             [](const auto &window) {
                                                 return !window->Live();
                                             }),
                              windows.end());
                if(modal && !modal->Live())
                    modal = nullptr;
                if(focused && !focused->Live())
                    focused = nullptr;
                if(windows.empty())
                    ending = true;
            }

            void StepFrames(int count) override {
                for(int i = 0; i < count && !ending; ++i)
                    PumpFrame();
            }

            void RequestQuit(int code) override {
                exitCode = code;
                ending = true;
            }

            nlohmann::json Dispatch(const std::string &method,
                                    const nlohmann::json &params) override {
                return control::DispatchCommand(ops, method, params);
            }
        };

        void WriteBmp(const std::filesystem::path &path,
                      const control::Frame &frame, int scale) {
            // 与窗口宿主共用同一份 BMP 写出逻辑（control::WriteBmp）。
            krkr::control::WriteBmp(path.u8string(), frame, scale);
        }

        void HeadlessWindow::UpdateDrawBuffer(iTVPTexture2D *source) {
            if(!source)
                return;
#if KRKR2_ENABLE_SDL3_HOST
            // 更新时冻结像素和序号。连续 step 中间未被观察的帧无需等待
            // CPU 读回或计算哈希，源图层随后被复用也不会改变已提交的帧。
            if(auto *hybrid =
                   dynamic_cast<krkr::sdl::gpu::HybridTexture *>(source);
               hybrid && hybrid->SnapshotFrame(snapshot)) {
                pendingFrame = true;
                ++frame.serial;
                ++submittedFrames;
                return;
            }
            pendingFrame = false;
#endif
            auto presentation = source->GetSoftwarePresentationFrame();
            if(SavePixels(presentation)) {
                ++frame.serial;
                ++eagerFrames;
            }
        }

        HeadlessWindow::~HeadlessWindow() {
#if KRKR2_ENABLE_SDL3_HOST
            // 延迟下载到底省了什么：submitted 与 downloaded 的差就是"提交过
            // 但从未被观察、因而没有整帧回读"的帧数；eager 是没走上快照路径、
            // 当场取软件帧的帧数。只做诊断，不改变任何行为。
            if(!krkr::sdl::EnvSwitchEnabled("KRKR2_GPU_STATS", false))
                return;
            std::fprintf(stderr,
                         "[headless] deferred frames submitted=%lld "
                         "downloaded=%lld coalesced=%lld eager=%lld\n",
                         submittedFrames, downloadedFrames,
                         submittedFrames - downloadedFrames, eagerFrames);
#endif
        }

        bool
        HeadlessWindow::SavePixels(const render::TextureFrame &presentation) {
            const auto *rgba = std::get_if<render::RGBAFrame>(&presentation);
            if(!rgba)
                throw std::runtime_error(
                    "Headless host requires a software RGBA frame");
            if(!rgba->width || !rgba->height)
                return false;
            const std::size_t rowBytes = std::size_t(rgba->width) * 4u;
            frame.rgba.resize(rowBytes * rgba->height);
            for(unsigned y = 0; y < rgba->height; ++y)
                std::memcpy(frame.rgba.data() + rowBytes * y, rgba->Row(y),
                            rowBytes);
            frame.width = rgba->width;
            frame.height = rgba->height;
            frame.hash = control::HashPixels(frame.rgba);
            return true;
        }

        void HeadlessWindow::QueueCancellation() {
            if(native)
                TVPPostInputEvent(new tTVPOnMouseUpInputEvent(
                    native, mouseX, mouseY, mbLeft, 0, true));
        }

        void HeadlessWindow::RequestClose() {
            if(!GetFormEnabled() || closePending)
                return;
            closePending = true;
            TVPPostInputEvent(new tTVPOnCloseInputEvent(native));
        }

        void HeadlessWindow::Close() {
            if(!Live() || closePending)
                return;
            auto *owner = native->GetOwnerNoAddRef();
            tTJSVariant canClose(true);
            static ttstr eventName(TJS_W("onCloseQuery"));
            closePending = true;
            try {
                TVPPostEvent(owner, owner, eventName, 0, TVP_EPT_IMMEDIATE, 1,
                             &canClose);
            } catch(...) {
                closePending = false;
                throw;
            }
            closePending = false;
        }

        void HeadlessWindow::OnCloseQueryCalled(bool allowed) {
            if(!closePending)
                return;
            closePending = false;
            if(allowed && native) {
                auto *owner = native->GetOwnerNoAddRef();
                owner->Invalidate(0, nullptr, nullptr, owner);
            }
        }

        void HeadlessWindow::ShowWindowAsModal() {
            if(session->modal == this)
                TVPThrowExceptionMessage(TJS_W("Window is already modal"));
            session->modal = this;
        }

    } // namespace

    bool Active() { return session != nullptr; }

    namespace {
        std::unique_ptr<Session> embedded;
        // The game ended (its script quit, or an error ended it): thrown by
        // the exit handler instead of ending the app.
        struct EmbeddedEnded {
            int code;
        };
        std::string embeddedError;
        // Why the game first asked to exit: the engine may catch our signal
        // and report it again as an "unknown error", which isn't the reason.
        bool embeddedExiting = false;
        std::string embeddedExitReason;
        // A game was started in this process already.
        bool embeddedRan = false;

        [[noreturn]] void EmbeddedExit(int code) {
            if(!embeddedExiting) {
                embeddedExiting = true;
                embeddedExitReason = TVPLastFatalError;
            }
            throw EmbeddedEnded{code};
        }
    } // namespace


    bool StartEmbedded(const std::string &game, std::uint32_t seed,
                       std::string &error) {
        if(embedded) {
            error = "A game is already running";
            return false;
        }
        // No one can dismiss a native modal box here: log instead (as Run).
        TVPSetModalDialogsSuppressed(true);
        embeddedError.clear();
        TVPLastFatalError.clear();
        embeddedExiting = false;
        embeddedExitReason.clear();
        TVPEmbeddedExitHandler = EmbeddedExit;
        TVPUninitKeepsProcess = true;
        TJS::TJSAbortRequested = false;
        try {
            // A game played before in this process: start from a clean engine.
            if(embeddedRan) {
                TVPStopTimersForRestart();
                TVPPrepareSystemRestart();
                TVPUnloadInternalPlugins();
                TVPCloseAllWindowsForRestart();
                TVPClearEventQueuesForRestart();
                TVPClearStorageForRestart();
                // Caches by file name: the next game has files of the same
                // names (first.ks, its images).
                TVPClearScnearioCache();
                TVPClearGraphicCache();
                TVPClearXP3SegmentCache();
                TVPClearFontCache();
                TVPScreenTextClear();
                Application->PrepareRestart();
            }
            embeddedRan = true;
            embedded = std::make_unique<Session>();
            if(!krkr::assets::CurrentReader())
                throw std::logic_error("Host resources are not initialized");
            krkr::host::RequireWritableStorage();
            krkr::render::RequireGpuBackend();
            session = embedded.get();
            TVPMainThreadID = std::this_thread::get_id();
            // A player, unlike the test runs: the real clock and real sound
            // (games wait for sounds to end, [ws]; the host steps one frame
            // per display frame, so game time keeps up with real time).
            (void)seed;
            {
                const auto configuredLanguage =
                    settings::RequireSettings()->locale.userLanguage;
                krkr::i18n::SetLanguage(configuredLanguage.empty()
                                            ? TVPGetCurrentLanguage()
                                            : configuredLanguage);
            }
            LocaleConfigManager::GetInstance()->Initialize(
                TVPGetCurrentLanguage());
            Application->StartApplication(ttstr(game));
            if(TJS::TJSAbortRequested) {
                error = "The game didn't finish starting (its scripts kept "
                        "running in a loop)";
                StopEmbedded();
                return false;
            }
            if(!embedded->Live()) {
                error = Application->IsTarminate()
                    ? "The game ended at startup"
                    : "The game opened no window";
                StopEmbedded();
                return false;
            }
            TVPOnHostForeground();
            return true;
        } catch(const EmbeddedEnded &) {
            // Already shut down by the engine (it showed the error).
            error = TJS::TJSAbortRequested
                ? "The game didn't finish starting (its scripts kept running "
                  "in a loop)"
                : embeddedExitReason.empty() ? "The game ended at startup"
                                             : embeddedExitReason;
            StopEmbedded();
            return false;
        } catch(const std::exception &failure) {
            error = failure.what();
        } catch(...) {
            error = "The game could not start";
        }
        StopEmbedded();
        return false;
    }

    nlohmann::json DispatchEmbedded(const std::string &method,
                                    const nlohmann::json &params) {
        if(!embedded)
            throw std::runtime_error("No game is running");
        return embedded->Dispatch(method, params);
    }

    const void *EmbeddedFrame(unsigned &width, unsigned &height,
                              std::uint64_t &serial) {
        if(!embedded)
            return nullptr;
        auto *target = embedded->Target();
        if(!target)
            return nullptr;
        const auto &frame = target->Frame();
        if(!frame.Valid())
            return nullptr;
        width = frame.width;
        height = frame.height;
        serial = frame.serial;
        return frame.rgba.data();
    }

    void StepEmbedded(int count) {
        if(!embedded)
            return;
        if(TJS::TJSAbortRequested) {
            // Given up on (stuck): it ends; the host stops it.
            if(embeddedError.empty())
                embeddedError = "The game stopped responding";
            embedded->ending = true;
            return;
        }
        try {
            embedded->StepFrames(count);
        } catch(const EmbeddedEnded &) {
            // The game quit, or an error ended it (already shut down).
            embeddedError = embeddedExitReason;
            embedded->ending = true;
            embedded->windows.clear();
        }
    }

    std::string EmbeddedError() { return embeddedError; }

    bool EmbeddedLive() {
        return embedded && embedded->Live() && !embedded->ending;
    }

    void StopEmbedded() {
        if(!embedded)
            return;
        // Scripts run while the game closes (its windows' finalizers).
        TJS::TJSAbortRequested = false;
        try {
            if(!TVPSystemUninitCalled) {
                if(Application->IsTarminate())
                    TVPUpdateEngineFrame();
                TVPCloseAllWindowsForRestart();
                TVPSystemUninit();
            }
            TVPStopTimersForRestart();
        } catch(...) {
        }
        session = nullptr;
        embedded.reset();
#if KRKR2_ENABLE_SDL3_HOST
        krkr::sdl::gpu::ResetSharedDevice();
#endif
    }

    iWindowLayer *CreateGameWindow(tTJSNI_Window *owner) {
        auto window = std::make_shared<HeadlessWindow>(owner);
        session->windows.push_back(window);
        session->startedWindow = true;
        if(!session->focused)
            session->focused = window.get();
        return window.get();
    }

    int Run(const std::string &game, const Options &options) {
        int result = 1;
        // 无头运行没有人能点掉原生模态框（脚本未捕获异常会经 System.inform 打开
        // 它），提前改成"只记日志"。
        TVPSetModalDialogsSuppressed(true);
        // stdout carries the protocol in control mode; move logs first so no
        // startup line can corrupt the stream.
        if(options.control)
            TVPRedirectLogsToStderr();
        try {
            Session host;
            if(!krkr::assets::CurrentReader())
                throw std::logic_error(
                    "Headless host resources are not initialized");
            krkr::host::RequireWritableStorage();
            // GPU 是唯一渲染后端（t5）：设备不可用就在这里失败，退出码非零，
            // 不进脚本引擎、也不创建 CPU 合成后端。
            krkr::render::RequireGpuBackend();
            session = &host;
            try {
                TVPMainThreadID = std::this_thread::get_id();
                // Everything below must be in place before the script engine
                // starts: the Math seed is read when Math is constructed, and
                // the timer thread decides at construction whether it sleeps.
                krkr::determinism::Enable(options.seed);
                TJS::TJSSetRandomSeed(options.seed);
                krkr::virtualclock::Enable(0);
                TVPUseNullAudioRenderer();
                {
                    const auto configuredLanguage =
                        settings::RequireSettings()->locale.userLanguage;
                    krkr::i18n::SetLanguage(configuredLanguage.empty()
                                                ? TVPGetCurrentLanguage()
                                                : configuredLanguage);
                }
                LocaleConfigManager::GetInstance()->Initialize(
                    TVPGetCurrentLanguage());
                Application->StartApplication(ttstr(game));

                if(host.Live()) {
                    TVPOnHostForeground();
                    if(options.control) {
                        control::Channel channel(host);
                        while(!host.ending)
                            if(!channel.WaitAndDispatch())
                                break;
                        result = host.exitCode;
                    } else {
                        long long remaining = options.frames;
                        while(host.Live() && !host.ending &&
                              (remaining < 0 || remaining > 0)) {
                            host.PumpFrame();
                            if(remaining > 0)
                                --remaining;
                        }
                        result = host.exitCode;
                    }
                } else if(!Application->IsTarminate()) {
                    // A script that deliberately runs without a window is not a
                    // failure; the SDL3 host draws the same distinction.
                    std::fprintf(
                        stderr,
                        "krkr2: headless startup created no game window\n");
                    result = 1;
                }

                if(Application->IsTarminate())
                    TVPUpdateEngineFrame();
            } catch(const std::exception &error) {
                std::fprintf(stderr, "krkr2: %s\n", error.what());
                result = 1;
            }
            TVPSystemUninit();
        } catch(const std::exception &error) {
            std::fprintf(stderr, "krkr2: %s\n", error.what());
            result = 1;
        }
        session = nullptr;
#if KRKR2_ENABLE_SDL3_HOST
        // 与 SdlHost::Run() 同一顺序：TVPSystemUninit 之后、session 清空之后
        // 释放共享设备（内部先 WaitForGPUIdle）。software 后端从未创建过设备，
        // 这里是空操作；headless 没有 SDL 窗口，因此没有待解绑的 claim。
        krkr::sdl::gpu::ResetSharedDevice();
#endif
        return result;
    }
} // namespace krkr::headless
