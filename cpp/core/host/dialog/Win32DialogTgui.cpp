#include "Win32DialogMemory.h"
#include "Win32DialogTgui.h"
#include "Win32DialogTguiWidgets.h"
#include "sdl3/DialogEvents.h"
#include "sdl3/SdlHost.h"
#include "SdlGpu.h"
#include "FontImpl.h"

#include <TGUI/TGUI.hpp>
#include <TGUI/Backend/SDL-GPU.hpp>
#include <SDL3_ttf/SDL_ttf.h>

#include <cmath>
#include <cstdio>
#include <optional>
#include <stdexcept>

namespace krkr::dialog {
    namespace {
        using DialogButton = TguiOwnerCaption<tgui::Button>;
        using DialogLabel = TguiOwnerCaption<tgui::Label>;

        void Check(bool success, const char *operation) {
            if(!success)
                throw std::runtime_error(std::string("TGUI: ") + operation +
                                         ": " + SDL_GetError());
        }

        // Only the swapchain belongs to the dialog. The SDL host owns the
        // device for the entire engine session, including nested callbacks.
        struct Surface {
            SDL_GPUDevice *device = nullptr;
            SDL_Window *window = nullptr;
            SDL_WindowID parent = 0;
            bool claimed = false;
            bool ttf = false;
            // SDL cursor visibility is global. Modeless windows can close
            // in a different order than they opened.
            inline static unsigned cursorUsers = 0;
            inline static bool restoreHiddenCursor = false;
            bool dark = SDL_GetSystemTheme() == SDL_SYSTEM_THEME_DARK;
            float scale = 1.f;
            float units = 1.f;
            bool modal = false;

            Surface() = default;
            Surface(const Surface &) = delete;
            Surface &operator=(const Surface &) = delete;

            void Create(const std::string &title, int width, int height,
                        int style, bool modeless) {
                modal = !modeless;
                auto *shared = sdl::gpu::AcquireSharedDevice();
                device = shared ? static_cast<SDL_GPUDevice *>(shared->Handle())
                                : nullptr;
                Check(device != nullptr, "engine GPU device");
                ttf = TTF_Init();
                Check(ttf, "TTF_Init");

                auto *owner = sdl::DialogParent();
                parent = owner ? SDL_GetWindowID(owner) : 0;
                window = SDL_CreateWindow(
                    title.c_str(), width, height,
                    SDL_WINDOW_HIDDEN | SDL_WINDOW_HIGH_PIXEL_DENSITY |
                        ((style & win32::WS_THICKFRAME) ? SDL_WINDOW_RESIZABLE
                                                        : 0));
                Check(window != nullptr, "SDL_CreateWindow");
                if(owner) {
                    Check(SDL_SetWindowParent(window, owner),
                          "SDL_SetWindowParent");
                    if(modal)
                        Check(SDL_SetWindowModal(window, true),
                              "SDL_SetWindowModal");
                }
                Place(width, height);
                claimed = SDL_ClaimWindowForGPUDevice(device, window);
                Check(claimed, "SDL_ClaimWindowForGPUDevice");
                if(cursorUsers++ == 0) {
                    restoreHiddenCursor = !SDL_CursorVisible();
                    if(restoreHiddenCursor)
                        SDL_ShowCursor();
                }
            }

            void Place(int width, int height) {
                auto *owner = parent ? SDL_GetWindowFromID(parent) : nullptr;
                auto *anchor = owner ? owner : window;
                const auto display = SDL_GetDisplayForWindow(anchor);
                // macOS already uses points. Windows uses physical pixels.
                scale = SDL_GetWindowDisplayScale(anchor);
                if(scale <= 0)
                    scale = 1.f;
                units =
                    scale / std::max(1.f, SDL_GetWindowPixelDensity(anchor));
                const int w = std::max(1, int(std::lround(width * units)));
                const int h = std::max(1, int(std::lround(height * units)));
                Check(SDL_SetWindowSize(window, w, h), "SDL_SetWindowSize");
                SDL_Rect bounds;
                if(!SDL_GetDisplayUsableBounds(display, &bounds))
                    return;
                SDL_Rect area = bounds;
                if(owner) {
                    SDL_GetWindowPosition(owner, &area.x, &area.y);
                    SDL_GetWindowSize(owner, &area.w, &area.h);
                }
                const auto center = [](int pos, int size, int extent, int lo,
                                       int length) {
                    return std::clamp(pos + (size - extent) / 2, lo,
                                      lo + std::max(0, length - extent));
                };
                SDL_SetWindowPosition(
                    window, center(area.x, area.w, w, bounds.x, bounds.w),
                    center(area.y, area.h, h, bounds.y, bounds.h));
            }

