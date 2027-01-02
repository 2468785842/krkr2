#include "Win32DialogMemory.h"
#include "Win32DialogStdio.h"
#include "launch/DialogChannel.h"
#include "sdl3/MenuBridge.h"
#include "sdl3/SdlHost.h"
#include "settings/Settings.h"
#if defined(TVP_PLATFORM_ANDROID)
#include "sdl3/android/ActivityDialogs.h"
#endif

#include <nlohmann/json.hpp>
#include <chrono>
#include <cstdio>
#include <deque>
#include <map>
#include <thread>
#include <tuple>

namespace krkr::dialog {
    namespace {
        using Json = nlohmann::json;
        using Clock = std::chrono::steady_clock;
        using namespace std::chrono_literals;
        using launch::DialogChannelActive;
        using launch::DialogInputState;
        using launch::GetDialogInputState;
        using launch::SendDialogEvent;

        const char *TypeName(ItemType type) {
            switch(type) {
                case ItemType::Button:
                    return "button";
                case ItemType::CheckBox:
                    return "check";
                case ItemType::Radio:
                    return "radio";
                case ItemType::GroupBox:
                    return "group";
                case ItemType::Edit:
                    return "edit";
                case ItemType::Static:
                    return "static";
                case ItemType::Bitmap:
                    return "bitmap";
                case ItemType::ListBox:
                    return "list";
                case ItemType::ComboBox:
                    return "combo";
                case ItemType::ScrollBar:
                    return "scroll";
                case ItemType::TrackBar:
                    return "slider";
                case ItemType::ListView:
                    return "listview";
                case ItemType::Progress:
                    return "progress";
                case ItemType::Tab:
                    return "tab";
                default:
                    return "unknown";
            }
        }

        bool Integer(const Json &v, int &out) {
            if(!v.is_number_integer() ||
               (v.is_number_unsigned() && v.get<uint64_t>() > INT32_MAX))
                return false;
            const auto value = v.get<int64_t>();
            if(value < INT32_MIN || value > INT32_MAX)
                return false;
            out = int(value);
            return true;
        }

        std::string Base64(const uint8_t *bytes, size_t count) {
            constexpr char alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijkl"
                                        "mnopqrstuvwxyz0123456789+/";
            std::string text;
            text.reserve((count + 2) / 3 * 4);
            for(size_t i = 0; i < count; i += 3) {
                const unsigned a = bytes[i];
                const unsigned b = i + 1 < count ? bytes[i + 1] : 0;
                const unsigned c = i + 2 < count ? bytes[i + 2] : 0;
                text += alphabet[a >> 2];
                text += alphabet[((a & 3) << 4) | (b >> 4)];
                text +=
                    i + 1 < count ? alphabet[((b & 15) << 2) | (c >> 6)] : '=';
                text += i + 2 < count ? alphabet[c & 63] : '=';
            }
            return text;
        }

        // Only the owning dialog's Pump can enter its callbacks. Another
        // modeless pump may receive the command first. Queue by generation
        // rather than retaining any TJS objects across callbacks.
        using Key = std::pair<uint64_t, uint64_t>;
        std::map<Key, std::deque<Json>> pending;
        Clock::time_point lastInput;

        void Reply(const Json &request, bool accepted) {
            SendDialogEvent({ { "event", accepted ? "ack" : "error" },
                              { "request", request.at("request") } });
        }

        bool MenuClick(const Json &menu) {
            const auto options = settings::CurrentSettings();
            if(!options || !options->launch.launcherEvents ||
               options->launch.dialog != settings::DialogMode::Stdio)
                return false;
            for(const auto *field : { "session", "window", "version", "id" })
                if(!menu.contains(field) || !menu[field].is_number_unsigned())
                    return false;
            return krkr::menu::Click(sdl::CurrentMenuWindow(), menu["session"],
                                     menu["window"], menu["version"],
                                     menu["id"]);
        }

