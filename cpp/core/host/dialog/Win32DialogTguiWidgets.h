#pragma once

#include "Win32DialogMemory.h"
#include "Win32DialogTguiDrawing.h"

#include <TGUI/TGUI.hpp>
#include <SDL3/SDL_events.h>
#include <SDL3/SDL_keyboard.h>

#include <cmath>
#include <functional>
#include <optional>
#include <set>
#include <type_traits>
#include <utility>

namespace krkr::dialog {
    struct WidgetInput {
        MemoryDialogBackend::Action action;
        int id;
        int value;
        std::string text;
        int anchor = -1;
        int caret = -1;
        std::vector<int> selected{};
        bool keepOpen = false;
        bool acceptOnly = false;
    };
    struct EditSelection {
        int id, start, end;
    };
    struct ComboPopupEvent {
        int id;
        bool open;
        bool accepted;
    };

    // TGUI emits signals synchronously, including when a script changes a
    // widget. Record only signals from a real input event, never from Sync.
    class TguiWidgets {
        using Action = MemoryDialogBackend::Action;
        using Key = tgui::Event::KeyboardKey;
        using Color = tgui::Color;
        bool recording_ = false;
        SDL_Keymod modifiers_ = SDL_KMOD_NONE;
        std::optional<WidgetInput> input_;
        std::optional<EditSelection> selection_;
        std::vector<ComboPopupEvent> popupEvents_;

        void Emit(Action action, int id, int value, std::string text = {}) {
            if(recording_)
                input_ = WidgetInput{ action, id, value, std::move(text) };
        }

        // TGUI sizes only the glyph of a check/radio. Win32 makes the full
        // template rectangle clickable, including space beyond its caption.
        template <class Base>
        struct Choice : Base {
            using Base::Base;
            tgui::FloatRect hit;
            bool isMouseOnWidget(tgui::Vector2f pos) const override {
                return hit.contains(pos);
            }
            void Sync(const MemoryItem &m) {
                hit = { float(m.px), float(m.py), float(m.pw), float(m.ph) };
                const float side = std::clamp(std::min(m.pw, m.ph), 1, 16);
                this->setPosition(hit.left, hit.top + (hit.height - side) / 2);
                this->setSize(side, side);
                this->setMaxWidth(hit.width);
                this->setText(m.text);
                this->setChecked(m.check != 0);
            }
        };

        // TGUI unchecks every sibling named "RadioButton". Use a separate
        // type so only the shared dialog model applies WS_GROUP changes.
        struct Radio final : Choice<tgui::RadioButton> {
            Radio() : Choice("DialogRadio") {}

            static bool Direction(Key code) {
                return code == Key::Left || code == Key::Right ||
                    code == Key::Up || code == Key::Down;
            }
            bool
            canHandleKeyPress(const tgui::Event::KeyEvent &event) override {
                return Direction(event.code) ||
                    RadioButton::canHandleKeyPress(event);
            }
            void keyPressed(const tgui::Event::KeyEvent &event) override {
                if(!Direction(event.code) || !getParent()) {
                    RadioButton::keyPressed(event);
                    return;
                }
                const auto &siblings = getParent()->getWidgets();
                const bool reverse =
                    event.code == Key::Left || event.code == Key::Up;
                std::vector<Radio *> group;
                for(const auto &widget : siblings) {
                    auto *radio = dynamic_cast<Radio *>(widget.get());
                    if(widget->hasUserData() && widget->getUserData<bool>()) {
                        if(std::find(group.begin(), group.end(), this) !=
                           group.end())
                            break;
                        group.clear();
                    }
                    if(radio && radio->isEnabled() && radio->isVisible())
                        group.push_back(radio);
                }
                const auto it = std::find(group.begin(), group.end(), this);
                if(it == group.end() || group.size() < 2)
                    return;
                const auto index = static_cast<std::size_t>(it - group.begin());
                auto *target =
                    group[(index + (reverse ? group.size() - 1 : 1)) %
                          group.size()];
                target->setFocused(true);
                target->setChecked(true);
            }
        };

        struct ScrollBar final : tgui::Scrollbar {
            int base = 0;
        };

        struct Progress final : tgui::ProgressBar {
            Color normal;
            int state = win32::PBST_NORMAL;
        };