            void Draw(tgui::Gui &gui) const {
                auto *cmd = SDL_AcquireGPUCommandBuffer(device);
                Check(cmd != nullptr, "SDL_AcquireGPUCommandBuffer");
                SDL_GPUTexture *swapchain = nullptr;
                if(!SDL_WaitAndAcquireGPUSwapchainTexture(
                       cmd, window, &swapchain, nullptr, nullptr)) {
                    SDL_CancelGPUCommandBuffer(cmd);
                    Check(false, "SDL_WaitAndAcquireGPUSwapchainTexture");
                }
                // A command buffer with an acquired swapchain texture must
                // be submitted even when a widget throws during rendering.
                SDL_GPURenderPass *pass = nullptr;
                try {
                    if(swapchain) {
                        gui.prepareDraw(cmd);
                        SDL_GPUColorTargetInfo target{};
                        target.texture = swapchain;
                        target.clear_color = dark
                            ? SDL_FColor{ 0.12f, 0.13f, 0.15f, 1.f }
                            : SDL_FColor{ 0.96f, 0.97f, 0.98f, 1.f };
                        target.load_op = SDL_GPU_LOADOP_CLEAR;
                        target.store_op = SDL_GPU_STOREOP_STORE;
                        pass = SDL_BeginGPURenderPass(cmd, &target, 1, nullptr);
                        Check(pass != nullptr, "SDL_BeginGPURenderPass");
                        gui.draw(pass);
                        SDL_EndGPURenderPass(pass);
                    }
                } catch(...) {
                    if(pass)
                        SDL_EndGPURenderPass(pass);
                    SDL_SubmitGPUCommandBuffer(cmd);
                    throw;
                }
                Check(SDL_SubmitGPUCommandBuffer(cmd),
                      "SDL_SubmitGPUCommandBuffer");
            }

            void Detach() {
                if(window && SDL_GetWindowParent(window)) {
                    SDL_SetWindowModal(window, false);
                    SDL_SetWindowParent(window, nullptr);
                }
            }

            ~Surface() {
                if(window && !modal)
                    sdl::UnregisterModelessDialog(window);
                if(ttf)
                    TTF_Quit();
                if(claimed)
                    SDL_ReleaseWindowFromGPUDevice(device, window);
                auto *owner = window ? SDL_GetWindowParent(window) : nullptr;
                if(window) {
                    if(owner && modal)
                        SDL_SetWindowModal(window, false);
                    SDL_DestroyWindow(window);
                }
                if(claimed && --cursorUsers == 0 && restoreHiddenCursor)
                    SDL_HideCursor();
                if(modal && owner &&
                   !(SDL_GetWindowFlags(owner) & SDL_WINDOW_HIDDEN))
                    SDL_RaiseWindow(owner);
            }
        };

        void SetDialogFont(tgui::Gui &gui, int pointSize, float scale) {
            std::unique_ptr<tTJSBinaryStream> stream(
                TVPCreateFontStream(TVPGetDefaultFontName()));
            const auto size = stream ? stream->GetSize() : 0;
            if(size && size <= UINT32_MAX) {
                std::vector<std::uint8_t> bytes(static_cast<std::size_t>(size));
                stream->ReadBuffer(bytes.data(), static_cast<tjs_uint>(size));
                tgui::Font font(bytes.data(), bytes.size());
                // Rasterize CJK glyphs at physical resolution. The widget
                // positions and the mouse still use the template's units.
                font.getBackendFont()->setFontScale(scale);
                gui.setFont(font);
            }
            gui.setTextSize(std::clamp(pointSize, 10, 48) * 4 / 3);
        }


