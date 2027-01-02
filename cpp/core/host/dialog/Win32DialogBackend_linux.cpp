#include "Win32DialogMemory.h"

#include <gtk/gtk.h>

#include <algorithm>
#include <cmath>
#include <deque>
#include <exception>
#include <limits>
#include <utility>

namespace krkr::dialog {
    namespace {
        // GTK uses '_' for keyboard mnemonics. A literal '&' is written '&&'
        // in Win32 labels. Never translate the contents of an edit field.
        std::string Mnemonic(const std::string &label) {
            std::string result;
            for(std::size_t i = 0; i < label.size(); ++i) {
                if(label[i] == '&' && i + 1 < label.size()) {
                    if(label[i + 1] != '&') {
                        result += '_';
                        continue;
                    }
                    ++i;
                } else if(label[i] == '_') {
                    result += '_';
                }
                result += label[i];
            }
            return result;
        }

        // EM_SETSEL indexes UTF-16 code units, GTK indexes characters.
        int CharacterOffset(const std::string &text, int units) {
            if(units < 0)
                return -1;
            int count = 0;
            for(auto *p = text.c_str(); *p && units > 0;
                p = g_utf8_next_char(p)) {
                units -= g_utf8_get_char(p) > 0xffff ? 2 : 1;
                ++count;
            }
            return count;
        }

        GdkPixbuf *MakePixbuf(const DialogImage &image) {
            if(image.width <= 0 || image.height <= 0 ||
               image.width > std::numeric_limits<int>::max() / 4 ||
               image.rgba.size() / (image.width * 4) <
                   static_cast<std::size_t>(image.height))
                return nullptr;
            // Both the plugin and GdkPixbuf use straight RGBA. GBytes owns a
            // copy since the DialogImage only lives for setItemBitmap().
            auto *bytes = g_bytes_new(image.rgba.data(), image.rgba.size());
            auto *pixbuf = gdk_pixbuf_new_from_bytes(
                bytes, GDK_COLORSPACE_RGB, TRUE, 8, image.width, image.height,
                image.width * 4);
            g_bytes_unref(bytes);
            return pixbuf;
        }

        gboolean DrawPreview(GtkWidget *widget, cairo_t *cr, gpointer) {
            auto *image = static_cast<GdkPixbuf *>(
                g_object_get_data(G_OBJECT(widget), "dialog-image"));
            if(!image)
                return FALSE;
            const double w = gtk_widget_get_allocated_width(widget);
            const double h = gtk_widget_get_allocated_height(widget);
            const int iw = gdk_pixbuf_get_width(image);
            const int ih = gdk_pixbuf_get_height(image);
            const double scale = std::min(w / iw, h / ih);
            if(scale <= 0)
                return FALSE;
            cairo_save(cr);
            cairo_translate(cr, (w - iw * scale) / 2, (h - ih * scale) / 2);
            cairo_scale(cr, scale, scale);
            gdk_cairo_set_source_pixbuf(cr, image, 0, 0);
            cairo_pattern_set_extend(cairo_get_source(cr), CAIRO_EXTEND_PAD);
            cairo_rectangle(cr, 0, 0, iw, ih);
            cairo_fill(cr);
            cairo_restore(cr);
            return TRUE;
        }

        GtkWidget *Preview() {
            auto *widget = gtk_drawing_area_new();
            g_signal_connect(widget, "draw", G_CALLBACK(DrawPreview), nullptr);
            return widget;
        }

        GtkWidget *Scrolled(GtkWidget *view) {
            auto *scroll = gtk_scrolled_window_new(nullptr, nullptr);
            gtk_container_add(GTK_CONTAINER(scroll), view);
            return scroll;
        }

        class GtkDialogBackend final : public MemoryDialogBackend {
            struct Control {
                GtkDialogBackend *owner;
                int id;
                GtkWidget *view = nullptr;
                GtkWidget *container = nullptr;
            };

            struct Event {
                int message;
                int id;
                int code;
            };

            GtkWidget *window_ = nullptr;
            GtkWidget *fixed_ = nullptr;
            std::vector<Control> controls_;
            std::deque<Event> events_;
            std::exception_ptr error_;
            bool updating_ = false;

            struct Updating {
                bool &flag;
                bool previous;
                explicit Updating(bool &value) :
                    flag(value), previous(std::exchange(value, true)) {}
                ~Updating() { flag = previous; }
            };