        template <class Base>
        struct Tabs final : Base {
            std::vector<DialogDrawItem> owner;
            mutable TguiDrawingCache drawing;
            void draw(tgui::BackendRenderTarget &target,
                      tgui::RenderStates states) const override {
                Base::draw(target, states);
                TguiDrawingCache::Frame frame(drawing);
                if(owner.empty())
                    return;
                const auto &border = this->m_bordersCached;
                states.transform.translate(border.getOffset());
                auto position = this->getPosition() + border.getOffset();
                const auto viewport = this->getParent()
                    ? this->getParent()->getSize()
                    : this->getSize();
                for(std::size_t i = 0;
                    i < owner.size() && i < this->m_tabs.size(); ++i) {
                    if(position.x >= viewport.x || position.y >= viewport.y)
                        break;
                    if(!this->m_tabs[i].visible)
                        continue;
                    tgui::Vector2f extent, step;
                    if constexpr(std::is_same_v<Base, tgui::VerticalTabs>) {
                        extent = { this->getSize().x -
                                       border.getLeftPlusRight(),
                                   this->getTabHeight() };
                        step = { 0, extent.y + border.getTopPlusBottom() / 2 };
                    } else {
                        extent = { this->m_tabs[i].width,
                                   this->getSize().y -
                                       border.getTopPlusBottom() };
                        step = { extent.x + border.getLeftPlusRight() / 2, 0 };
                    }
                    const auto &item = owner[i];
                    if((item.foreground >= 0 || item.background >= 0 ||
                        !item.commands.empty()) &&
                       position.x + extent.x > 0 && position.y + extent.y > 0) {
                        const bool active = int(i) == this->m_selectedTab;
                        const Color bg = active
                            ? this->m_selectedBackgroundColorCached
                            : (int(i) == this->m_hoveringTab
                                   ? this->m_backgroundColorHoverCached
                                   : this->m_backgroundColorCached);
                        const Color fg = active
                            ? this->m_selectedTextColorCached
                            : this->m_textColorCached;
                        target.drawFilledRect(states, extent,
                                              RowColor(item.background, bg));
                        frame.Draw(target, states, extent, i, item.commands);
                        DrawTextCell(target, states, extent, item.text,
                                     RowColor(item.foreground, fg),
                                     this->m_fontCached, this->m_textSizeCached,
                                     true);
                    }
                    states.transform.translate(step);
                    position += step;
                }
            }
            bool
            canHandleKeyPress(const tgui::Event::KeyEvent &event) override {
                return Radio::Direction(event.code) && this->getTabsCount() > 0;
            }
            void keyPressed(const tgui::Event::KeyEvent &event) override {
                if(!canHandleKeyPress(event))
                    return;
                const bool reverse =
                    event.code == Key::Left || event.code == Key::Up;
                const int next = this->getSelectedIndex() + (reverse ? -1 : 1);
                if(next >= 0 &&
                   static_cast<std::size_t>(next) < this->getTabsCount())
                    this->select(static_cast<std::size_t>(next));
            }
        };

        struct Palette {
            Color text;
            Color field;
            Color border;
            Color hover;
            Color focus;
            Color background;

            explicit Palette(bool dark) :
                text(dark ? "#f2f4f8" : "#182335"),
                field(dark ? "#303640" : "#ffffff"),
                border(dark ? "#606976" : "#bdc6d3"),
                hover(dark ? "#434c58" : "#eef5ff"),
                focus(dark ? "#79baff" : "#1469be"),
                background(dark ? "#1f2126" : "#f5f7fa") {}

            template <class Renderer>
            void List(Renderer *r) const {
                r->setBorders(1);
                r->setBorderColor(border);
                r->setTextColor(text);
                r->setTextColorHover(text);
                r->setBackgroundColor(field);
                r->setBackgroundColorHover(hover);
                r->setSelectedTextColor(Color::White);
                r->setSelectedTextColorHover(Color::White);
                r->setSelectedBackgroundColor("#1469be");
                r->setSelectedBackgroundColorHover("#105ca6");
            }
        };

#include "Win32DialogTguiLists.h"