        struct Controls {
            std::optional<int> clicked;
            std::optional<int> edited;
            int defaultId = win32::IDOK;
            bool composing = false;
            bool dark;
            TguiWidgets extra;
            // Destroy our widget references first. Gui detaches the last
            // TGUI backend, which fonts and textures need during teardown.
            tgui::Gui gui;
            std::unordered_map<int, tgui::Widget::Ptr> widgets;

            explicit Controls(const Surface &surface) :
                dark(surface.dark), gui(surface.window, surface.device) {
                gui.setDrawingUpdatesTime(false);
            }

            tgui::Widget::Ptr MakeWidget(const MemoryItem &m, bool picture) {
                if(auto widget = extra.MakeExtra(m, dark))
                    return widget;
                const auto id = m.templ.id;
                const tgui::Color text = dark ? "#f2f4f8" : "#182335";
                const tgui::Color field = dark ? "#303640" : "#ffffff";
                const tgui::Color border = dark ? "#606976" : "#bdc6d3";
                const tgui::Color focus = dark ? "#79baff" : "#1469be";
                const tgui::Color disabled = dark ? "#373a40" : "#e2e6ec";
                if(m.templ.type == ItemType::Button) {
                    auto button = std::make_shared<DialogButton>();
                    const bool primary = (m.style & win32::BS_TYPEMASK) ==
                        win32::BS_DEFPUSHBUTTON;
                    if(primary)
                        defaultId = id;
                    auto *r = button->getRenderer();
                    r->setBorders(1);
                    r->setRoundedBorderRadius(5);
                    const auto caption = primary ? tgui::Color::White : text;
                    r->setTextColor(caption);
                    r->setTextColorHover(caption);
                    r->setTextColorDown(caption);
                    r->setBackgroundColor(primary ? tgui::Color("#1469be")
                                                  : field);
                    r->setBackgroundColorHover(
                        primary ? "#105ca6" : (dark ? "#434c58" : "#eef5ff"));
                    r->setBackgroundColorDown(
                        primary ? "#0e4b85" : (dark ? "#24282f" : "#dce9f7"));
                    r->setBackgroundColorDisabled(disabled);
                    r->setTextColorDisabled(dark ? "#949ca7" : "#767e88");
                    r->setBorderColor(primary ? tgui::Color("#1469be")
                                              : border);
                    r->setBorderColorHover(focus);
                    r->setBorderColorDown(focus);
                    r->setBorderColorDisabled(disabled);
                    r->setBorderColorFocused(primary ? text : focus);
                    button->onPress([this, id] { clicked = id; });
                    return button;
                }
                const auto alignment = (m.style & 3) == 1
                    ? tgui::HorizontalAlignment::Center
                    : (m.style & 3) == 2 ? tgui::HorizontalAlignment::Right
                                         : tgui::HorizontalAlignment::Left;
                if(m.templ.type == ItemType::Edit) {
                    auto edit = tgui::EditBox::create();
                    auto *r = edit->getRenderer();
                    r->setBorders(1);
                    r->setPadding({ 8, 2 });
                    r->setRoundedBorderRadius(4);
                    r->setTextColor(text);
                    r->setCaretColor(text);
                    r->setBackgroundColor(field);
                    r->setBackgroundColorHover(field);
                    r->setBackgroundColorDisabled(disabled);
                    r->setBorderColor(border);
                    r->setBorderColorHover(focus);
                    r->setBorderColorFocused(focus);
                    r->setSelectedTextColor(tgui::Color::White);
                    r->setSelectedTextBackgroundColor("#1469be");
                    edit->setAlignment(alignment);
                    edit->onTextChange([this, id] { edited = id; });
                    edit->onReturnKeyPress([this] { clicked = defaultId; });
                    return edit;
                }
                if(picture) {
                    auto image = tgui::Picture::create();
                    image->setIgnoreMouseEvents(true);
                    return image;
                }
                auto label = std::make_shared<DialogLabel>();
                label->setHorizontalAlignment(alignment);
                label->setVerticalAlignment(tgui::VerticalAlignment::Center);
                label->getRenderer()->setTextColor(text);
                if(m.style & win32::SS_NOTIFY)
                    label->onClick([this, id] { clicked = id; });
                else
                    label->setIgnoreMouseEvents(true);
                return label;
            }
        };

