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
#include "ConfigManager/GlobalConfigManager.h"
#include "ConfigManager/IndividualConfigManager.h"
#include "ConfigManager/LocaleConfigManager.h"
#include "ConfigManager/PreferenceDefaults.h"
#include "ConfigManager/PreferenceStorage.h"
#include "EventIntf.h"
#include "HeadlessControl.h"
#include "HeadlessState.h"
#include "HostFrame.h"
#include "HostLifecycle.h"
#include "InputModifiers.h"
#include "InputState.h"
#include "MsgIntf.h"
#include "TVPDialog.h"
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
#include "tjsMath.h"
#if KRKR2_ENABLE_SDL3_HOST
// 无头宿主也用引擎合成设备（renderer=hardware 时），退出时与窗口宿主同样
// 显式释放那台共享 SDL_GPUDevice。
#include "sdl3/SdlGpu.h"
#endif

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

            [[nodiscard]] const FrameBuffer &Frame() const { return frame; }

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
            FrameBuffer frame;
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

        struct Session final : ControlHost {
            std::vector<std::shared_ptr<HeadlessWindow>> windows;
            HeadlessWindow *modal = nullptr;
            HeadlessWindow *focused = nullptr;
            bool startedWindow = false;
            bool ending = false;
            long long frameCount = 0;
            int exitCode = 0;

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
                krkr::virtualclock::Advance(kFrameStepMs);
                TVPAdvanceVirtualTimers();
                TVPAdvanceNullAudio(kFrameStepMs);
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
                                    const nlohmann::json &params) override;
        };

        nlohmann::json FrameJson(const HeadlessWindow *window) {
            nlohmann::json node;
            if(!window) {
                node["valid"] = false;
                return node;
            }
            const auto &frame = window->Frame();
            node["valid"] = frame.Valid();
            node["width"] = frame.width;
            node["height"] = frame.height;
            node["serial"] = frame.serial;
            node["hash"] = frame.hash;
            return node;
        }

        void WriteBmp(const std::filesystem::path &path,
                      const FrameBuffer &frame, int scale) {
            if(!frame.Valid())
                throw std::runtime_error("No frame has been presented yet");
            scale = std::max(1, scale);
            const unsigned outWidth =
                std::max(1u, frame.width / unsigned(scale));
            const unsigned outHeight =
                std::max(1u, frame.height / unsigned(scale));
            const unsigned rowBytes = outWidth * 4u;
            const unsigned imageBytes = rowBytes * outHeight;

            std::vector<std::uint8_t> header(54, 0);
            header[0] = 'B';
            header[1] = 'M';
            const auto put32 = [&header](std::size_t offset,
                                         std::uint32_t value) {
                header[offset + 0] = std::uint8_t(value & 0xff);
                header[offset + 1] = std::uint8_t((value >> 8) & 0xff);
                header[offset + 2] = std::uint8_t((value >> 16) & 0xff);
                header[offset + 3] = std::uint8_t((value >> 24) & 0xff);
            };
            put32(2, 54u + imageBytes);
            put32(10, 54u);
            put32(14, 40u);
            put32(18, outWidth);
            put32(22, outHeight);
            put32(26, 1u);
            put32(28, 32u);
            put32(34, imageBytes);

            std::ofstream file(path, std::ios::binary | std::ios::trunc);
            if(!file)
                throw std::runtime_error("Cannot open screenshot path: " +
                                         path.u8string());
            file.write(reinterpret_cast<const char *>(header.data()),
                       static_cast<std::streamsize>(header.size()));
            std::vector<std::uint8_t> row(rowBytes);
            for(unsigned y = 0; y < outHeight; ++y) {
                const unsigned sourceY = outHeight - 1u - y;
                const auto *source = frame.rgba.data() +
                    std::size_t(sourceY * unsigned(scale)) * frame.width * 4u;
                for(unsigned x = 0; x < outWidth; ++x) {
                    const auto *pixel =
                        source + std::size_t(x * unsigned(scale)) * 4u;
                    row[x * 4u + 0] = pixel[2];
                    row[x * 4u + 1] = pixel[1];
                    row[x * 4u + 2] = pixel[0];
                    row[x * 4u + 3] = pixel[3];
                }
                file.write(reinterpret_cast<const char *>(row.data()),
                           static_cast<std::streamsize>(row.size()));
            }
            if(!file)
                throw std::runtime_error("Cannot write screenshot: " +
                                         path.u8string());
        }

        tTVPMouseButton MouseButtonFromName(const std::string &name) {
            if(name == "right")
                return mbRight;
            if(name == "middle")
                return mbMiddle;
            return mbLeft;
        }

        std::uint32_t MouseStateKey(tTVPMouseButton button) {
            switch(button) {
                case mbRight:
                    return input::key::rightMouse;
                case mbMiddle:
                    return input::key::middleMouse;
                default:
                    return input::key::leftMouse;
            }
        }

        void HeadlessWindow::UpdateDrawBuffer(iTVPTexture2D *source) {
            if(!source)
                return;
            // 无头宿主需要 CPU 像素做帧哈希，直接要软件帧（内部按需物化）。
            auto presentation = source->GetSoftwarePresentationFrame();
            const auto *rgba = std::get_if<render::RGBAFrame>(&presentation);
            if(!rgba)
                throw std::runtime_error(
                    "Headless host requires a software RGBA frame");
            if(!rgba->width || !rgba->height)
                return;
            const std::size_t rowBytes = std::size_t(rgba->width) * 4u;
            frame.rgba.resize(rowBytes * rgba->height);
            for(unsigned y = 0; y < rgba->height; ++y)
                std::memcpy(frame.rgba.data() + rowBytes * y, rgba->Row(y),
                            rowBytes);
            frame.width = rgba->width;
            frame.height = rgba->height;
            ++frame.serial;
            frame.hash = HashPixels(frame.rgba);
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

        nlohmann::json Session::Dispatch(const std::string &method,
                                         const nlohmann::json &params) {
            const auto integer = [&params](const char *name,
                                           long long fallback) -> long long {
                if(!params.contains(name) || !params[name].is_number())
                    return fallback;
                return static_cast<long long>(params[name].get<double>());
            };

            if(method == "step") {
                const auto frames = static_cast<int>(integer("frames", 1));
                if(frames < 0 || frames > 100000)
                    throw std::runtime_error("frames must be 0..100000");
                StepFrames(frames);
                nlohmann::json result;
                result["frames"] = frameCount;
                result["live"] = Live();
                result["frame"] = FrameJson(Target());
                return result;
            }

            if(method == "state") {
                const bool layers = params.value("layers", true);
                nlohmann::json result;
                result["frames"] = frameCount;
                result["live"] = Live();
                result["windows"] = DescribeWindows(layers);
                result["frame"] = FrameJson(Target());
                if(params.value("text", false))
                    result["text"] = ScriptText();
                return result;
            }

            if(method == "text")
                return ScriptText();

            if(method == "hit") {
                auto *target = Target();
                if(!target)
                    throw std::runtime_error("No live window");
                return HitTest(target->native,
                               static_cast<int>(integer("x", 0)),
                               static_cast<int>(integer("y", 0)));
            }

            if(method == "click") {
                auto *target = Target();
                if(!target || !target->native)
                    throw std::runtime_error("No live window");
                const auto x = static_cast<tjs_int>(integer("x", 0));
                const auto y = static_cast<tjs_int>(integer("y", 0));
                const auto button =
                    MouseButtonFromName(params.value("button", "left"));
                const bool twice = params.value("double", false);
                auto *native = target->native;
                target->mouseX = x;
                target->mouseY = y;
                target->pointerInside = true;
                auto &state = input::sharedState();
                const auto key = MouseStateKey(button);
                TVPPostInputEvent(
                    new tTVPOnMouseMoveInputEvent(native, x, y, 0));
                state.press(key);
                TVPPostInputEvent(
                    new tTVPOnMouseDownInputEvent(native, x, y, button, 0));
                state.release(key);
                TVPPostInputEvent(
                    new tTVPOnMouseUpInputEvent(native, x, y, button, 0));
                if(twice)
                    TVPPostInputEvent(
                        new tTVPOnDoubleClickInputEvent(native, x, y));
                else
                    TVPPostInputEvent(new tTVPOnClickInputEvent(native, x, y));
                nlohmann::json result;
                result["x"] = x;
                result["y"] = y;
                return result;
            }

            if(method == "key") {
                auto *target = Target();
                if(!target || !target->native)
                    throw std::runtime_error("No live window");
                const auto vk = static_cast<tjs_uint>(integer("vk", 0));
                const bool down = params.value("down", true);
                auto *native = target->native;
                if(down) {
                    input::sharedState().press(vk);
                    TVPPostInputEvent(
                        new tTVPOnKeyDownInputEvent(native, vk, 0));
                } else {
                    input::sharedState().release(vk);
                    TVPPostInputEvent(new tTVPOnKeyUpInputEvent(native, vk, 0));
                }
                nlohmann::json result;
                result["vk"] = vk;
                result["down"] = down;
                return result;
            }

            if(method == "keypress") {
                auto *target = Target();
                if(!target || !target->native)
                    throw std::runtime_error("No live window");
                const auto code = static_cast<tjs_char>(integer("code", 0));
                TVPPostInputEvent(
                    new tTVPOnKeyPressInputEvent(target->native, code));
                nlohmann::json result;
                result["code"] = static_cast<int>(code);
                return result;
            }

            if(method == "screenshot") {
                auto *target = Target();
                if(!target)
                    throw std::runtime_error("No live window");
                const auto path = params.value("path", std::string());
                if(path.empty())
                    throw std::runtime_error("path is required");
                const auto scale = static_cast<int>(integer("scale", 1));
                const auto resolved =
                    std::filesystem::absolute(std::filesystem::u8path(path));
                WriteBmp(resolved, target->Frame(), scale);
                nlohmann::json result;
                result["path"] = resolved.u8string();
                result["frame"] = FrameJson(target);
                return result;
            }

            if(method == "eval") {
                const auto script = params.value("script", std::string());
                if(script.empty())
                    throw std::runtime_error("script is required");
                nlohmann::json result;
                result["value"] = EvaluateExpression(script);
                return result;
            }

            if(method == "wait_text") {
                const auto needle = params.value("text", std::string());
                if(needle.empty())
                    throw std::runtime_error("text is required");
                const auto limit = static_cast<int>(integer("frames", 600));
                int used = 0;
                nlohmann::json text = ScriptText();
                while(used < limit) {
                    const auto current =
                        text.contains("text") && text["text"].is_string()
                        ? text["text"].get<std::string>()
                        : std::string();
                    if(current.find(needle) != std::string::npos)
                        break;
                    if(!Live())
                        break;
                    StepFrames(1);
                    ++used;
                    text = ScriptText();
                }
                const auto current =
                    text.contains("text") && text["text"].is_string()
                    ? text["text"].get<std::string>()
                    : std::string();
                nlohmann::json result;
                result["found"] = current.find(needle) != std::string::npos;
                result["frames"] = used;
                result["text"] = text;
                return result;
            }

            if(method == "wait_stable") {
                const auto stableFor = static_cast<int>(integer("stable", 3));
                const auto limit = static_cast<int>(integer("frames", 600));
                int used = 0;
                int stable = 0;
                std::uint64_t previous = 0;
                auto *target = Target();
                if(target)
                    previous = target->Frame().hash;
                while(used < limit && Live()) {
                    StepFrames(1);
                    ++used;
                    target = Target();
                    const auto current = target ? target->Frame().hash : 0;
                    if(current == previous)
                        ++stable;
                    else
                        stable = 0;
                    previous = current;
                    if(stable >= stableFor)
                        break;
                }
                nlohmann::json result;
                result["frames"] = used;
                result["stable"] = stable >= stableFor;
                result["frame"] = FrameJson(Target());
                return result;
            }

            if(method == "quit") {
                RequestQuit(static_cast<int>(integer("code", 0)));
                nlohmann::json result;
                result["frames"] = frameCount;
                return result;
            }

            throw std::runtime_error("Unknown method: " + method);
        }
    } // namespace

    bool Active() { return session != nullptr; }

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
            krkr::config::RequirePreferenceStorage();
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
                LocaleConfigManager::GetInstance()->Initialize(
                    TVPGetCurrentLanguage());
                TVPApplyRuntimePreferenceDefaults(
                    *GlobalConfigManager::GetInstance(), false);
                IndividualConfigManager::GetInstance()->UsePreferenceAt(
                    std::filesystem::u8path(game).parent_path().u8string());
                Application->StartApplication(ttstr(game));

                if(host.Live()) {
                    TVPOnHostForeground();
                    if(options.control) {
                        ControlServer server(host);
                        while(!host.ending)
                            if(!server.WaitAndDispatch())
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
