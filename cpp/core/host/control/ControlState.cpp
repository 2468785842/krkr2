#include "ControlState.h"

#include <algorithm>
#include <fstream>
#include <stdexcept>

#include "tjsCommHead.h"

#include "DrawDevice.h"
#include "LayerIntf.h"
#include "ScriptMgnIntf.h"
#include "WindowImpl.h"

#include <algorithm>
#include <stdexcept>

namespace krkr::control {
    void WriteBmp(const std::string &path, const Frame &frame, int scale) {
        if(!frame.Valid())
            throw std::runtime_error("No frame has been presented yet");
        scale = std::max(1, scale);
        const unsigned outWidth = std::max(1u, frame.width / unsigned(scale));
        const unsigned outHeight = std::max(1u, frame.height / unsigned(scale));
        const unsigned rowBytes = outWidth * 4u;
        const unsigned imageBytes = rowBytes * outHeight;

        std::vector<std::uint8_t> header(54, 0);
        header[0] = 'B';
        header[1] = 'M';
        const auto put32 = [&header](std::size_t offset, std::uint32_t value) {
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
            throw std::runtime_error("Cannot open screenshot path: " + path);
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
            throw std::runtime_error("Cannot write screenshot: " + path);
    }


    namespace {
        std::string Narrow(const ttstr &text) { return text.AsU8String(); }

        constexpr int kDefaultMaxDepth = 32;
        constexpr int kDefaultMaxNodes = 2000;

        nlohmann::json DescribeLayer(tTJSNI_BaseLayer *layer, int depth,
                                     int maxDepth, int &budget) {
            if(!layer || budget <= 0)
                return nullptr;
            --budget;

            nlohmann::json node;
            node["name"] = Narrow(layer->GetName());
            const tTVPRect &rect = layer->GetRect();
            node["left"] = rect.left;
            node["top"] = rect.top;
            node["width"] = rect.get_width();
            node["height"] = rect.get_height();
            node["visible"] = layer->GetVisible();
            node["opacity"] = layer->GetOpacity();
            node["seen"] = layer->IsSeen();
            node["type"] = Narrow(ttstr(layer->GetTypeNameString()));
            node["order"] = layer->GetAbsoluteOrderIndex();
            node["enabled"] = layer->GetNodeEnabled();
            node["hasImage"] = layer->GetHasImage();
            if(!layer->GetHint().IsEmpty())
                node["hint"] = Narrow(layer->GetHint());

            if(depth < maxDepth) {
                nlohmann::json children = nlohmann::json::array();
                const tjs_uint count = layer->GetCount();
                for(tjs_uint i = 0; i < count && budget > 0; ++i) {
                    auto *child = layer->GetChildren(static_cast<tjs_int>(i));
                    if(!child)
                        continue;
                    auto described =
                        DescribeLayer(child, depth + 1, maxDepth, budget);
                    if(!described.is_null())
                        children.push_back(std::move(described));
                }
                node["children"] = std::move(children);
            }
            return node;
        }

        tTJSNI_BaseLayer *PrimaryLayerOf(tTJSNI_Window *window) {
            if(!window)
                return nullptr;
            auto *device = window->GetDrawDevice();
            return device ? device->GetPrimaryLayer() : nullptr;
        }

        // Each expression is evaluated independently so one unavailable field
        // does not discard the others.
        nlohmann::json TryExpression(const char *expression) {
            try {
                tTJSVariant value;
                TVPExecuteExpression(ttstr(expression), &value);
                if(value.Type() == tvtVoid)
                    return nullptr;
                return Narrow(ttstr(value));
            } catch(...) {
                return nullptr;
            }
        }
    } // namespace

    std::uint64_t HashPixels(const std::vector<std::uint8_t> &rgba) {
        // FNV-1a over 64-bit words; the tail is folded byte by byte. Chosen
        // over a byte loop because this runs on every presented frame.
        constexpr std::uint64_t offset = 1469598103934665603ull;
        constexpr std::uint64_t prime = 1099511628211ull;
        std::uint64_t hash = offset;
        const std::size_t words = rgba.size() / sizeof(std::uint64_t);
        const auto *source =
            reinterpret_cast<const std::uint64_t *>(rgba.data());
        for(std::size_t i = 0; i < words; ++i) {
            hash ^= source[i];
            hash *= prime;
        }
        for(std::size_t i = words * sizeof(std::uint64_t); i < rgba.size();
            ++i) {
            hash ^= rgba[i];
            hash *= prime;
        }
        return hash;
    }

    nlohmann::json DescribeLayers(tTJSNI_Window *window, int maxDepth,
                                  int maxNodes) {
        auto *primary = PrimaryLayerOf(window);
        if(!primary)
            return nullptr;
        int budget = maxNodes > 0 ? maxNodes : kDefaultMaxNodes;
        return DescribeLayer(
            primary, 0, maxDepth > 0 ? maxDepth : kDefaultMaxDepth, budget);
    }

    nlohmann::json DescribeWindow(tTJSNI_Window *window, bool withLayers) {
        if(!window)
            return nullptr;
        nlohmann::json node;
        auto *primary = PrimaryLayerOf(window);
        node["primary"] = primary != nullptr;
        if(primary) {
            node["width"] = primary->GetWidth();
            node["height"] = primary->GetHeight();
        }
        node["main"] = window->IsMainWindow();
        node["visible"] = window->GetVisible();
        if(withLayers)
            node["layers"] = DescribeLayers(window, 0, 0);
        return node;
    }

    nlohmann::json DescribeWindows(bool withLayers) {
        const tjs_int count = TVPGetWindowCount();
        std::vector<tTJSNI_Window *> windows;
        windows.reserve(static_cast<std::size_t>(std::max(0, count)));
        for(tjs_int i = 0; i < count; ++i) {
            auto *window = TVPGetWindowListAt(i);
            if(window)
                windows.push_back(window);
        }
        nlohmann::json array = nlohmann::json::array();
        for(auto *window : windows)
            array.push_back(DescribeWindow(window, withLayers));
        return array;
    }

    nlohmann::json HitTest(tTJSNI_Window *window, int x, int y) {
        auto *primary = PrimaryLayerOf(window);
        if(!primary)
            return nullptr;
        // The enabled-layer query is the same path a real click takes, so a
        // script's onHitTest handler may run and decide the result.
        auto *hit = primary->GetMostFrontChildAt(x, y, false, false);
        if(!hit)
            return nullptr;
        nlohmann::json node;
        node["name"] = Narrow(hit->GetName());
        const tTVPRect &rect = hit->GetRect();
        node["left"] = rect.left;
        node["top"] = rect.top;
        node["width"] = rect.get_width();
        node["height"] = rect.get_height();
        node["type"] = Narrow(ttstr(hit->GetTypeNameString()));
        node["enabled"] = hit->GetNodeEnabled();
        return node;
    }

    nlohmann::json ScriptText() {
        nlohmann::json node;
        node["storage"] =
            TryExpression("(typeof kag == \"undefined\") ? \"\" : "
                          "string kag.conductor.curStorage");
        node["line"] = TryExpression("(typeof kag == \"undefined\") ? \"\" : "
                                     "string kag.conductor.curLine");
        node["text"] =
            TryExpression("(typeof kag == \"undefined\" || "
                          "kag.fore.messages.current === void || "
                          "kag.fore.messages.current.text === void) ? \"\" : "
                          "string kag.fore.messages.current.text");
        return node;
    }

    nlohmann::json EvaluateExpression(const std::string &expression) {
        tTJSVariant value;
        TVPExecuteExpression(ttstr(expression), &value);
        switch(value.Type()) {
            case tvtVoid:
                return nullptr;
            case tvtInteger:
                return static_cast<tjs_int64>(value.AsInteger());
            case tvtReal:
                return value.AsReal();
            case tvtString:
                return Narrow(ttstr(value));
            default:
                return Narrow(ttstr(value));
        }
    }
} // namespace krkr::control