            Control *Lookup(int id) {
                for(auto &control : controls_)
                    if(control.id == id)
                        return &control;
                return nullptr;
            }
            GtkWidget *View(int id) const {
                for(const auto &control : controls_)
                    if(control.id == id)
                        return control.view;
                return nullptr;
            }

            // Gtk may emit signals even when another native dialog owns the
            // event loop. Dispatch TJS only from Open/Pump, outside GTK's C
            // callbacks, where a handler can close or destroy the dialog.
            void Queue(int message, int id, int code = 0) noexcept {
                if(updating_ || !IsValid() || error_)
                    return;
                try {
                    events_.push_back({ message, id, code });
                } catch(...) {
                    error_ = std::current_exception();
                }
            }

            void Dispatch() {
                if(error_)
                    std::rethrow_exception(error_);
                while(IsValid() && !events_.empty()) {
                    const auto event = events_.front();
                    events_.pop_front();
                    const long packed = (event.id & 0xffff) |
                        (static_cast<long>(event.code & 0xffff) << 16);
                    switch(event.message) {
                        case win32::WM_CLOSE:
                            if(callback_)
                                callback_->OnCommand(win32::WM_COMMAND,
                                                     win32::IDCANCEL, 0);
                            if(IsValid())
                                Close(win32::IDCANCEL);
                            break;
                        case win32::WM_COMMAND:
                            if(callback_ &&
                               callback_->OnCommand(win32::WM_COMMAND, packed,
                                                    0))
                                break;
                            if(IsValid() && event.code == win32::BN_CLICKED &&
                               (event.id == win32::IDOK ||
                                event.id == win32::IDCANCEL))
                                Close(event.id);
                            break;
                        case win32::WM_SIZE:
                            if(callback_)
                                callback_->OnSize(win32::WM_SIZE, 0, packed);
                            break;
                        case win32::WM_HSCROLL:
                            if(callback_)
                                callback_->OnHScroll(event.message, packed, 0);
                            break;
                        case win32::WM_VSCROLL:
                            if(callback_)
                                callback_->OnVScroll(event.message, packed, 0);
                            break;
                    }
                }
            }

            static gboolean Delete(GtkWidget *, GdkEvent *, gpointer data) {
                static_cast<GtkDialogBackend *>(data)->Queue(win32::WM_CLOSE,
                                                             0);
                return TRUE;
            }
            static gboolean Key(GtkWidget *, GdkEventKey *event,
                                gpointer data) {
                if(event->keyval != GDK_KEY_Escape)
                    return FALSE;
                static_cast<GtkDialogBackend *>(data)->Queue(win32::WM_CLOSE,
                                                             0);
                return TRUE;
            }
            static gboolean Configure(GtkWidget *, GdkEventConfigure *event,
                                      gpointer data) {
                auto *self = static_cast<GtkDialogBackend *>(data);
                self->left_ = event->x;
                self->top_ = event->y;
                if(event->width != self->clientW_ ||
                   event->height != self->clientH_) {
                    self->clientW_ = event->width;
                    self->clientH_ = event->height;
                    self->Queue(win32::WM_SIZE, event->width, event->height);
                }
                return FALSE;
            }
            static void Click(GtkButton *button, gpointer data) {
                auto &control = *static_cast<Control *>(data);
                // Selecting a radio also generates a click on the old one.
                if(GTK_IS_RADIO_BUTTON(button) &&
                   !gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(button)))
                    return;
                control.owner->Queue(win32::WM_COMMAND, control.id,
                                     win32::BN_CLICKED);
            }
            static void EditChanged(GObject *, gpointer data) {
                auto &control = *static_cast<Control *>(data);
                control.owner->Queue(win32::WM_COMMAND, control.id,
                                     win32::EN_CHANGE);
            }
            static void ComboChanged(GtkComboBox *combo, gpointer data) {
                auto &control = *static_cast<Control *>(data);
                const int code = gtk_combo_box_get_active(combo) < 0
                    ? win32::CBN_EDITCHANGE
                    : win32::CBN_SELCHANGE;
                control.owner->Queue(win32::WM_COMMAND, control.id, code);
            }
            static void ListChanged(GtkListBox *, gpointer data) {
                auto &control = *static_cast<Control *>(data);
                control.owner->Queue(win32::WM_COMMAND, control.id,
                                     win32::LBN_SELCHANGE);
            }
            static void ListActivated(GtkListBox *, GtkListBoxRow *,
                                      gpointer data) {
                auto &control = *static_cast<Control *>(data);
                control.owner->Queue(win32::WM_COMMAND, control.id,
                                     win32::LBN_DBLCLK);
            }
            static void ScrolledValue(GtkRange *range, gpointer data) {
                auto &control = *static_cast<Control *>(data);
                const bool vertical =
                    gtk_orientable_get_orientation(GTK_ORIENTABLE(range)) ==
                    GTK_ORIENTATION_VERTICAL;
                const int pos = std::lround(gtk_range_get_value(range));
                control.owner->Queue(vertical ? win32::WM_VSCROLL
                                              : win32::WM_HSCROLL,
                                     win32::TB_THUMBTRACK, pos);
            }