        static void SyncReport(Report &view, const MemoryItem &m) {
            view.owner = m.draw;
            view.setItemHeight(std::max(1, m.itemHeight));
            if(view.getColumnCount() != m.lvColumns.size()) {
                view.removeAllColumns();
                for(const auto &title : m.lvColumns)
                    view.addColumn(title);
            }
            for(std::size_t i = 0; i < m.lvColumns.size(); ++i) {
                if(view.getColumnText(i) != m.lvColumns[i])
                    view.setColumnText(i, m.lvColumns[i]);
                if(i < m.lvWidths.size() && m.lvWidths[i] > 0 &&
                   view.getColumnDesignWidth(i) != m.lvWidths[i])
                    view.setColumnWidth(i, float(m.lvWidths[i]));
            }
            view.setHeaderVisible(!m.lvColumns.empty() &&
                                  !(m.style & win32::LVS_NOCOLUMNHEADER) &&
                                  (m.style & win32::LVS_TYPEMASK) ==
                                      win32::LVS_REPORT);
            while(view.getItemCount() > m.lvRows.size())
                view.removeItem(view.getItemCount() - 1);
            for(std::size_t i = 0; i < m.lvRows.size(); ++i) {
                const auto &row = m.lvRows[i];
                std::vector<tgui::String> cells(row.begin(), row.end());
                if(i < m.draw.size() && !cells.empty())
                    cells.front() = m.draw[i].text;
                if(view.getItemCount() == i)
                    view.addItem(cells);
                else if(view.getItemRow(i) != cells)
                    view.changeItem(i, cells);
            }
            if(view.getSelectedItemIndex() != m.lvSel) {
                if(m.lvSel < 0)
                    view.deselectItems();
                else
                    view.setSelectedItem(m.lvSel);
            }
        }

        static std::string WindowsLines(const tgui::String &text) {
            std::string result;
            for(char c : text.toStdString()) {
                if(c == '\n')
                    result += '\r';
                result += c;
            }
            return result;
        }

    public:
        bool DismissPopup() {
            if(auto combo = opened_.lock()) {
                if(!recording_)
                    popupEvents_.push_back({ combo->list->id, false, false });
                combo->Hide(true);
                return true;
            }
            return false;
        }

        void BeginInput(const SDL_Event &event) {
            input_.reset();
            selection_.reset();
            recording_ = true;
            if(auto combo = editing_.lock())
                combo->edit->RememberSelection();
            if(event.type == SDL_EVENT_KEY_DOWN ||
               event.type == SDL_EVENT_KEY_UP)
                modifiers_ = event.key.mod;
            else if(event.type == SDL_EVENT_WINDOW_FOCUS_GAINED)
                modifiers_ = SDL_GetModState();
            else if(event.type == SDL_EVENT_WINDOW_FOCUS_LOST) {
                modifiers_ = SDL_KMOD_NONE;
                if(auto combo = opened_.lock())
                    combo->Hide(false);
            }
            if(event.type == SDL_EVENT_KEY_DOWN && event.key.key == SDLK_TAB) {
                // Let TGUI advance from the edit, not from the temporary
                // list appended after the last dialog control.
                if(auto combo = opened_.lock()) {
                    if(combo->list->caret >= 0)
                        combo->list->Commit();
                    else
                        combo->Hide(true);
                }
            }
        }

        std::optional<WidgetInput> TakeInput() {
            if(auto combo = opened_.lock(); combo && !combo->list->isFocused())
                combo->Hide(false);
            if(auto combo = editing_.lock(); combo &&
               combo->edit->isFocused() &&
               (!input_ || input_->id != combo->list->id))
                selection_ = combo->edit->ChangedSelection(combo->list->id);
            recording_ = false;
            return std::exchange(input_, std::nullopt);
        }

        std::optional<EditSelection> TakeEditSelection() {
            return std::exchange(selection_, std::nullopt);
        }
        std::vector<ComboPopupEvent> TakePopupEvents() {
            return std::exchange(popupEvents_, {});
        }
        void FinishSync() {
            if(auto combo = opened_.lock()) {
                combo->list->moveToFront();
                combo->list->setFocused(true);
            }
        }