        struct View {
            Surface surface;
            std::unique_ptr<Controls> controls;
            bool redraw = true;
            int width = 0, height = 0;
        };

        class TguiDialog final : public MemoryDialogBackend,
                                 public sdl::ModelessDialog {
            std::shared_ptr<View> view_;
            std::vector<sdl::DialogEvent> events_;
            bool positionRequested_ = false, sizeRequested_ = false;
            bool activate_ = false;
            bool iconChanged_ = false;
            bool breathe_ = false;
            bool progressModal_ = false;
            Uint64 nextRefresh_ = 0;
            std::unordered_map<int, DialogImage> pendingImages_;
            std::unordered_set<int> pendingSelections_;

        public:
            void SetIcon(const DialogImage &image) override {
                MemoryDialogBackend::SetIcon(image);
                iconChanged_ = true;
            }
            bool
            AppendItems(const std::vector<DialogItemTemplate> &items) override {
                if(items.empty())
                    return IsValid();
                DialogTemplate page;
                page.items = items;
                return SupportsTgui(page, true) &&
                    MemoryDialogBackend::AppendItems(items);
            }
            std::uintptr_t GetWindowHandle() const override {
                return view_ && view_->surface.window
                    ? SDL_GetWindowID(view_->surface.window)
                    : 0;
            }
            void SetItemBitmap(int id, const DialogImage &image) override {
                const auto *item = Find(id);
                if(!item ||
                   (item->templ.type != ItemType::Static &&
                    item->templ.type != ItemType::Bitmap &&
                    item->OwnerType() != win32::ODT_BUTTON))
                    return;
                if(image.width <= 0 || image.height <= 0 ||
                   image.width > UINT32_MAX / 4u / image.height ||
                   image.rgba.size() !=
                       std::size_t(image.width) * image.height * 4)
                    throw std::invalid_argument("TGUI: invalid RGBA preview");
                pendingImages_[id] = image;
                dirty_ = true;
            }

            long SendItemMessage(int id, unsigned msg, std::uintptr_t wp,
                                 std::uintptr_t lp,
                                 const std::string *text) override {
                if(msg == win32::EM_SETSEL || msg == win32::EM_REPLACESEL ||
                   msg == win32::CB_SETEDITSEL)
                    pendingSelections_.insert(id);
                return MemoryDialogBackend::SendItemMessage(id, msg, wp, lp,
                                                            text);
            }

            int Open(bool modeless) override {
                if(!modeless && !sdl::PumpDialogWait(true)) {
                    Close(win32::IDCANCEL);
                    return result_;
                }
                InitializeControls();
                if(!IsValid())
                    return modeless ? 0 : result_;
                if((!shown_ && !modeless) || clientW_ <= 0 || clientH_ <= 0) {
                    DispatchInput(Action::Cancel);
                    return modeless ? 0 : result_;
                }

                // Pin the original view while a callback may finalize and
                // reopen the TJS object with a different backend.
                auto view = view_ = std::make_shared<View>();
                auto &surface = view->surface;
                surface.Create(templ_.title, clientW_, clientH_, templ_.style,
                               modeless);
                view->controls = std::make_unique<Controls>(surface);
                auto &ui = *view->controls;
                SetDialogFont(ui.gui, templ_.pointSize, surface.scale);
                if(modeless)
                    sdl::RegisterModelessDialog(surface.window, *this);
                SyncWindow(*view);
                if(!IsValid())
                    return modeless ? 0 : result_;
                if(shown_) {
                    if(!templ_.activate)
                        SDL_SetWindowFocusable(surface.window, false);
                    Check(SDL_ShowWindow(surface.window), "SDL_ShowWindow");
                    if(templ_.activate)
                        SDL_RaiseWindow(surface.window);
                    else
                        SDL_SetWindowFocusable(surface.window, true);
                }
                if(!ui.gui.getFocusedChild())
                    ui.gui.focusNextWidget();
                std::fprintf(stderr,
                             "[dialog] TGUI SDL_GPU driver=%s window=%u "
                             "parent=%u modeless=%d\n",
                             SDL_GetGPUDeviceDriver(surface.device),
                             SDL_GetWindowID(surface.window), surface.parent,
                             int(modeless));

                if(modeless) {
                    Draw(*view);
                    return 0;
                }
                while(IsValid()) {
                    if(!sdl::PumpModalDialog(surface.window,
                                             [&](const SDL_Event &event) {
                                                 Dispatch(*view, event);
                                             })) {
                        surface.Detach();
                        if(IsValid())
                            DispatchInput(Action::Cancel);
                        break;
                    }
                    if(IsValid()) {
                        Draw(*view);
                        SDL_Delay(12);
                    }
                }
                view_.reset();
                return result_;
            }

            void Destroy() override {
                events_.clear();
                // A reentrant finalize can leave Pump holding this view.
                // Unlink it now, before the callback can destroy its owner.
                if(view_ && !view_->surface.modal && view_->surface.window) {
                    sdl::UnregisterModelessDialog(view_->surface.window);
                    view_->surface.Detach();
                }
                view_.reset();
                MemoryDialogBackend::Destroy();
            }

            void OwnerClosing() override {
                // A parent can be invalidated from within this very Pump.
                // Detach before SDL recursively destroys the child window.
                Close(win32::IDCANCEL);
                Destroy();
            }

            void QueueEvent(const SDL_Event &event) override {
                if(!IsValid() ||
                   event.type == SDL_EVENT_TEXT_EDITING_CANDIDATES)
                    return;
                if((event.type >= SDL_EVENT_WINDOW_FIRST &&
                    event.type <= SDL_EVENT_WINDOW_LAST) ||
                   (event.type >= SDL_EVENT_KEY_DOWN &&
                    event.type <= SDL_EVENT_TEXT_INPUT) ||
                   (event.type >= SDL_EVENT_MOUSE_MOTION &&
                    event.type <= SDL_EVENT_MOUSE_WHEEL) ||
                   (event.type >= SDL_EVENT_FINGER_DOWN &&
                    event.type <= SDL_EVENT_FINGER_CANCELED)) {
                    if(event.type == SDL_EVENT_MOUSE_MOTION &&
                       !events_.empty() &&
                       events_.back().Get().type == SDL_EVENT_MOUSE_MOTION)
                        events_.pop_back();
                    events_.emplace_back(event);
                }
            }

            void Pump() override {
                const auto view = view_;
                if(!view || !IsValid())
                    return;
                if(dirty_ && !updateLocked_)
                    SyncWindow(*view);
                auto batch = std::move(events_);
                events_.clear();
                for(const auto &event : batch) {
                    if(!IsValid())
                        return;
                    Dispatch(*view, event.Get());
                }
                if(IsValid())
                    Draw(*view);
            }

            bool OpenProgress(const std::string &title, int id, bool disable,
                              bool breathe, bool activate) override {
                if(!MemoryDialogBackend::OpenProgress(title, id, disable,
                                                      breathe, activate))
                    return false;
                breathe_ = breathe;
                if(view_ && !view_->surface.modal && disable &&
                   SDL_GetWindowParent(view_->surface.window))
                    progressModal_ =
                        SDL_SetWindowModal(view_->surface.window, true);
                return true;
            }

            void CloseProgress() override {
                if(view_ && progressModal_)
                    SDL_SetWindowModal(view_->surface.window, false);
                progressModal_ = breathe_ = false;
                MemoryDialogBackend::CloseProgress();
            }

            void SetProgressValue(double value) override {
                MemoryDialogBackend::SetProgressValue(value);
                const auto now = SDL_GetTicks();
                if(inOwnerCallback_ || !progress_ || !view_ || !IsValid() ||
                   (now < nextRefresh_ && value < 100))
                    return;
                nextRefresh_ = now + 16;
                if(breathe_) {
                    // Service this window without advancing the game or
                    // consuming another window's events during a script.
                    SDL_PumpEvents();
                    std::exception_ptr error;
                    struct Context {
                        TguiDialog &host;
                        SDL_Window *window;
                        std::exception_ptr &error;
                    } ctx{ *this, view_->surface.window, error };
                    SDL_FilterEvents(
                        [](void *data, SDL_Event *event) {
                            auto &context = *static_cast<Context *>(data);
                            if(context.error ||
                               SDL_GetWindowFromEvent(event) != context.window)
                                return true;
                            try {
                                context.host.QueueEvent(*event);
                            } catch(...) {
                                context.error = std::current_exception();
                            }
                            return false;
                        },
                        &ctx);
                    if(error)
                        std::rethrow_exception(error);
                    Pump();
                } else if(!updateLocked_) {
                    auto view = view_;
                    SyncWindow(*view);
                    Draw(*view);
                }
            }

            void Show(int cmd) override {
                MemoryDialogBackend::Show(cmd);
                if(!view_)
                    return;
                auto *window = view_->surface.window;
                if(shown_) {
                    SDL_ShowWindow(window);
                    if(cmd != win32::SW_SHOWNOACTIVATE &&
                       cmd != win32::SW_SHOWNA)
                        SDL_RaiseWindow(window);
                } else {
                    events_.clear();
                    SDL_HideWindow(window);
                }
            }

            void SetActive() override { activate_ = dirty_ = true; }
            void SetWindowSize(int w, int h) override {
                if(w <= 0 || h <= 0)
                    return;
                MemoryDialogBackend::SetWindowSize(w, h);
                sizeRequested_ = true;
            }
            void SetWindowPos(int x, int y) override {
                MemoryDialogBackend::SetWindowPos(x, y);
                positionRequested_ = true;
            }

        private:
            void SyncWindow(View &view) {
                RefreshOwnerDraw();
                if(!IsValid())
                    return;
                auto &surface = view.surface;
                auto *window = surface.window;
                auto &ui = *view.controls;
                if(iconChanged_) {
                    iconChanged_ = false;
                    if(icon_.rgba.empty())
                        SDL_SetWindowIcon(window, nullptr);
                    else if(auto *pixels = SDL_CreateSurfaceFrom(
                                icon_.width, icon_.height,
                                SDL_PIXELFORMAT_RGBA32, icon_.rgba.data(),
                                icon_.width * 4)) {
                        SDL_SetWindowIcon(window, pixels);
                        SDL_DestroySurface(pixels);
                    }
                }
                if(positionRequested_) {
                    positionRequested_ = false;
                    SDL_SetWindowPosition(window, left_, top_);
                }
                if(sizeRequested_) {
                    sizeRequested_ = false;
                    SDL_SetWindowSize(
                        window,
                        std::max(1, int(std::lround(clientW_ * surface.units))),
                        std::max(1,
                                 int(std::lround(clientH_ * surface.units))));
                }
                if(activate_ && shown_) {
                    activate_ = false;
                    SDL_RaiseWindow(window);
                }
                if(view.width != clientW_ || view.height != clientH_) {
                    view.width = clientW_;
                    view.height = clientH_;
                    ui.gui.setAbsoluteView(
                        { 0, 0, float(clientW_), float(clientH_) });
                }
                Sync(ui);
                view.redraw = true;
            }

            void Draw(View &view) {
                if(!IsValid() || !shown_)
                    return;
                auto &ui = *view.controls;
                if(ui.gui.updateTime() || view.redraw) {
                    view.surface.Draw(ui.gui);
                    view.redraw = false;
                }
            }

            void Dispatch(View &view, const SDL_Event &event) {
                if(!IsValid())
                    return;
                if(event.type == SDL_EVENT_WINDOW_MOVED &&
                   !positionRequested_) {
                    left_ = event.window.data1;
                    top_ = event.window.data2;
                }
                if(event.type == SDL_EVENT_WINDOW_RESIZED && !sizeRequested_) {
                    const int w = int(
                        std::lround(event.window.data1 / view.surface.units));
                    const int h = int(
                        std::lround(event.window.data2 / view.surface.units));
                    if(w != clientW_ || h != clientH_)
                        DispatchResize(w, h);
                }
                if(IsValid())
                    Handle(*view.controls, event);
                if(IsValid() && view.surface.modal && !shown_) {
                    DispatchInput(Action::Cancel);
                    if(IsValid() && !shown_)
                        Close(win32::IDCANCEL);
                }
                if(IsValid() && dirty_ && !updateLocked_)
                    SyncWindow(view);
                view.redraw = true;
            }

            void Handle(Controls &ui, const SDL_Event &event) {
                if(event.type == SDL_EVENT_TEXT_EDITING)
                    ui.composing = event.edit.text && *event.edit.text;
                if(event.type == SDL_EVENT_TEXT_INPUT ||
                   event.type == SDL_EVENT_WINDOW_FOCUS_LOST)
                    ui.composing = false;
                if(event.type == SDL_EVENT_KEY_DOWN && ui.composing)
                    return;
                if(event.type == SDL_EVENT_WINDOW_CLOSE_REQUESTED ||
                   (event.type == SDL_EVENT_KEY_DOWN &&
                    event.key.key == SDLK_ESCAPE)) {
                    if(event.type == SDL_EVENT_KEY_DOWN &&
                       ui.extra.DismissPopup()) {
                        for(const auto &popup : ui.extra.TakePopupEvents())
                            SetPopup(popup.id, popup.open, true);
                        return;
                    }
                    DispatchInput(Action::Cancel);
                    return;
                }

                // TGUI may emit several text changes for one IME commit. Never
                // enter TJS while the widget is still processing that event.
                ui.edited.reset();
                ui.clicked.reset();
                ui.extra.BeginInput(event);
                ui.gui.handleEvent(event);
                const auto input = ui.extra.TakeInput();
                const auto selection = ui.extra.TakeEditSelection();
                const auto popups = ui.extra.TakePopupEvents();
                if(selection)
                    SelectText(selection->id, selection->start, selection->end);
                for(const auto &popup : popups)
                    if(!popup.accepted)
                        SetPopup(popup.id, popup.open, true);
                if(event.type == SDL_EVENT_MOUSE_BUTTON_DOWN ||
                   (event.type == SDL_EVENT_KEY_DOWN &&
                    event.key.key == SDLK_TAB)) {
                    const auto focused = ui.gui.getFocusedChild();
                    for(const auto &[id, widget] : ui.widgets) {
                        if(widget && widget == focused) {
                            FocusInput(id);
                            break;
                        }
                    }
                }
                if(!IsValid())
                    return;
                if(input) {
                    const auto *m = Find(input->id);
                    const auto *rows =
                        m && input->action == Action::Select && m->Multiple()
                        ? &input->selected
                        : nullptr;
                    if(input->acceptOnly) {
                        SetPopup(input->id, false, true, true);
                        return;
                    }
                    if(!DispatchInput(input->keepOpen ? Action::Browse
                                                      : input->action,
                                      input->id, input->value, input->text,
                                      input->caret, rows, input->anchor))
                        dirty_ = true;
                } else if(ui.edited) {
                    const int id = *ui.edited;
                    const auto edit = std::static_pointer_cast<tgui::EditBox>(
                        ui.widgets.at(id));
                    if(!DispatchInput(Action::Edit, id, 0,
                                      edit->getText().toStdString()))
                        dirty_ = true;
                }
                if(IsValid() && ui.clicked)
                    DispatchInput(Action::Click, *ui.clicked);
            }

            static tgui::Color DrawColor(int rgb, tgui::Color fallback) {
                if(rgb < 0)
                    return fallback;
                return tgui::Color(std::uint8_t(rgb >> 16),
                                   std::uint8_t(rgb >> 8), std::uint8_t(rgb));
            }

            void Sync(Controls &ui) {
                for(int id : order_) {
                    const auto &m = items_.at(id);
                    auto &widget = ui.widgets[id];
                    const auto image = pendingImages_.find(id);
                    const bool drawnLabel = m.OwnerType() == win32::ODT_STATIC;
                    const bool picture =
                        (!drawnLabel && image != pendingImages_.end()) ||
                        m.templ.type == ItemType::Bitmap ||
                        (m.templ.type == ItemType::Static &&
                         (m.style & win32::SS_TYPEMASK) == win32::SS_BITMAP);
                    if(image != pendingImages_.end() && widget && !drawnLabel &&
                       m.templ.type != ItemType::Button &&
                       !std::dynamic_pointer_cast<tgui::Picture>(widget)) {
                        ui.gui.remove(widget);
                        widget.reset();
                    }
                    if(!widget) {
                        widget = ui.MakeWidget(m, picture);
                        ui.gui.add(widget);
                    }
                    if(auto edit =
                           std::dynamic_pointer_cast<tgui::EditBox>(widget)) {
                        edit->setReadOnly((m.style & win32::ES_READONLY) != 0);
                        // Setting the mask, even to its current value, resets
                        // the caret and selection in TGUI.
                        const char32_t mask =
                            m.style & win32::ES_PASSWORD ? U'●' : 0;
                        if(edit->getPasswordCharacter() != mask)
                            edit->setPasswordCharacter(mask);
                        if(edit->getText().toStdString() != m.text)
                            edit->setText(m.text);
                        if(pendingSelections_.erase(id)) {
                            const auto offset = [&](int units) {
                                const auto &text = edit->getText();
                                std::size_t n = 0;
                                while(n < text.size() && units > 0)
                                    units -= text[n++] > 0xffff ? 2 : 1;
                                return n;
                            };
                            const auto start = offset(m.editSelStart);
                            edit->selectText(start,
                                             offset(m.editSelEnd) - start);
                        }
                    } else if(auto button =
                                  std::dynamic_pointer_cast<DialogButton>(
                                      widget)) {
                        if(m.draw.empty())
                            button->SetCaption(m.text, nullptr, {}, true);
                        else {
                            auto *r = button->getRenderer();
                            const auto &d = m.draw.front();
                            const auto fg = DrawColor(
                                d.foreground, ui.dark ? "#f2f4f8" : "#182335");
                            button->SetCaption(d.text, &d, fg, true);
                            r->setTextColor(fg);
                            r->setTextColorHover(fg);
                            r->setTextColorDown(fg);
                            r->setBackgroundColor(DrawColor(
                                d.background, ui.dark ? "#303640" : "#ffffff"));
                            r->setBackgroundColorHover(DrawColor(
                                d.background, ui.dark ? "#434c58" : "#eef5ff"));
                            r->setBackgroundColorDown(DrawColor(
                                d.background, ui.dark ? "#24282f" : "#dce9f7"));
                        }
                    } else if(auto label =
                                  std::dynamic_pointer_cast<DialogLabel>(
                                      widget)) {
                        if(m.draw.empty())
                            label->SetCaption(m.text, nullptr, {}, false);
                        else {
                            const auto &d = m.draw.front();
                            const auto fg = DrawColor(
                                d.foreground, ui.dark ? "#f2f4f8" : "#182335");
                            label->SetCaption(d.text, &d, fg,
                                              (m.style & 3) == 1);
                            label->getRenderer()->setTextColor(fg);
                            label->getRenderer()->setBackgroundColor(DrawColor(
                                d.background, tgui::Color::Transparent));
                        }
                    }
                    if(image != pendingImages_.end()) {
                        const auto &data = image->second;
                        tgui::Texture texture;
                        texture.loadFromPixelData(
                            { unsigned(data.width), unsigned(data.height) },
                            data.rgba.data());
                        if(auto button =
                               std::dynamic_pointer_cast<tgui::Button>(widget))
                            button->getRenderer()->setTexture(texture);
                        else if(auto label =
                                    std::dynamic_pointer_cast<DialogLabel>(
                                        widget))
                            label->getRenderer()->setTextureBackground(texture);
                        else if(auto pictureWidget =
                                    std::dynamic_pointer_cast<tgui::Picture>(
                                        widget))
                            pictureWidget->getRenderer()->setTexture(texture);
                        pendingImages_.erase(image);
                    }
                    widget->setPosition(float(m.px), float(m.py));
                    widget->setSize(float(std::max(0, m.pw)),
                                    float(std::max(0, m.ph)));
                    widget->setEnabled(m.enabled);
                    widget->setVisible((m.style & win32::WS_VISIBLE) != 0);
                    ui.extra.SyncExtra(m, widget);
                    if((m.Editable() ||
                        (m.templ.type == ItemType::Edit &&
                         (m.style & win32::ES_MULTILINE))) &&
                       pendingSelections_.erase(id))
                        ui.extra.SelectText(m, widget);
                }
                if(focusId_ && ui.widgets.count(focusId_))
                    ui.widgets.at(focusId_)->setFocused(true);
                ui.extra.FinishSync();
                focusId_ = 0;
                dirty_ = false;
            }
        };
    } // namespace

    std::shared_ptr<DialogBackend> CreateTguiDialogHost() {
        return std::make_shared<TguiDialog>();
    }
} // namespace krkr::dialog