            void MakeControl(const DialogItemTemplate &item, Control &control,
                             GtkRadioButton *radioGroup) {
                auto *&view = control.view;
                const int style = item.style;
                const char *text = item.text.c_str();
                const auto label = Mnemonic(item.text);
                switch(item.type) {
                    case ItemType::Button:
                        view = gtk_button_new_with_mnemonic(label.c_str());
                        break;
                    case ItemType::CheckBox:
                        view =
                            gtk_check_button_new_with_mnemonic(label.c_str());
                        break;
                    case ItemType::Radio:
                        view = gtk_radio_button_new_with_mnemonic_from_widget(
                            radioGroup, label.c_str());
                        break;
                    case ItemType::GroupBox:
                        view = gtk_frame_new(text);
                        break;
                    case ItemType::Edit:
                        if(style & win32::ES_MULTILINE) {
                            view = gtk_text_view_new();
                            auto *tv = GTK_TEXT_VIEW(view);
                            gtk_text_view_set_wrap_mode(tv, GTK_WRAP_WORD_CHAR);
                            gtk_text_view_set_editable(
                                tv, !(style & win32::ES_READONLY));
                            auto *buffer = gtk_text_view_get_buffer(tv);
                            gtk_text_buffer_set_text(buffer, text, -1);
                            g_signal_connect(buffer, "changed",
                                             G_CALLBACK(EditChanged), &control);
                            control.container = Scrolled(view);
                        } else {
                            view = gtk_entry_new();
                            auto *entry = GTK_ENTRY(view);
                            gtk_entry_set_width_chars(entry, 1);
                            gtk_entry_set_text(entry, text);
                            gtk_entry_set_activates_default(entry, TRUE);
                            gtk_entry_set_visibility(
                                entry, !(style & win32::ES_PASSWORD));
                            gtk_editable_set_editable(
                                GTK_EDITABLE(view),
                                !(style & win32::ES_READONLY));
                            gtk_entry_set_alignment(
                                entry,
                                (style & win32::ES_RIGHT)        ? 1.0f
                                    : (style & win32::ES_CENTER) ? 0.5f
                                                                 : 0.0f);
                            g_signal_connect(view, "changed",
                                             G_CALLBACK(EditChanged), &control);
                        }
                        break;
                    case ItemType::Bitmap:
                        view = Preview();
                        break;
                    case ItemType::Static: {
                        const int type = style & win32::SS_TYPEMASK;
                        if(type == win32::SS_BITMAP || type == win32::SS_ICON) {
                            view = Preview();
                            break;
                        }
                        view = (style & win32::SS_NOPREFIX)
                            ? gtk_label_new(text)
                            : gtk_label_new_with_mnemonic(label.c_str());
                        gtk_label_set_xalign(GTK_LABEL(view),
                                             type == win32::SS_CENTER ? 0.5f
                                                 : type == win32::SS_RIGHT
                                                 ? 1.0f
                                                 : 0.0f);
                        gtk_label_set_line_wrap(GTK_LABEL(view), TRUE);
                        gtk_label_set_line_wrap_mode(GTK_LABEL(view),
                                                     PANGO_WRAP_WORD_CHAR);
                        gtk_label_set_max_width_chars(GTK_LABEL(view), 1);
                        break;
                    }
                    case ItemType::ComboBox:
                        if((style & 3) == win32::CBS_DROPDOWNLIST) {
                            view = gtk_combo_box_text_new();
                        } else {
                            view = gtk_combo_box_text_new_with_entry();
                            auto *entry =
                                GTK_ENTRY(gtk_bin_get_child(GTK_BIN(view)));
                            gtk_entry_set_width_chars(entry, 1);
                            gtk_entry_set_text(entry, text);
                        }
                        g_signal_connect(view, "changed",
                                         G_CALLBACK(ComboChanged), &control);
                        break;
                    case ItemType::ListBox: {
                        view = gtk_list_box_new();
                        auto *list = GTK_LIST_BOX(view);
                        if(style &
                           (win32::LBS_MULTIPLESEL | win32::LBS_EXTENDEDSEL))
                            gtk_list_box_set_selection_mode(
                                list, GTK_SELECTION_MULTIPLE);
                        gtk_list_box_set_activate_on_single_click(list, FALSE);
                        g_signal_connect(view, "selected-rows-changed",
                                         G_CALLBACK(ListChanged), &control);
                        g_signal_connect(view, "row-activated",
                                         G_CALLBACK(ListActivated), &control);
                        control.container = Scrolled(view);
                        break;
                    }
                    case ItemType::TrackBar:
                    case ItemType::ScrollBar: {
                        const bool slider = item.type == ItemType::TrackBar;
                        const bool vertical = slider
                            ? (style & win32::TBS_VERT) != 0
                            : item.cy > item.cx;
                        const auto orientation = vertical
                            ? GTK_ORIENTATION_VERTICAL
                            : GTK_ORIENTATION_HORIZONTAL;
                        if(slider) {
                            view = gtk_scale_new_with_range(orientation, 0, 100,
                                                            1);
                            gtk_scale_set_draw_value(GTK_SCALE(view), FALSE);
                        } else {
                            view = gtk_scrollbar_new(
                                orientation,
                                gtk_adjustment_new(0, 0, 110, 1, 10, 10));
                        }
                        g_signal_connect(view, "value-changed",
                                         G_CALLBACK(ScrolledValue), &control);
                        break;
                    }
                    default:
                        view = gtk_label_new(text);
                        break;
                }
                if(GTK_IS_BUTTON(view))
                    g_signal_connect(view, "clicked", G_CALLBACK(Click),
                                     &control);
                if(!control.container)
                    control.container = view;
            }

