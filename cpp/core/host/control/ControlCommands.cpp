#include "ControlCommands.h"

#include "tjsCommHead.h"

#include "EventIntf.h"
#include "InputModifiers.h"
#include "InputState.h"
#include "WindowIntf.h"
#include "ScreenText.h"

#include <cstdint>
#include <filesystem>
#include <stdexcept>
#include <string>

namespace krkr::control {
    namespace {
        nlohmann::json FrameJson(const Frame *frame) {
            nlohmann::json node;
            if(!frame) {
                node["valid"] = false;
                return node;
            }
            node["valid"] = frame->Valid();
            node["width"] = frame->width;
            node["height"] = frame->height;
            node["serial"] = frame->serial;
            node["hash"] = frame->hash;
            return node;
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

        tTJSNI_Window *RequireWindow(const HostOps &ops) {
            auto *target = ops.target();
            if(!target)
                throw std::runtime_error("No live window");
            return target;
        }
    } // namespace

    nlohmann::json DispatchCommand(const HostOps &ops,
                                   const std::string &method,
                                   const nlohmann::json &params) {
        const auto integer = [&params](const char *name,
                                       long long fallback) -> long long {
            if(!params.contains(name) || !params[name].is_number())
                return fallback;
            return static_cast<long long>(params[name].get<double>());
        };
        const auto textField = [](const nlohmann::json &value,
                                  const char *name) -> std::string {
            if(!value.contains(name) || !value[name].is_string())
                return {};
            return value[name].get<std::string>();
        };

        if(method == "step") {
            const auto frames = static_cast<int>(integer("frames", 1));
            if(frames < 0 || frames > 100000)
                throw std::runtime_error("frames must be 0..100000");
            ops.stepFrames(frames);
            nlohmann::json result;
            result["frames"] = ops.frameCount();
            result["live"] = ops.live();
            result["frame"] = FrameJson(ops.frame());
            return result;
        }

        if(method == "state") {
            const bool layers = params.value("layers", true);
            nlohmann::json result;
            result["frames"] = ops.frameCount();
            result["live"] = ops.live();
            result["windows"] = DescribeWindows(layers);
            result["frame"] = FrameJson(ops.frame());
            if(params.value("text", false))
                result["text"] = ScriptText();
            return result;
        }

        if(method == "text")
            return ScriptText();

        // The characters on screen now (the game's own text), in the order
        // they were drawn: text, box (x, y, w, h in game pixels), vertical,
        // which layer.
        if(method == "screen_text") {
            nlohmann::json glyphs = nlohmann::json::array();
            for(const auto &g : TVPScreenTextNow()) {
                glyphs.push_back({{"t", g.text},
                                  {"x", g.x},
                                  {"y", g.y},
                                  {"w", g.w},
                                  {"h", g.h},
                                  {"v", g.vertical},
                                  {"l", g.layer}});
            }
            nlohmann::json result;
            result["glyphs"] = glyphs;
            return result;
        }

        if(method == "hit") {
            return HitTest(RequireWindow(ops),
                           static_cast<int>(integer("x", 0)),
                           static_cast<int>(integer("y", 0)));
        }

        if(method == "click") {
            auto *native = RequireWindow(ops);
            const auto x = static_cast<tjs_int>(integer("x", 0));
            const auto y = static_cast<tjs_int>(integer("y", 0));
            const auto button =
                MouseButtonFromName(params.value("button", "left"));
            const bool twice = params.value("double", false);
            if(ops.pointer)
                ops.pointer(x, y);
            auto &state = input::sharedState();
            const auto key = MouseStateKey(button);
            TVPPostInputEvent(new tTVPOnMouseMoveInputEvent(native, x, y, 0));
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

        // A pointer that stays down between commands (touch and hold, drag):
        // `phase` is "down", "move" or "up". A press that ends without moving
        // also clicks, as `click` does.
        if(method == "pointer") {
            auto *native = RequireWindow(ops);
            const auto x = static_cast<tjs_int>(integer("x", 0));
            const auto y = static_cast<tjs_int>(integer("y", 0));
            const auto phase = params.value("phase", std::string("move"));
            const auto button =
                MouseButtonFromName(params.value("button", "left"));
            if(ops.pointer)
                ops.pointer(x, y);
            auto &state = input::sharedState();
            const auto key = MouseStateKey(button);
            TVPPostInputEvent(new tTVPOnMouseMoveInputEvent(native, x, y, 0));
            if(phase == "down") {
                state.press(key);
                TVPPostInputEvent(
                    new tTVPOnMouseDownInputEvent(native, x, y, button, 0));
            } else if(phase == "up") {
                state.release(key);
                TVPPostInputEvent(
                    new tTVPOnMouseUpInputEvent(native, x, y, button, 0));
                if(params.value("click", false))
                    TVPPostInputEvent(new tTVPOnClickInputEvent(native, x, y));
            } else if(phase != "move") {
                throw std::runtime_error("phase must be down, move or up");
            }
            nlohmann::json result;
            result["x"] = x;
            result["y"] = y;
            result["phase"] = phase;
            return result;
        }

        if(method == "key") {
            auto *native = RequireWindow(ops);
            const auto vk = static_cast<tjs_uint>(integer("vk", 0));
            const bool down = params.value("down", true);
            if(down) {
                input::sharedState().press(vk);
                TVPPostInputEvent(new tTVPOnKeyDownInputEvent(native, vk, 0));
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
            auto *native = RequireWindow(ops);
            const auto code = static_cast<tjs_char>(integer("code", 0));
            TVPPostInputEvent(new tTVPOnKeyPressInputEvent(native, code));
            nlohmann::json result;
            result["code"] = static_cast<int>(code);
            return result;
        }

        if(method == "screenshot") {
            RequireWindow(ops);
            const auto path = params.value("path", std::string());
            if(path.empty())
                throw std::runtime_error("path is required");
            const auto scale = static_cast<int>(integer("scale", 1));
            const auto target = params.value("target", std::string("window"));
            const auto resolved =
                std::filesystem::absolute(std::filesystem::u8path(path));
            if(target == "frame") {
                if(!ops.screenshotFrame)
                    throw std::runtime_error(
                        "frame screenshots are not supported by this host");
                ops.screenshotFrame(resolved.u8string(), scale);
            } else if(target == "window") {
                ops.screenshot(resolved.u8string(), scale);
            } else {
                throw std::runtime_error(
                    "target must be \"window\" or \"frame\"");
            }
            nlohmann::json result;
            result["path"] = resolved.u8string();
            result["frame"] = FrameJson(ops.frame());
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
                if(textField(text, "text").find(needle) != std::string::npos)
                    break;
                if(!ops.live())
                    break;
                ops.stepFrames(1);
                ++used;
                text = ScriptText();
            }
            nlohmann::json result;
            result["found"] =
                textField(text, "text").find(needle) != std::string::npos;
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
            auto *frame = ops.frame();
            if(frame)
                previous = frame->hash;
            while(used < limit && ops.live()) {
                ops.stepFrames(1);
                ++used;
                frame = ops.frame();
                const auto current = frame ? frame->hash : 0;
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
            result["frame"] = FrameJson(ops.frame());
            return result;
        }

        if(method == "quit") {
            ops.requestQuit(static_cast<int>(integer("code", 0)));
            nlohmann::json result;
            result["frames"] = ops.frameCount();
            return result;
        }

        throw std::runtime_error("Unknown method: " + method);
    }
} // namespace krkr::control