        void ReadCommands(const Key &key, bool modal) {
            for(int i = 0; i < 16; ++i) {
                auto msg = launch::ReadDialogCommand();
                if(msg.is_null())
                    break;
                lastInput = Clock::now();
                if(msg["command"] == "ping") {
                    Reply(msg, true);
                    continue;
                }
                if(msg["command"] == "menu_click") {
                    Reply(msg, !modal && MenuClick(msg["menu"]));
                    continue;
                }
                if(msg["dialog"].is_number_unsigned() &&
                   msg["generation"].is_number_unsigned()) {
                    const Key target{ msg["dialog"].get<uint64_t>(),
                                      msg["generation"].get<uint64_t>() };
                    const auto it = pending.find(target);
                    if(it != pending.end() && (!modal || target == key) &&
                       it->second.size() < 32) {
                        it->second.push_back(std::move(msg));
                        continue;
                    }
                }
                Reply(msg, false);
            }
            // A ping may be waiting in the input pipe while we pause reads.
            if(GetDialogInputState() != DialogInputState::Ready)
                lastInput = Clock::now();
            else if(!pending.empty() && !launch::LocalDialogChannel() &&
                    Clock::now() - lastInput > 60s) {
                std::fprintf(stderr, "krkr2: dialog stdio: client timed out\n");
                launch::FinishDialogChannel();
            }
        }

        class ProtocolHost final : public MemoryDialogBackend {
            const Key key_;
            bool modeless_ = false, published_ = false;
            // The original preview stream uses resource 0. Owner-drawn
            // images are immutable, shared across rows and scoped to this
            // dialog generation. Numbers are never reused.
            using Image = std::shared_ptr<const DialogImage>;
            struct ImageLess {
                bool operator()(const Image &a, const Image &b) const {
                    if(a == b)
                        return false;
                    return std::tie(a->width, a->height, a->rgba) <
                        std::tie(b->width, b->height, b->rgba);
                }
            };
            struct Preview {
                Image image;
                size_t offset = 0;
            };
            using Resources = std::map<Image, std::uint64_t, ImageLess>;
            static constexpr size_t limit = 16 * 1024 * 1024;
            std::map<std::pair<std::uint64_t, int>, Preview> previews_;
            Resources resources_;
            std::uint64_t nextResource_ = 1;
            size_t previewBytes_ = 0, resourceBytes_ = 0;

            void WriteDrawing(Json &row, int id, const DialogDrawItem &draw,
                              Resources &current) {
                if(draw.commands.empty())
                    return;
                auto &ops = row["commands"] = Json::array();
                for(const auto &cmd : draw.commands) {
                    using Kind = DialogDrawCommand::Kind;
                    if(cmd.kind == Kind::Line) {
                        ops.push_back({ { "op", "line" },
                                        { "x1", cmd.x1 },
                                        { "y1", cmd.y1 },
                                        { "x2", cmd.x2 },
                                        { "y2", cmd.y2 },
                                        { "color", cmd.color },
                                        { "stroke", cmd.stroke } });
                        continue;
                    }
                    Json op = { { "x", cmd.x1 },
                                { "y", cmd.y1 },
                                { "width", cmd.x2 - cmd.x1 },
                                { "height", cmd.y2 - cmd.y1 } };
                    if(cmd.kind == Kind::Rect) {
                        op.update({ { "op", "rect" },
                                    { "color", cmd.color },
                                    { "fill", cmd.fill },
                                    { "stroke", cmd.stroke } });
                    } else {
                        if(!cmd.image)
                            continue;
                        auto it = current.find(cmd.image);
                        if(it == current.end()) {
                            const auto bytes = cmd.image->rgba.size();
                            if(bytes > limit - previewBytes_ - resourceBytes_) {
                                std::fprintf(stderr,
                                             "krkr2: dialog stdio: drawing "
                                             "exceeds image budget\n");
                                continue;
                            }
                            resourceBytes_ += bytes;
                            const auto previous = resources_.find(cmd.image);
                            if(previous != resources_.end())
                                it = current
                                         .emplace(previous->first,
                                                  previous->second)
                                         .first;
                            else {
                                const auto number = nextResource_++;
                                it = current.emplace(cmd.image, number).first;
                                previews_[{ number, id }] = { cmd.image, 0 };
                            }
                        }
                        op["op"] = "image";
                        op["resource"] = it->second;
                    }
                    ops.push_back(std::move(op));
                }
            }


