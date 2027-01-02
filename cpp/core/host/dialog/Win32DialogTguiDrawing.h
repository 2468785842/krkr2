#pragma once

#include "Win32DialogDrawing.h"

#include <TGUI/TGUI.hpp>

#include <algorithm>
#include <cmath>
#include <limits>
#include <unordered_map>

namespace krkr::dialog {
    inline void DrawTextCell(tgui::BackendRenderTarget &target,
                             tgui::RenderStates states, tgui::Vector2f size,
                             const tgui::String &label, tgui::Color color,
                             const tgui::Font &font, unsigned textSize,
                             bool center = false) {
        if(size.x <= 0 || size.y <= 0)
            return;
        tgui::Text text;
        text.setFont(font);
        text.setCharacterSize(textSize);
        text.setColor(color);
        text.setString(label);
        target.addClippingLayer(states, { {}, size });
        const auto extent = text.getSize();
        states.transform.translate(
            { center ? std::floor((size.x - extent.x) / 2) : 4.f,
              std::floor((size.y - extent.y) / 2) });
        target.drawText(states, text);
        target.removeClippingLayer();
    }

    // TGUI visits widgets during prepareDraw, before SDL_BeginGPURenderPass.
    // Keep textures for just the rows drawn on this pass. Scrolling, resizing
    // or a new onDrawItem result only invalidates the affected sprites.
    class TguiDrawingCache {
        struct Entry {
            DialogDrawItem source;
            int width = 0, height = 0;
            bool used = false;
            std::vector<tgui::Sprite> sprites;

            void Upload(const DialogImage &pixels) {
                sprites.clear();
                if(pixels.rgba.empty())
                    return;
                // A long thin control can fit the overall pixel budget yet
                // exceed the device's maximum texture dimension.
                constexpr int tile = 4096;
                std::vector<std::uint8_t> packed;
                for(int y = 0; y < height; y += tile) {
                    for(int x = 0; x < width; x += tile) {
                        const int w = std::min(tile, width - x);
                        const int h = std::min(tile, height - y);
                        const auto *data = pixels.rgba.data() +
                            (std::size_t(y) * width + x) * 4;
                        if(w != width) {
                            packed.resize(std::size_t(w) * h * 4);
                            for(int row = 0; row < h; ++row)
                                std::copy_n(data + std::size_t(row) * width * 4,
                                            w * 4, packed.data() + row * w * 4);
                            data = packed.data();
                        }
                        tgui::Texture texture;
                        texture.loadFromPixelData({ unsigned(w), unsigned(h) },
                                                  data);
                        auto &sprite = sprites.emplace_back();
                        sprite.setTexture(texture);
                        sprite.setSize({ float(w), float(h) });
                        sprite.setPosition({ float(x), float(y) });
                    }
                }
            }
        };
        std::unordered_map<std::size_t, Entry> layers_;

    public:
        class Frame {
            TguiDrawingCache &cache_;

        public:
            explicit Frame(TguiDrawingCache &cache) : cache_(cache) {}
            Frame(const Frame &) = delete;
            Frame &operator=(const Frame &) = delete;
            ~Frame() {
                auto &layers = cache_.layers_;
                for(auto it = layers.begin(); it != layers.end();) {
                    if(!it->second.used)
                        it = layers.erase(it);
                    else {
                        it->second.used = false;
                        ++it;
                    }
                }
            }

            void Draw(tgui::BackendRenderTarget &target,
                      const tgui::RenderStates &states, tgui::Vector2f extent,
                      std::size_t index,
                      const std::vector<DialogDrawCommand> &commands) {
                constexpr auto limit = float(std::numeric_limits<int>::max());
                if(commands.empty() || !(extent.x > 0 && extent.y > 0) ||
                   extent.x >= limit || extent.y >= limit)
                    return;
                const int w = int(std::ceil(extent.x)),
                          h = int(std::ceil(extent.y));
                auto &layer = cache_.layers_[index];
                layer.used = true;
                const bool changed = layer.width != w || layer.height != h ||
                    layer.source.commands != commands;
                if(changed) {
                    layer.source.commands = commands;
                    layer.width = w;
                    layer.height = h;
                    layer.Upload(RasterizeDrawing(layer.source, w, h));
                } else {
                    // Skip comparing equal pixels on subsequent frames if a
                    // script has replaced the image with an identical copy.
                    for(std::size_t i = 0; i < commands.size(); ++i)
                        if(layer.source.commands[i].image != commands[i].image)
                            layer.source.commands[i].image = commands[i].image;
                }
                if(!layer.sprites.empty()) {
                    target.addClippingLayer(states, { {}, extent });
                    for(const auto &sprite : layer.sprites)
                        target.drawSprite(states, sprite);
                    target.removeClippingLayer();
                }
            }
        };
    };

    // The base widget still paints its border, current state and setItemBitmap
    // texture. Keep the caption separate only while the owner supplies
    // commands.
    template <class Base>
    struct TguiOwnerCaption : Base {
        mutable TguiDrawingCache cache;
        std::vector<DialogDrawCommand> commands;
        tgui::String caption;
        tgui::Color foreground;
        bool center = false;

        void SetCaption(const std::string &text, const DialogDrawItem *owner,
                        tgui::Color color, bool centered) {
            if(owner && !owner->commands.empty()) {
                commands = owner->commands;
                caption = text;
                foreground = color;
                center = centered;
                if(!this->getText().empty())
                    this->setText({});
            } else {
                commands.clear();
                if(this->getText() != text)
                    this->setText(text);
            }
        }

        void draw(tgui::BackendRenderTarget &target,
                  tgui::RenderStates states) const override {
            Base::draw(target, states);
            TguiDrawingCache::Frame frame(cache);
            if(commands.empty())
                return;
            const auto size = this->getSize();
            frame.Draw(target, states, size, 0, commands);
            DrawTextCell(target, states, size, caption, foreground,
                         this->m_fontCached, this->m_textSizeCached, center);
        }
    };
} // namespace krkr::dialog