        tgui::Widget::Ptr MakeExtra(const MemoryItem &m, bool dark) {
            const Palette colors(dark);
            const int id = m.templ.id;
            const auto select = [this, id](int value) {
                Emit(Action::Select, id, value);
            };
            switch(m.templ.type) {
                case ItemType::Radio:
                case ItemType::CheckBox: {
                    tgui::RadioButton::Ptr button;
                    if(m.templ.type == ItemType::Radio) {
                        button = std::make_shared<Radio>();
                        // A click on a checked radio still sends BN_CLICKED.
                        button->onClick(
                            [this, id] { Emit(Action::Check, id, 1); });
                    } else
                        button = std::make_shared<Choice<tgui::CheckBox>>();
                    auto *r = button->getRenderer();
                    r->setBorders(1);
                    r->setBorderColor(colors.border);
                    r->setBorderColorFocused(colors.focus);
                    r->setBorderColorHover(colors.focus);
                    r->setBackgroundColor(colors.field);
                    r->setBackgroundColorHover(colors.hover);
                    r->setCheckColor(colors.focus);
                    r->setCheckColorHover(colors.focus);
                    r->setTextColor(colors.text);
                    r->setTextColorHover(colors.text);
                    button->onChange([this, id](bool value) {
                        Emit(Action::Check, id, value);
                    });
                    return button;
                }
                case ItemType::GroupBox: {
                    auto group = tgui::Group::create();
                    group->setIgnoreMouseEvents(true);
                    group->setFocusable(false);
                    auto frame = tgui::Panel::create();
                    frame->getRenderer()->setBorders(1);
                    frame->getRenderer()->setBorderColor(colors.border);
                    frame->getRenderer()->setBackgroundColor(
                        Color::Transparent);
                    frame->setPosition(0, 9);
                    frame->setSize("100%", "100% - 9");
                    frame->setFocusable(false);
                    group->add(frame);
                    auto label = tgui::Label::create();
                    label->getRenderer()->setBackgroundColor(colors.background);
                    label->getRenderer()->setTextColor(colors.text);
                    label->setPosition(8, 0);
                    group->add(label, "caption");
                    return group;
                }
                case ItemType::Edit: {
                    if(!(m.style & win32::ES_MULTILINE))
                        return {};
                    auto edit = tgui::TextArea::create();
                    auto *r = edit->getRenderer();
                    r->setPadding({ 5, 3 });
                    r->setTextColor(colors.text);
                    r->setCaretColor(colors.text);
                    r->setBackgroundColor(colors.field);
                    r->setBorderColor(colors.border);
                    r->setSelectedTextColor(Color::White);
                    r->setSelectedTextBackgroundColor("#1469be");
                    if(m.style & (win32::WS_HSCROLL | win32::ES_AUTOHSCROLL))
                        edit->setHorizontalScrollbarPolicy(
                            tgui::Scrollbar::Policy::Automatic);
                    edit->onTextChange([this, id](const tgui::String &text) {
                        if(recording_)
                            Emit(Action::Edit, id, 0, WindowsLines(text));
                    });
                    return edit;
                }
                case ItemType::ListBox:
                    return std::make_shared<Rows>(*this, id, colors);
                case ItemType::Tab: {
                    std::shared_ptr<tgui::TabsBase> tabs;
                    if(m.style & win32::TCS_VERTICAL)
                        tabs = std::make_shared<Tabs<tgui::VerticalTabs>>();
                    else
                        tabs = std::make_shared<Tabs<tgui::Tabs>>();
                    colors.List(tabs->getRenderer());
                    tabs->setFocusable(true);
                    tabs->onTabSelect([select, self = tabs.get()] {
                        select(self->getSelectedIndex());
                    });
                    return tabs;
                }
                case ItemType::ListView: {
                    auto view = std::make_shared<Report>();
                    auto *r = view->getRenderer();
                    colors.List(r);
                    r->setHeaderTextColor(colors.text);
                    r->setHeaderBackgroundColor(colors.background);
                    view->setItemHeight(22);
                    view->setHeaderHeight(24);
                    view->setAutoScroll(false);
                    view->onItemSelect(select);
                    return view;
                }
                case ItemType::ComboBox: {
                    auto combo = std::make_shared<Combo>(*this, m, colors);
                    combo->Bind(combo);
                    return combo;
                }
                case ItemType::TrackBar: {
                    auto slider = tgui::Slider::create();
                    auto *r = slider->getRenderer();
                    r->setBorders(0);
                    r->setTrackColor(colors.border);
                    r->setTrackColorHover(colors.border);
                    r->setThumbColor(colors.focus);
                    r->setThumbColorHover(colors.focus);
                    slider->setStep(1);
                    slider->onValueChange([this, id](float value) {
                        Emit(Action::Scroll, id,
                             int(std::clamp<double>(std::round(value),
                                                    INT32_MIN, INT32_MAX)));
                    });
                    return slider;
                }
                case ItemType::ScrollBar: {
                    auto bar = std::make_shared<ScrollBar>();
                    auto *r = bar->getRenderer();
                    r->setTrackColor(colors.field);
                    r->setThumbColor(colors.border);
                    r->setThumbColorHover(colors.focus);
                    r->setArrowColor(colors.text);
                    r->setArrowBackgroundColor(colors.background);
                    bar->setPolicy(tgui::Scrollbar::Policy::Always);
                    bar->setScrollAmount(1);
                    bar->onValueChange(
                        [this, id, self = bar.get()](unsigned value) {
                            Emit(Action::Scroll, id,
                                 int(std::int64_t(self->base) + value));
                        });
                    return bar;
                }
                case ItemType::Progress: {
                    auto progress = std::make_shared<Progress>();
                    progress->normal = colors.focus;
                    auto *r = progress->getRenderer();
                    r->setBorderColor(colors.border);
                    r->setBackgroundColor(colors.field);
                    r->setFillColor(colors.focus);
                    progress->setIgnoreMouseEvents(true);
                    progress->setFocusable(false);
                    return progress;
                }
                default:
                    return {};
            }
        }