            Json Event(const char *event) const {
                return { { "event", event },
                         { "dialog", key_.first },
                         { "generation", key_.second } };
            }

            bool Publish(const char *name) {
                RefreshOwnerDraw();
                if(!IsValid())
                    return false;
                Resources current;
                resourceBytes_ = 0;
                auto snapshot = Event(name);
                snapshot["title"] = templ_.title;
                snapshot["modeless"] = modeless_;
                snapshot["visible"] = shown_;
                snapshot["x"] = left_;
                snapshot["y"] = top_;
                snapshot["width"] = clientW_;
                snapshot["height"] = clientH_;
                snapshot["focus"] = focusId_;
                snapshot["activate"] = std::exchange(activeRequested_, false) ||
                    (!published_ && templ_.activate);
                snapshot["style"] = templ_.style;
                snapshot["exStyle"] = templ_.exStyle;
                snapshot["font"] = templ_.typeFace;
                snapshot["pointSize"] = templ_.pointSize;
                auto &items = snapshot["items"] = Json::array();
                for(int id : order_) {
                    const auto &m = items_.at(id);
                    const auto type = m.templ.type == ItemType::Static &&
                            (m.style & 0x1f) == win32::SS_BITMAP
                        ? ItemType::Bitmap
                        : m.templ.type;
                    items.push_back(
                        { { "id", id },
                          { "type", TypeName(type) },
                          { "class", m.templ.windowClass },
                          { "text", m.text },
                          { "style", m.style },
                          { "exStyle", m.exStyle },
                          { "enabled", m.enabled },
                          { "visible", bool(m.style & win32::WS_VISIBLE) },
                          { "check", m.check },
                          { "list", m.list },
                          { "sel", m.Multiple() ? m.caret : m.sel },
                          { "multiple", m.Multiple() },
                          { "extended",
                            m.Multiple() &&
                                bool(m.style & win32::LBS_EXTENDEDSEL) },
                          { "selected", m.selected },
                          { "caret", m.caret },
                          { "anchor", m.anchor },
                          { "editable", m.Editable() },
                          { "dropped", m.dropped },
                          { "itemHeight", m.itemHeight },
                          { "ownerDraw", m.OwnerType() != 0 },
                          { "min", m.rangeMin },
                          { "max", m.rangeMax },
                          { "pos", m.pos },
                          { "page", m.page },
                          { "progressState", m.progressState },
                          { "topIndex", m.topIndex },
                          { "columns", m.lvColumns },
                          { "widths", m.lvWidths },
                          { "rows", m.lvRows },
                          { "row", m.lvSel },
                          { "limit", m.editLimit },
                          { "editSelection", { m.editSelStart, m.editSelEnd } },
                          { "x", m.px },
                          { "y", m.py },
                          { "w", m.pw },
                          { "h", m.ph } });
                    if(m.OwnerType()) {
                        auto &rows = items.back()["draw"] = Json::array();
                        for(const auto &row : m.draw) {
                            rows.push_back({ { "text", row.text },
                                             { "foreground", row.foreground },
                                             { "background", row.background },
                                             { "height", row.height },
                                             { "state", row.state } });
                            WriteDrawing(rows.back(), id, row, current);
                        }
                    }
                }
                // Stop chunks for disappeared or replaced resources before
                // the new snapshot reaches the client.
                for(auto it = previews_.begin(); it != previews_.end();) {
                    if(it->first.first && !current.count(it->second.image))
                        it = previews_.erase(it);
                    else
                        ++it;
                }
                resources_ = std::move(current);
                dirty_ = false;
                return SendDialogEvent(std::move(snapshot));
            }