        public:
            ~GtkDialogBackend() override { Destroy(); }

            bool Create(const DialogTemplate &templ,
                        DialogCallback *callback) override {
                Destroy();
                if(!gtk_init_check(nullptr, nullptr))
                    return false;
                MemoryDialogBackend::Create(templ, callback);
                window_ = gtk_window_new(GTK_WINDOW_TOPLEVEL);
                auto *window = GTK_WINDOW(window_);
                gtk_window_set_title(window, templ.title.c_str());
                gtk_window_set_resizable(
                    window, (templ.style & win32::WS_THICKFRAME) != 0);
                if(templ.style & win32::DS_CENTER)
                    gtk_window_set_position(window, GTK_WIN_POS_CENTER);
                else if(templ.x || templ.y)
                    SetWindowPos(templ.x, templ.y);
                fixed_ = gtk_fixed_new();
                gtk_container_add(GTK_CONTAINER(window_), fixed_);
                SetWindowSize(clientW_, clientH_);
                g_signal_connect(window_, "delete-event", G_CALLBACK(Delete),
                                 this);
                g_signal_connect(window_, "key-press-event", G_CALLBACK(Key),
                                 this);
                g_signal_connect(window_, "configure-event",
                                 G_CALLBACK(Configure), this);

                // Native GTK padding often exceeds a whole 12-DLU edit.
                // Apply compact metrics to these controls only.
                const std::string css =
                    "* { min-height: 0; min-width: 0; font-size: " +
                    std::to_string(std::clamp(templ.pointSize, 6, 72)) +
                    "pt; } button, entry { padding: 1px 4px; }";
                auto *provider = gtk_css_provider_new();
                gtk_css_provider_load_from_data(provider, css.c_str(), -1,
                                                nullptr);
                GtkRadioButton *group = nullptr;
                GtkWidget *defaultButton = nullptr;
                controls_.reserve(templ.items.size()); // stable signal data
                for(const auto &item : templ.items) {
                    controls_.push_back({ this, item.id });
                    auto &control = controls_.back();
                    MakeControl(item, control,
                                (item.style & win32::WS_GROUP) ? nullptr
                                                               : group);
                    auto *view = control.view;
                    group = GTK_IS_RADIO_BUTTON(view) ? GTK_RADIO_BUTTON(view)
                                                      : nullptr;
                    gtk_style_context_add_provider(
                        gtk_widget_get_style_context(view),
                        GTK_STYLE_PROVIDER(provider),
                        GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
                    gtk_fixed_put(GTK_FIXED(fixed_), control.container,
                                  DluToPxX(item.x), DluToPxY(item.y));
                    gtk_widget_set_size_request(control.container,
                                                std::max(1, DluToPxX(item.cx)),
                                                std::max(1, DluToPxY(item.cy)));
                    gtk_widget_set_sensitive(
                        control.container, !(item.style & win32::WS_DISABLED));
                    if(item.type == ItemType::Button &&
                       ((item.style & win32::BS_TYPEMASK) ==
                            win32::BS_DEFPUSHBUTTON ||
                        (!defaultButton && item.id == win32::IDOK)))
                        defaultButton = view;
                }
                g_object_unref(provider);
                if(defaultButton) {
                    gtk_widget_set_can_default(defaultButton, TRUE);
                    gtk_window_set_default(window, defaultButton);
                }
                gtk_widget_show_all(fixed_);
                for(std::size_t i = 0; i < controls_.size(); ++i) {
                    const int style = templ.items[i].style;
                    if((style & win32::WS_CHILD) &&
                       !(style & win32::WS_VISIBLE))
                        gtk_widget_hide(controls_[i].container);
                }
                return true;
            }

            int Open(bool modeless) override {
                if(!IsValid())
                    return 0;
                gtk_window_set_modal(GTK_WINDOW(window_), !modeless);
                if(callback_)
                    callback_->OnInit(win32::WM_INITDIALOG, 0, 0);
                if(IsValid())
                    SetActive();
                if(modeless)
                    return 0;
                while(IsValid()) {
                    if(events_.empty() && !error_)
                        gtk_main_iteration_do(TRUE);
                    Dispatch();
                }
                return result_;
            }
            void Pump() override {
                Dispatch();
                for(int i = 0; i < 64 && IsValid() && gtk_events_pending();
                    ++i) {
                    gtk_main_iteration_do(FALSE);
                    Dispatch();
                }
            }
            void Close(int id) override {
                MemoryDialogBackend::Close(id);
                if(window_)
                    gtk_widget_hide(window_);
            }
            void Destroy() override {
                callback_ = nullptr;
                MemoryDialogBackend::Destroy();
                if(window_)
                    gtk_widget_destroy(window_);
                window_ = fixed_ = nullptr;
                controls_.clear();
                events_.clear();
                error_ = nullptr;
            }
            void Show(int cmd) override {
                if(IsValid())
                    gtk_widget_set_visible(window_, cmd != win32::SW_HIDE);
            }
            void SetActive() override {
                if(IsValid())
                    gtk_window_present(GTK_WINDOW(window_));
            }
            void SetWindowPos(int x, int y) override {
                MemoryDialogBackend::SetWindowPos(x, y);
                gtk_window_move(GTK_WINDOW(window_), x, y);
            }
            void SetWindowSize(int w, int h) override {
                const int oldWidth = clientW_, oldHeight = clientH_;
                MemoryDialogBackend::SetWindowSize(std::max(1, w),
                                                   std::max(1, h));
                gtk_widget_set_size_request(fixed_, clientW_, clientH_);
                gtk_window_resize(GTK_WINDOW(window_), clientW_, clientH_);
                if(gtk_widget_get_realized(window_) &&
                   (clientW_ != oldWidth || clientH_ != oldHeight))
                    Queue(win32::WM_SIZE, clientW_, clientH_);
            }
            void SetIcon(const DialogImage &image) override {
                if(auto *pixbuf = MakePixbuf(image)) {
                    gtk_window_set_icon(GTK_WINDOW(window_), pixbuf);
                    g_object_unref(pixbuf);
                }
            }
            void InvalidateAll(bool) override {
                gtk_widget_queue_draw(window_);
            }
            void InvalidateRect(const DialogRect &rect, bool) override {
                gtk_widget_queue_draw_area(fixed_, rect.left, rect.top,
                                           rect.right - rect.left,
                                           rect.bottom - rect.top);
            }

            std::string GetItemText(int id) const override {
                auto *view = View(id);
                if(!view)
                    return {};
                if(GTK_IS_ENTRY(view))
                    return gtk_entry_get_text(GTK_ENTRY(view));
                if(GTK_IS_TEXT_VIEW(view)) {
                    auto *buffer =
                        gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
                    GtkTextIter begin, end;
                    gtk_text_buffer_get_bounds(buffer, &begin, &end);
                    std::unique_ptr<gchar, decltype(&g_free)> content(
                        gtk_text_buffer_get_text(buffer, &begin, &end, TRUE),
                        g_free);
                    return content.get();
                }
                if(GTK_IS_COMBO_BOX_TEXT(view)) {
                    std::unique_ptr<gchar, decltype(&g_free)> text(
                        gtk_combo_box_text_get_active_text(
                            GTK_COMBO_BOX_TEXT(view)),
                        g_free);
                    if(text)
                        return text.get();
                }
                return MemoryDialogBackend::GetItemText(id);
            }
            void SetItemText(int id, const std::string &text) override {
                auto *view = View(id);
                if(!view)
                    return;
                Updating update(updating_);
                MemoryDialogBackend::SetItemText(id, text);
                if(GTK_IS_ENTRY(view))
                    gtk_entry_set_text(GTK_ENTRY(view), text.c_str());
                else if(GTK_IS_TEXT_VIEW(view))
                    gtk_text_buffer_set_text(
                        gtk_text_view_get_buffer(GTK_TEXT_VIEW(view)),
                        text.c_str(), -1);
                else if(GTK_IS_BUTTON(view))
                    gtk_button_set_label(GTK_BUTTON(view),
                                         Mnemonic(text).c_str());
                else if(GTK_IS_LABEL(view))
                    gtk_label_set_text(GTK_LABEL(view), text.c_str());
                else if(GTK_IS_FRAME(view))
                    gtk_frame_set_label(GTK_FRAME(view), text.c_str());
                else if(GTK_IS_COMBO_BOX(view) &&
                        gtk_combo_box_get_has_entry(GTK_COMBO_BOX(view)))
                    gtk_entry_set_text(
                        GTK_ENTRY(gtk_bin_get_child(GTK_BIN(view))),
                        text.c_str());
            }
            int GetItemInt(int id) const override {
                const auto value =
                    g_ascii_strtoll(GetItemText(id).c_str(), nullptr, 10);
                if(value < std::numeric_limits<int>::min() ||
                   value > std::numeric_limits<int>::max())
                    return 0;
                return static_cast<int>(value);
            }
            void SetItemInt(int id, int value) override {
                SetItemText(id, std::to_string(value));
            }
            void SetItemEnabled(int id, bool enabled) override {
                if(auto *control = Lookup(id)) {
                    gtk_widget_set_sensitive(control->container, enabled);
                    MemoryDialogBackend::SetItemEnabled(id, enabled);
                }
            }
            void SetItemLong(int id, int index, long value) override {
                auto *control = Lookup(id);
                if(!control)
                    return;
                const long previous = GetItemLong(id, index);
                MemoryDialogBackend::SetItemLong(id, index, value);
                if(index != win32::GWL_STYLE)
                    return;
                SetItemEnabled(id, !(value & win32::WS_DISABLED));
                if((previous ^ value) & win32::WS_VISIBLE)
                    gtk_widget_set_visible(control->container,
                                           (value & win32::WS_VISIBLE) != 0);
                if(GTK_IS_ENTRY(control->view))
                    gtk_editable_set_editable(GTK_EDITABLE(control->view),
                                              !(value & win32::ES_READONLY));
                if(GTK_IS_TEXT_VIEW(control->view))
                    gtk_text_view_set_editable(GTK_TEXT_VIEW(control->view),
                                               !(value & win32::ES_READONLY));
            }
            void SetItemFocus(int id) override {
                if(auto *view = View(id))
                    gtk_widget_grab_focus(view);
            }
            void SetItemPos(int id, int x, int y) override {
                if(auto *control = Lookup(id)) {
                    MemoryDialogBackend::SetItemPos(id, x, y);
                    gtk_fixed_move(GTK_FIXED(fixed_), control->container, x, y);
                }
            }
            void SetItemSize(int id, int w, int h) override {
                if(auto *control = Lookup(id)) {
                    MemoryDialogBackend::SetItemSize(id, w, h);
                    gtk_widget_set_size_request(control->container,
                                                std::max(1, w), std::max(1, h));
                }
            }
            void SetItemBitmap(int id, const DialogImage &image) override {
                auto *control = Lookup(id);
                if(!control)
                    return;
                auto *pixbuf = MakePixbuf(image);
                if(!pixbuf)
                    return;
                auto *view = control->view;
                if(GTK_IS_LABEL(view)) {
                    // Some templates only set SS_BITMAP after onInit.
                    auto *item = Find(id);
                    const bool visible = gtk_widget_get_visible(view);
                    gtk_widget_destroy(view);
                    control->container = control->view = view = Preview();
                    gtk_fixed_put(GTK_FIXED(fixed_), view, item->px, item->py);
                    SetItemSize(id, item->pw, item->ph);
                    gtk_widget_set_sensitive(view, item->enabled);
                    gtk_widget_set_visible(view, visible);
                }
                if(GTK_IS_DRAWING_AREA(view)) {
                    g_object_set_data_full(G_OBJECT(view), "dialog-image",
                                           pixbuf, g_object_unref);
                    gtk_widget_queue_draw(view);
                    return;
                }
                if(GTK_IS_BUTTON(view)) {
                    gtk_button_set_image(GTK_BUTTON(view),
                                         gtk_image_new_from_pixbuf(pixbuf));
                    gtk_button_set_always_show_image(GTK_BUTTON(view), TRUE);
                }
                g_object_unref(pixbuf);
            }

            long SendItemMessage(int id, unsigned msg, std::uintptr_t wp,
                                 std::uintptr_t lp,
                                 const std::string *text = nullptr) override {
                auto *view = View(id);
                auto *item = Find(id);
                if(!view || !item)
                    return 0;
                if(msg == win32::BM_CLICK && GTK_IS_BUTTON(view)) {
                    if(gtk_widget_is_sensitive(view)) {
                        gtk_button_clicked(GTK_BUTTON(view));
                        Dispatch();
                    }
                    return 0;
                }
                if(msg == win32::WM_SETTEXT && text) {
                    SetItemText(id, *text);
                    return 1;
                }
                Updating update(updating_);
                if(GTK_IS_TOGGLE_BUTTON(view)) {
                    auto *button = GTK_TOGGLE_BUTTON(view);
                    if(msg == win32::BM_GETCHECK || msg == win32::BM_GETSTATE)
                        return gtk_toggle_button_get_inconsistent(button)
                            ? win32::BST_INDETERMINATE
                            : gtk_toggle_button_get_active(button);
                    if(msg == win32::BM_SETCHECK) {
                        gtk_toggle_button_set_inconsistent(
                            button, wp == win32::BST_INDETERMINATE);
                        gtk_toggle_button_set_active(
                            button, wp != win32::BST_UNCHECKED);
                        return 0;
                    }
                }
                if(GTK_IS_ENTRY(view) || GTK_IS_TEXT_VIEW(view)) {
                    auto *entry =
                        GTK_IS_ENTRY(view) ? GTK_EDITABLE(view) : nullptr;
                    auto *buffer = entry
                        ? nullptr
                        : gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
                    if(msg == win32::EM_SETSEL) {
                        const auto content = GetItemText(id);
                        const int start =
                            CharacterOffset(content, static_cast<int>(wp));
                        const int end = start < 0
                            ? start
                            : CharacterOffset(content, static_cast<int>(lp));
                        if(entry) {
                            gtk_editable_select_region(entry, start, end);
                        } else {
                            GtkTextIter a, b;
                            gtk_text_buffer_get_iter_at_offset(buffer, &a,
                                                               start);
                            gtk_text_buffer_get_iter_at_offset(buffer, &b, end);
                            gtk_text_buffer_select_range(buffer, &b, &a);
                        }
                        return 0;
                    }
                    if(msg == win32::EM_REPLACESEL && text) {
                        if(entry) {
                            gtk_editable_delete_selection(entry);
                            int pos = gtk_editable_get_position(entry);
                            gtk_editable_insert_text(entry, text->c_str(), -1,
                                                     &pos);
                            gtk_editable_set_position(entry, pos);
                        } else {
                            gtk_text_buffer_delete_selection(buffer, FALSE,
                                                             TRUE);
                            gtk_text_buffer_insert_at_cursor(buffer,
                                                             text->c_str(), -1);
                        }
                        return 0;
                    }
                    if(msg == win32::EM_SETREADONLY) {
                        if(entry)
                            gtk_editable_set_editable(entry, !wp);
                        else
                            gtk_text_view_set_editable(GTK_TEXT_VIEW(view),
                                                       !wp);
                        return 1;
                    }
                    if(msg == win32::EM_LIMITTEXT && entry)
                        gtk_entry_set_max_length(
                            GTK_ENTRY(view),
                            std::min<std::uintptr_t>(wp, 65535));
                }

                if(GTK_IS_LIST_BOX(view) || GTK_IS_COMBO_BOX_TEXT(view))
                    return ListMessage(*item, view, msg, wp, lp, text);
                if(GTK_IS_RANGE(view) && msg == win32::TBM_GETPOS)
                    return std::lround(gtk_range_get_value(GTK_RANGE(view)));
                const auto result =
                    MemoryDialogBackend::SendItemMessage(id, msg, wp, lp, text);
                if(GTK_IS_RANGE(view)) {
                    auto *range = GTK_RANGE(view);
                    if(msg == win32::TBM_SETPOS)
                        gtk_range_set_value(range, item->pos);
                    else if((msg == win32::TBM_SETRANGE ||
                             msg == win32::TBM_SETRANGEMIN ||
                             msg == win32::TBM_SETRANGEMAX) &&
                            item->rangeMax > item->rangeMin)
                        gtk_range_set_range(range, item->rangeMin,
                                            item->rangeMax);
                }
                return result;
            }

        private:
            long ListMessage(MemoryItem &item, GtkWidget *view, unsigned msg,
                             std::uintptr_t wp, std::uintptr_t lp,
                             const std::string *text) {
                auto *combo = GTK_IS_COMBO_BOX_TEXT(view)
                    ? GTK_COMBO_BOX_TEXT(view)
                    : nullptr;
                auto *list = combo ? nullptr : GTK_LIST_BOX(view);
                const int index = static_cast<int>(wp);
                const bool valid = wp < item.list.size();
                const auto result = MemoryDialogBackend::SendItemMessage(
                    item.templ.id, msg, wp, lp, text);
                switch(msg) {
                    case win32::LB_ADDSTRING:
                    case win32::CB_ADDSTRING:
                    case win32::LB_INSERTSTRING:
                    case win32::CB_INSERTSTRING: {
                        const char *label = item.list[result].c_str();
                        if(combo)
                            gtk_combo_box_text_insert_text(combo, result,
                                                           label);
                        else {
                            auto *row = gtk_label_new(label);
                            gtk_label_set_xalign(GTK_LABEL(row), 0);
                            gtk_widget_show(row);
                            gtk_list_box_insert(list, row, result);
                        }
                        break;
                    }
                    case win32::LB_DELETESTRING:
                    case win32::CB_DELETESTRING:
                        if(!valid)
                            return -1;
                        if(combo)
                            gtk_combo_box_text_remove(combo, index);
                        else if(auto *row =
                                    gtk_list_box_get_row_at_index(list, index))
                            gtk_widget_destroy(GTK_WIDGET(row));
                        return static_cast<long>(item.list.size());
                    case win32::LB_RESETCONTENT:
                    case win32::CB_RESETCONTENT:
                        if(combo)
                            gtk_combo_box_text_remove_all(combo);
                        else
                            while(auto *row =
                                      gtk_list_box_get_row_at_index(list, 0))
                                gtk_widget_destroy(GTK_WIDGET(row));
                        break;
                    case win32::LB_SETCURSEL:
                    case win32::CB_SETCURSEL:
                        if(combo)
                            gtk_combo_box_set_active(GTK_COMBO_BOX(combo),
                                                     valid ? index : -1);
                        else
                            gtk_list_box_select_row(
                                list,
                                valid
                                    ? gtk_list_box_get_row_at_index(list, index)
                                    : nullptr);
                        return valid ? index : -1;
                    case win32::LB_GETCURSEL:
                    case win32::CB_GETCURSEL: {
                        if(combo)
                            return gtk_combo_box_get_active(
                                GTK_COMBO_BOX(combo));
                        auto *rows = gtk_list_box_get_selected_rows(list);
                        const int selected = rows
                            ? gtk_list_box_row_get_index(
                                  GTK_LIST_BOX_ROW(rows->data))
                            : -1;
                        g_list_free(rows);
                        return selected;
                    }
                    case win32::LB_SETSEL:
                        if(list) {
                            if(static_cast<int>(lp) == -1) {
                                if(wp)
                                    gtk_list_box_select_all(list);
                                else
                                    gtk_list_box_unselect_all(list);
                            } else if(auto *row = gtk_list_box_get_row_at_index(
                                          list, static_cast<int>(lp))) {
                                if(wp)
                                    gtk_list_box_select_row(list, row);
                                else
                                    gtk_list_box_unselect_row(list, row);
                            }
                        }
                        break;
                    case win32::LB_GETSEL:
                        if(list && valid)
                            return gtk_list_box_row_is_selected(
                                gtk_list_box_get_row_at_index(list, index));
                        return -1;
                    case win32::LB_GETSELCOUNT: {
                        if(!list)
                            return -1;
                        auto *rows = gtk_list_box_get_selected_rows(list);
                        const long count = g_list_length(rows);
                        g_list_free(rows);
                        return count;
                    }
                }
                return result;
            }
        };
    } // namespace

    std::unique_ptr<DialogBackend> CreatePlatformDialogBackend() {
        return std::make_unique<GtkDialogBackend>();
    }
    bool PlatformDialogBackendAvailable() { return true; }
} // namespace krkr::dialog