        static void SelectText(const MemoryItem &m,
                               const tgui::Widget::Ptr &widget) {
            if(auto *combo = dynamic_cast<Combo *>(widget.get())) {
                combo->Select(m);
                return;
            }
            auto *area = dynamic_cast<tgui::TextArea *>(widget.get());
            if(!area)
                return;
            auto &edit = *area;
            if(m.editSelStart < 0) {
                edit.setCaretPosition(edit.getSelectionEnd());
                return;
            }
            // EM_SETSEL counts UTF-16 code units, including both halves of
            // CRLF. TextArea counts Unicode code points and keeps LF only.
            const auto text = edit.getText();
            const auto index = [&](int limit) {
                std::size_t n = 0;
                for(int units = 0;
                    n < text.size() && (limit < 0 || units < limit); ++n)
                    units += (text[n] == '\n' || text[n] > 0xffff) ? 2 : 1;
                return n;
            };
            edit.setSelectedText(index(m.editSelStart), index(m.editSelEnd));
        }

        static void SyncExtra(const MemoryItem &m,
                              const tgui::Widget::Ptr &widget) {
            // Arrow-key navigation must also respect group starts on labels
            // and other non-radio controls, including script style changes.
            widget->setUserData((m.style & win32::WS_GROUP) != 0);
            const auto span = std::max<std::int64_t>(
                0, std::int64_t(m.rangeMax) - m.rangeMin);
            const auto value = std::clamp<std::int64_t>(
                std::int64_t(m.pos) - m.rangeMin, 0, span);
            const int w = std::max(0, m.pw), h = std::max(0, m.ph);
            switch(m.templ.type) {
                case ItemType::CheckBox:
                    static_cast<Choice<tgui::CheckBox> &>(*widget).Sync(m);
                    break;
                case ItemType::Radio:
                    static_cast<Radio &>(*widget).Sync(m);
                    break;
                case ItemType::GroupBox: {
                    auto &group = static_cast<tgui::Group &>(*widget);
                    auto label = group.get<tgui::Label>("caption");
                    label->setVisible(!m.text.empty());
                    label->setText(" " + m.text + " ");
                    break;
                }
                case ItemType::Edit:
                    if(auto *area =
                           dynamic_cast<tgui::TextArea *>(widget.get())) {
                        auto &edit = *area;
                        edit.setReadOnly((m.style & win32::ES_READONLY) != 0);
                        tgui::String text(m.text);
                        text.replace('\r', U"");
                        if(edit.getText() != text)
                            edit.setText(text);
                    }
                    break;
                case ItemType::ListBox:
                    static_cast<Rows &>(*widget).Sync(m);
                    break;
                case ItemType::ComboBox:
                    static_cast<Combo &>(*widget).Sync(m);
                    break;
                case ItemType::Tab: {
                    auto &tabs = static_cast<tgui::TabsBase &>(*widget);
                    const bool opposite = (m.style & win32::TCS_BOTTOM) != 0;
                    const int tabHeight =
                        m.OwnerType() ? std::max(1, m.itemHeight) : 28;
                    if(auto *vertical =
                           dynamic_cast<Tabs<tgui::VerticalTabs> *>(&tabs)) {
                        vertical->owner = m.draw;
                        const int width = std::min(w, 108);
                        vertical->setTabWidth(float(width));
                        vertical->setTabHeight(float(tabHeight));
                        if(opposite)
                            vertical->setPosition(float(m.px + w - width),
                                                  float(m.py));
                    } else {
                        static_cast<Tabs<tgui::Tabs> &>(tabs).owner = m.draw;
                        const int height = std::min(h, tabHeight);
                        tabs.setSize(float(w), float(height));
                        if(opposite)
                            tabs.setPosition(float(m.px),
                                             float(m.py + h - height));
                    }
                    while(tabs.getTabsCount() > m.list.size())
                        tabs.remove(tabs.getTabsCount() - 1);
                    for(std::size_t i = 0; i < m.list.size(); ++i) {
                        if(i == tabs.getTabsCount())
                            tabs.add(RowText(m, i), false);
                        else if(tabs.getText(i) != RowText(m, i))
                            tabs.changeText(i, RowText(m, i));
                    }
                    if(m.sel != tabs.getSelectedIndex()) {
                        if(m.sel < 0)
                            tabs.deselect();
                        else
                            tabs.select(static_cast<std::size_t>(m.sel));
                    }
                    break;
                }
                case ItemType::ListView:
                    SyncReport(static_cast<Report &>(*widget), m);
                    break;
                case ItemType::TrackBar: {
                    auto &slider = static_cast<tgui::Slider &>(*widget);
                    const bool vertical = (m.style & win32::TBS_VERT) != 0;
                    slider.setOrientation(vertical
                                              ? tgui::Orientation::Vertical
                                              : tgui::Orientation::Horizontal);
                    slider.setInvertedDirection(vertical);
                    const float thickness =
                        std::min(10.f, (vertical ? w : h) * 0.6f);
                    if(vertical) {
                        slider.setPosition(m.px + (w - thickness) / 2,
                                           float(m.py));
                        slider.setSize(thickness, float(h));
                    } else {
                        slider.setPosition(float(m.px),
                                           m.py + (h - thickness) / 2);
                        slider.setSize(float(w), thickness);
                    }
                    slider.setMinimum(float(m.rangeMin));
                    slider.setMaximum(float(std::max(m.rangeMax, m.rangeMin)));
                    slider.setValue(float(m.pos));
                    break;
                }
                case ItemType::ScrollBar: {
                    auto &bar = static_cast<ScrollBar &>(*widget);
                    bar.base = m.rangeMin;
                    bar.setOrientation((m.style & win32::SBS_VERT)
                                           ? tgui::Orientation::Vertical
                                           : tgui::Orientation::Horizontal);
                    bar.setMaximum(
                        unsigned(std::min<std::int64_t>(span + 1, UINT32_MAX)));
                    bar.setViewportSize(unsigned(std::max(1, m.page)));
                    bar.setValue(unsigned(value));
                    break;
                }
                case ItemType::Progress: {
                    auto &bar = static_cast<Progress &>(*widget);
                    if(bar.state != m.progressState) {
                        bar.state = m.progressState;
                        bar.getRenderer()->setFillColor(
                            bar.state == win32::PBST_ERROR ? Color("#cf3733")
                                : bar.state == win32::PBST_PAUSED
                                ? Color("#d99b18")
                                : bar.normal);
                    }
                    using Fill = tgui::ProgressBar::FillDirection;
                    bar.setFillDirection((m.style & win32::PBS_VERTICAL)
                                             ? Fill::BottomToTop
                                             : Fill::LeftToRight);
                    bar.setMaximum(unsigned(std::max<std::int64_t>(1, span)));
                    bar.setValue(unsigned(value));
                    break;
                }
                default:
                    break;
            }
        }
    };
} // namespace krkr::dialog