            // Preview chunks are separate frames. Always process control
            // input between chunks; closing cancels unsent image data.
            void SendPreview() {
                if(previews_.empty())
                    return;
                auto &[key, preview] = *previews_.begin();
                const auto &[resource, id] = key;
                const auto &image = *preview.image;
                const size_t count =
                    (std::min)(size_t(48 * 1024),
                               image.rgba.size() - preview.offset);
                auto message = Event("image");
                message["id"] = id;
                if(resource)
                    message["resource"] = resource;
                message["width"] = image.width;
                message["height"] = image.height;
                message["offset"] = preview.offset;
                message["data"] =
                    Base64(image.rgba.data() + preview.offset, count);
                SendDialogEvent(std::move(message));
                preview.offset += count;
                if(preview.offset == image.rgba.size()) {
                    if(!resource)
                        previewBytes_ -= image.rgba.size();
                    previews_.erase(previews_.begin());
                }
            }

            bool Apply(Json &msg) {
                const auto &command = msg.at("command");
                if(command == "cancel")
                    return DispatchInput(Action::Cancel);
                if(command == "resize") {
                    int w = 0, h = 0;
                    return Integer(msg["width"], w) &&
                        Integer(msg["height"], h) && DispatchResize(w, h);
                }
                int id = 0, value = 0;
                if(!Integer(msg["id"], id))
                    return false;
                if(command == "focus")
                    return FocusInput(id) != nullptr;
                if(command == "selectText") {
                    int start = 0, end = 0;
                    return Integer(msg["start"], start) &&
                        Integer(msg["end"], end) && SelectText(id, start, end);
                }
                if(command == "popup")
                    return Integer(msg["value"], value) && value >= 0 &&
                        value <= 2 &&
                        SetPopup(id, value == 1, true, value == 2);
                if(command == "click")
                    return DispatchInput(Action::Click, id);
                if(command == "edit" && msg["text"].is_string()) {
                    const auto &text =
                        msg["text"].get_ref<const std::string &>();
                    int caret = -1;
                    if(msg.contains("caret") &&
                       (!Integer(msg["caret"], caret) || caret < 0))
                        return false;
                    return text.find('\0') == std::string::npos &&
                        DispatchInput(Action::Edit, id, 0, text, caret);
                }
                if(!Integer(msg["value"], value))
                    return false;
                if(command == "check")
                    return DispatchInput(Action::Check, id, value);
                if(command == "select") {
                    const auto *item = Find(id);
                    if(!item || !item->Multiple()) {
                        if(msg.contains("selected") || msg.contains("anchor"))
                            return false;
                        if(msg.contains("keepOpen") &&
                           !msg["keepOpen"].is_boolean())
                            return false;
                        return DispatchInput(msg.value("keepOpen", false)
                                                 ? Action::Browse
                                                 : Action::Select,
                                             id, value);
                    }
                    if(msg.contains("keepOpen"))
                        return false;
                    const auto &rows = msg["selected"];
                    int anchor = value;
                    if(!rows.is_array() || rows.size() > item->list.size() ||
                       (msg.contains("anchor") &&
                        !Integer(msg["anchor"], anchor)))
                        return false;
                    std::vector<int> selected;
                    for(const auto &row : rows) {
                        int index;
                        if(!Integer(row, index))
                            return false;
                        selected.push_back(index);
                    }
                    return DispatchInput(Action::Select, id, value, {}, -1,
                                         &selected, anchor);
                }
                if(command == "scroll")
                    return DispatchInput(Action::Scroll, id, value);
                return false;
            }

        public:
            explicit ProtocolHost(DialogIdentity identity) :
                key_(identity.id, identity.generation) {}
            std::uintptr_t GetWindowHandle() const override {
                return static_cast<std::uintptr_t>(key_.first);
            }

