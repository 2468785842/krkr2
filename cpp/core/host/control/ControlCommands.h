#pragma once

#include <functional>
#include <string>

#include <nlohmann/json.hpp>

#include "ControlState.h"

class tTJSNI_Window;

namespace krkr::control {
    // Host-specific operations behind the shared command table. A window host
    // and the headless host differ only in these callbacks; the JSON-RPC
    // method semantics stay identical.
    struct HostOps {
        // Run `count` engine frames including event delivery and presentation.
        std::function<void(int)> stepFrames;
        // Ask the host to stop after the current command.
        std::function<void(int)> requestQuit;
        std::function<bool()> live;
        std::function<long long()> frameCount;
        // Window input commands and state queries act on this window: the
        // modal one when a script opened it, else the host's main window.
        std::function<tTJSNI_Window *()> target;
        // Last frame the target presented; null when nothing was presented.
        std::function<const Frame *()> frame;
        // Write one screenshot of the target. The host decides whether that is
        // the engine frame (headless) or the window pixels; `scale` is an
        // integer downsample where the host's presentation supports it.
        std::function<void(const std::string &path, int scale)> screenshot;
        // 可选：写引擎软件帧（图层尺寸）。窗口宿主用它把检查点对拍到无头口径；
        // 未提供时 "target=frame" 的截图请求会报错而不是静默换目标。
        std::function<void(const std::string &path, int scale)> screenshotFrame;
        // Optional: mirror RPC pointer coordinates into the host window state.
        std::function<void(int x, int y)> pointer;
    };

    // Execute one mutually exclusive method and return its JSON result. Throw
    // std::runtime_error for client errors: the message is reported back to
    // the caller as a JSON-RPC error.
    nlohmann::json DispatchCommand(const HostOps &ops,
                                   const std::string &method,
                                   const nlohmann::json &params);
} // namespace krkr::control