            int Open(bool modeless) override {
                modeless_ = modeless;
                if(!IsValid() ||
                   GetDialogInputState() == DialogInputState::Closed) {
                    Close(win32::IDCANCEL);
                    return modeless ? 0 : result_;
                }
                InitializeControls();
                if(!IsValid())
                    return modeless ? 0 : result_;
                if(!Publish("create")) {
                    Close(win32::IDCANCEL);
                    return modeless ? 0 : result_;
                }
                published_ = true;
                pending.try_emplace(key_);
                lastInput = Clock::now();
                if(modeless)
                    return 0;
                bool entering = true;
                while(IsValid()) {
                    if(!sdl::PumpDialogWait(entering)) {
                        Close(win32::IDCANCEL);
                        break;
                    }
                    entering = false;
                    Pump();
                    if(IsValid()) {
                        if(!launch::FlushDialogOutput())
                            std::this_thread::sleep_for(1ms);
                        else if(previews_.empty())
                            std::this_thread::sleep_for(5ms);
                    }
                }
                return result_;
            }

            void Pump() override {
                if(!IsValid())
                    return;
                ReadCommands(key_, !modeless_);
                while(IsValid() && DialogChannelActive()) {
                    auto &queue = pending.at(key_);
                    if(queue.empty())
                        break;
                    auto msg = std::move(queue.front());
                    queue.pop_front();
                    const bool accepted = Apply(msg);
                    Reply(msg, accepted);
                }
                if(!IsValid())
                    return;
                if(GetDialogInputState() == DialogInputState::Closed) {
                    Close(win32::IDCANCEL);
                    return;
                }
                // While the reader is behind, keep accepting input and
                // coalesce dirty state. Never queue a second image chunk.
                if(launch::FlushDialogOutput()) {
                    if(dirty_ && !updateLocked_)
                        Publish("update");
                    if(IsValid() && launch::FlushDialogOutput())
                        SendPreview();
                }
                if(!DialogChannelActive())
                    Close(win32::IDCANCEL);
            }

            void Close(int id) override {
                if(!IsValid())
                    return;
                MemoryDialogBackend::Close(id);
                if(!published_)
                    return;
                published_ = false;
                auto queue = pending.extract(key_);
                if(!queue.empty())
                    for(const auto &msg : queue.mapped())
                        Reply(msg, false);
                auto closed = Event("close");
                closed["result"] = id;
                SendDialogEvent(std::move(closed));
            }

            void Destroy() override {
                Close(win32::IDCANCEL);
                previews_.clear();
                resources_.clear();
                previewBytes_ = resourceBytes_ = 0;
                MemoryDialogBackend::Destroy();
            }

            void SetItemBitmap(int id, const DialogImage &image) override {
                if(!Find(id))
                    return;
                auto &preview = previews_[{ 0, id }];
                if(preview.image)
                    previewBytes_ -= preview.image->rgba.size();
                if(image.width <= 0 || image.height <= 0 ||
                   image.rgba.size() > limit - previewBytes_ - resourceBytes_ ||
                   uint64_t(image.width) * image.height * 4 !=
                       image.rgba.size()) {
                    previews_.erase({ 0, id });
                    std::fprintf(
                        stderr,
                        "krkr2: dialog stdio: invalid or oversized preview\n");
                    return;
                }
                preview = { std::make_shared<DialogImage>(image), 0 };
                previewBytes_ += image.rgba.size();
            }
        };
    } // namespace

    void PumpDialogCommands() { ReadCommands({}, false); }

    std::shared_ptr<DialogBackend>
    CreateProtocolDialogHost(DialogIdentity identity) {
#if defined(TVP_PLATFORM_ANDROID)
        // An activity pause cancels the entire previous session. Wait until
        // its modal/modeless pumps have retired before opening another.
        if(pending.empty() &&
           settings::RequireSettings()->launch.dialog ==
               settings::DialogMode::Auto) {
            // A pause can arrive between the last close and UI delivery.
            // Consume that marker before submitting a fresh create frame.
            if(DialogChannelActive() && launch::LocalDialogChannel())
                PumpDialogCommands();
            if(!DialogChannelActive())
                launch::StartLocalDialogChannel(android::ActivityDialogs());
        }
#endif
        return std::make_shared<ProtocolHost>(identity);
    }
} // namespace krkr::dialog
