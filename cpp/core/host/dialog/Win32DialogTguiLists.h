// Included by TguiWidgets. A single set of row boundaries drives painting,
// scrolling and hit testing, including LBS/CBS_OWNERDRAWVARIABLE items.
static const std::string &RowText(const MemoryItem &m, std::size_t i) {
    return i < m.draw.size() ? m.draw[i].text : m.list[i];
}
static Color RowColor(int rgb, Color fallback) {
    return rgb < 0 ? fallback
                   : Color((rgb >> 16) & 255, (rgb >> 8) & 255, rgb & 255);
}

// Keep TGUI's native column resizing, scrolling and selection. Only repaint
// the visible cells for which the owner supplied colors or drawing commands.
struct Report final : tgui::ListView {
    std::vector<DialogDrawItem> owner;
    mutable TguiDrawingCache drawing;
    void draw(tgui::BackendRenderTarget &target,
              tgui::RenderStates states) const override {
        ListView::draw(target, states);
        TguiDrawingCache::Frame frame(drawing);
        if(owner.empty() || !m_itemHeight)
            return;
        const auto top = m_verticalScrollbar->getValue();
        const auto height = m_verticalScrollbar->getViewportSize();
        const float width = getInnerSize().x -
            m_paddingCached.getLeftPlusRight() -
            (m_verticalScrollbar->isShown() ? m_verticalScrollbar->getSize().x
                                            : 0);
        if(!height || width <= 0)
            return;
        states.transform.translate(m_bordersCached.getOffset() +
                                   m_paddingCached.getOffset());
        states.transform.translate({ 0, getCurrentHeaderHeight() });
        target.addClippingLayer(states, { 0, 0, width, float(height) });
        const unsigned step =
            m_itemHeight + (m_showHorizontalGridLines ? m_gridLinesWidth : 0);
        for(std::size_t i = top / step; i < owner.size() &&
            i < getItemCount() && i * step < std::size_t(top) + height;
            ++i) {
            const auto &item = owner[i];
            if(item.foreground < 0 && item.background < 0 &&
               item.commands.empty())
                continue;
            const bool active = m_selectedItems.count(i) != 0;
            const auto bg = active
                ? m_selectedBackgroundColorCached
                : (int(i) == m_hoveredItem ? m_backgroundColorHoverCached
                                           : m_backgroundColorCached);
            const auto fg = RowColor(item.foreground,
                                     active ? m_selectedTextColorCached
                                            : m_textColorCached);
            auto state = states;
            state.transform.translate({ 0, float(i * step) - float(top) });
            target.drawFilledRect(state, { width, float(m_itemHeight) },
                                  RowColor(item.background, bg));
            frame.Draw(target, state, { width, float(m_itemHeight) }, i,
                       item.commands);
            state.transform.translate(
                { -float(m_horizontalScrollbar->getValue()), 0 });
            const auto cells = getItemRow(i);
            for(std::size_t j = 0; j < cells.size(); ++j) {
                const float column =
                    j < getColumnCount() ? getColumnWidth(j) : width;
                DrawTextCell(target, state, { column, float(m_itemHeight) },
                             cells[j], fg, m_fontCached, m_textSizeCached);
                state.transform.translate({ column, 0 });
            }
        }
        target.removeClippingLayer();
    }
};

struct Rows final : tgui::ListBox {
    struct Row {
        tgui::String text;
        int foreground = -1;
        int background = -1;
        std::vector<DialogDrawCommand> commands;
    };
    mutable TguiDrawingCache drawing;
    TguiWidgets &bridge;
    const int id;
    Palette palette;
    std::vector<Row> rows;
    std::vector<unsigned> offsets{ 0 };
    std::set<int> selected;
    int caret = -1, anchor = -1, hover = -1, top = 0;
    bool multiple = false, extended = false, popup = false;
    bool holding = false, toggleOn = false;
    std::function<void()> picked;

    Rows(TguiWidgets &bridge_, int id_, const Palette &colors) :
        bridge(bridge_), id(id_), palette(colors) {
        colors.List(getRenderer());
        getRenderer()->setPadding(0);
        setAutoScroll(false);
    }
    int Count() const { return static_cast<int>(rows.size()); }
    void ResetPopup(int current) {
        // TGUI pins a resized ListBox to the bottom if the old viewport
        // fitted all items. A newly expanded Win32 combo starts at its
        // configured top row and scrolls just enough to reveal the selection.
        m_scrollbar->setMaximum(offsets.back());
        m_scrollbar->setValue(top >= 0 && top < Count() ? offsets[top] : 0);
        caret = current;
        selected.clear();
        if(current >= 0)
            selected.insert(current);
        Reveal(current);
    }
    void Reveal(int index) {
        if(index < 0 || index >= Count())
            return;
        const auto start = offsets[index], end = offsets[index + 1];
        const auto pos = m_scrollbar->getValue(),
                   size = m_scrollbar->getViewportSize();
        if(start < pos || end - start >= size)
            m_scrollbar->setValue(start);
        else if(end - pos > size)
            m_scrollbar->setValue(end - size);
    }
    void Sync(const MemoryItem &m) {
        multiple = m.Multiple();
        extended = multiple && (m.style & win32::LBS_EXTENDEDSEL);
        rows.resize(m.list.size());
        offsets.resize(rows.size() + 1);
        for(std::size_t i = 0; i < rows.size(); ++i) {
            rows[i].text = RowText(m, i);
            rows[i].foreground = i < m.draw.size() ? m.draw[i].foreground : -1;
            rows[i].background = i < m.draw.size() ? m.draw[i].background : -1;
            if(i < m.draw.size())
                rows[i].commands = m.draw[i].commands;
            else
                rows[i].commands.clear();
            const int height =
                m.Variable() && i < m.itemHeights.size() && m.itemHeights[i] > 0
                ? m.itemHeights[i]
                : m.itemHeight;
            offsets[i + 1] = offsets[i] +
                std::min(UINT32_MAX - offsets[i],
                         unsigned(std::clamp(height, 1, 65535)));
        }
        m_scrollbar->setMaximum(offsets.back());
        m_scrollbar->setScrollAmount(std::max(1, m.itemHeight));
        const int oldCaret = caret;
        caret = multiple ? m.caret : m.sel;
        anchor = m.anchor;
        selected.clear();
        if(multiple)
            selected.insert(m.selected.begin(), m.selected.end());
        else if(caret >= 0)
            selected.insert(caret);
        if(top != m.topIndex && m.topIndex >= 0 && m.topIndex < Count()) {
            top = m.topIndex;
            m_scrollbar->setValue(offsets[top]);
        } else if(oldCaret != caret)
            Reveal(caret);
    }
    void Commit() {
        if(!bridge.recording_)
            return;
        bridge.Emit(Action::Select, id, caret);
        if(multiple) {
            auto &input = *bridge.input_;
            input.anchor = anchor;
            input.selected.assign(selected.begin(), selected.end());
        }
        if(picked)
            picked();
    }
    void Choose(int index, bool control, bool shift, bool keyboard,
                bool space = false, bool drag = false) {
        if(index < 0 || index >= Count())
            return;
        const int previous = caret;
        caret = index;
        if(!multiple) {
            selected = { index };
        } else if(extended && (shift || drag)) {
            if(anchor < 0 || anchor >= Count())
                anchor = previous >= 0 ? previous : 0;
            if(!control)
                selected.clear();
            for(int i = std::min(anchor, caret); i <= std::max(anchor, caret);
                ++i)
                selected.insert(i);
        } else if(keyboard && !space && (!extended || control)) {
            // Moving the caret does not change the selection in MULTIPLESEL,
            // or when Ctrl is held in an EXTENDEDSEL list.
        } else if(!extended || control) {
            if(!drag) {
                anchor = index;
                toggleOn = !selected.count(index);
            }
            if(toggleOn)
                selected.insert(index);
            else
                selected.erase(index);
        } else {
            anchor = index;
            selected = { index };
        }
        Reveal(caret);
        if(!popup || !isVisible())
            Commit();
        else if(keyboard && previous != caret && bridge.recording_) {
            bridge.Emit(Action::Select, id, caret);
            bridge.input_->keepOpen = true;
        }
    }
    int Hit(tgui::Vector2f pos) const {
        pos -= getPosition();
        if(m_scrollbar->isMouseOnWidget(pos))
            return -1;
        pos -= m_bordersCached.getOffset();
        const auto size = getInnerSize();
        if(pos.x < 0 || pos.x >= size.x || pos.y < 0 || pos.y >= size.y)
            return -1;
        const auto y = unsigned(pos.y) + m_scrollbar->getValue();
        if(y >= offsets.back())
            return -1;
        return int(std::upper_bound(offsets.begin(), offsets.end(), y) -
                   offsets.begin()) -
            1;
    }
    bool leftMousePressed(tgui::Vector2f pos) override {
        const bool dragging = ListBox::leftMousePressed(pos);
        const int index = Hit(pos);
        holding = index >= 0;
        if(holding)
            Choose(index, bridge.modifiers_ & SDL_KMOD_CTRL,
                   bridge.modifiers_ & SDL_KMOD_SHIFT, false);
        return dragging || holding;
    }
    void leftMouseReleased(tgui::Vector2f pos) override {
        const int row = holding && popup ? Hit(pos) : -1;
        holding = false;
        ListBox::leftMouseReleased(pos);
        if(row >= 0) {
            caret = row;
            Commit();
        }
    }
    void leftMouseButtonNoLongerDown() override {
        holding = false;
        ListBox::leftMouseButtonNoLongerDown();
    }
    void mouseMoved(tgui::Vector2f pos) override {
        ListBox::mouseMoved(pos);
        hover = Hit(pos);
        if(holding && hover >= 0 && hover != caret)
            Choose(hover, bridge.modifiers_ & SDL_KMOD_CTRL, false, false,
                   false, true);
    }
    void mouseNoLongerOnWidget() override {
        hover = -1;
        ListBox::mouseNoLongerOnWidget();
    }
    static bool Navigate(Key key) {
        return key == Key::Up || key == Key::Down || key == Key::PageUp ||
            key == Key::PageDown || key == Key::Home || key == Key::End;
    }
    bool canHandleKeyPress(const tgui::Event::KeyEvent &event) override {
        return Navigate(event.code) || event.code == Key::Space ||
            (multiple && event.control && event.code == Key::A) ||
            (popup && (event.code == Key::Enter || event.code == Key::F4));
    }
    void keyPressed(const tgui::Event::KeyEvent &event) override {
        if(!canHandleKeyPress(event))
            return;
        if(popup &&
           (event.code == Key::Enter || event.code == Key::F4 ||
            (event.alt &&
             (event.code == Key::Up || event.code == Key::Down)))) {
            if(caret >= 0) {
                Commit();
                if(event.code == Key::Enter && bridge.input_)
                    bridge.input_->acceptOnly = true;
            } else
                bridge.DismissPopup();
            return;
        }
        if(!Count())
            return;
        int next = caret;
        const int page =
            std::max(1,
                     int(m_scrollbar->getViewportSize()) /
                         std::max(1, int(offsets.back() / rows.size())));
        switch(event.code) {
            case Key::Home:
                next = 0;
                break;
            case Key::End:
                next = Count() - 1;
                break;
            case Key::Up:
                --next;
                break;
            case Key::Down:
                ++next;
                break;
            case Key::PageUp:
                next -= page;
                break;
            case Key::PageDown:
                next += page;
                break;
            case Key::A:
                selected.clear();
                for(int i = 0; i < Count(); ++i)
                    selected.insert(i);
                caret = std::max(0, caret);
                anchor = 0;
                Commit();
                return;
            default:
                break;
        }
        Choose(std::clamp(next, 0, Count() - 1), event.control, event.shift,
               true, event.code == Key::Space);
    }
    void draw(tgui::BackendRenderTarget &target,
              tgui::RenderStates states) const override {
        target.drawFilledRect(states, getSize(), palette.field);
        target.drawBorders(states, m_bordersCached, getSize(),
                           isFocused() ? palette.focus : palette.border);
        m_scrollbar->draw(target, states);
        TguiDrawingCache::Frame frame(drawing);
        const auto inner = getInnerSize();
        const float width =
            inner.x - (m_scrollbar->isShown() ? m_scrollbar->getSize().x : 0.f);
        if(rows.empty() || width <= 0 || inner.y <= 0)
            return;
        states.transform.translate(m_bordersCached.getOffset());
        target.addClippingLayer(states, { 0, 0, width, inner.y });
        const auto scroll = m_scrollbar->getValue();
        auto i = std::size_t(
            std::upper_bound(offsets.begin(), offsets.end(), scroll) -
            offsets.begin() - 1);
        for(; i < rows.size() && offsets[i] < scroll + inner.y; ++i) {
            const auto &row = rows[i];
            const bool active = selected.count(int(i)) != 0;
            const float height = float(offsets[i + 1] - offsets[i]);
            auto state = states;
            state.transform.translate({ 0, float(offsets[i]) - float(scroll) });
            const auto bg = RowColor(
                row.background,
                active ? Color("#1469be")
                       : (int(i) == hover ? palette.hover : palette.field));
            target.drawFilledRect(state, { width, height }, bg);
            frame.Draw(target, state, { width, height }, i, row.commands);
            if((multiple && int(i) == caret && isFocused()) ||
               (active && row.background >= 0))
                target.drawBorders(state, tgui::Borders{ 1 }, { width, height },
                                   active ? Color::White : palette.focus);
            DrawTextCell(
                target, state, { width, height }, row.text,
                RowColor(row.foreground, active ? Color::White : palette.text),
                m_fontCached, m_textSizeCached);
        }
        target.removeClippingLayer();
    }
};

// The popup lives in the root container so it can extend beyond the edit
// rectangle. Keep only a weak reference back to its owning combo.
struct Combo;
std::weak_ptr<Combo> opened_, editing_;

struct Combo final : tgui::Group {
    struct Arrow final : tgui::Button {
        void draw(tgui::BackendRenderTarget &target,
                  tgui::RenderStates states) const override {
            Button::draw(target, states);
            const auto size = getSize();
            const float half = std::floor(std::min(size.x, size.y) * 0.22f);
            if(half < 1)
                return;
            const float x = std::floor(size.x / 2);
            const float y = std::floor((size.y - half) / 2);
            const auto color = tgui::Vertex::Color(
                isEnabled() ? getSharedRenderer()->getTextColor()
                            : getSharedRenderer()->getBorderColor());
            target.drawTriangle(states, { { x - half, y }, color },
                                { { x, y + half }, color },
                                { { x + half, y }, color });
        }
    };

    struct Editor final : TguiOwnerCaption<tgui::EditBox> {
        std::function<void()> toggle;
        std::function<void(const tgui::Event::KeyEvent &)> navigate;
        std::size_t oldStart = 0, oldEnd = 0;
        void RememberSelection() {
            oldStart = m_selStart;
            oldEnd = m_selEnd;
        }
        int Units(std::size_t index) const {
            int units = 0;
            for(std::size_t i = 0; i < std::min(index, m_text.size()); ++i)
                units += m_text[i] > 0xffff ? 2 : 1;
            return units;
        }
        std::optional<EditSelection> ChangedSelection(int id) const {
            if(isReadOnly() || (m_selStart == oldStart && m_selEnd == oldEnd))
                return {};
            return EditSelection{ id, Units(std::min(m_selStart, m_selEnd)),
                                  Units(std::max(m_selStart, m_selEnd)) };
        }
        bool scrolled(float delta, tgui::Vector2f, bool touch) override {
            if(touch || !isFocused() || !delta)
                return false;
            tgui::Event::KeyEvent event{};
            event.code = delta > 0 ? Key::Up : Key::Down;
            navigate(event);
            return true;
        }
        bool leftMousePressed(tgui::Vector2f pos) override {
            if(isReadOnly()) {
                toggle();
                return false;
            }
            return EditBox::leftMousePressed(pos);
        }
        static bool ToggleKey(const tgui::Event::KeyEvent &event) {
            return event.code == Key::F4 ||
                (event.alt &&
                 (event.code == Key::Up || event.code == Key::Down));
        }
        bool NavigationKey(Key key) const {
            return Rows::Navigate(key) &&
                (isReadOnly() || (key != Key::Home && key != Key::End));
        }
        bool canHandleKeyPress(const tgui::Event::KeyEvent &event) override {
            return ToggleKey(event) || NavigationKey(event.code) ||
                EditBox::canHandleKeyPress(event);
        }
        void keyPressed(const tgui::Event::KeyEvent &event) override {
            if(ToggleKey(event))
                toggle();
            else if(NavigationKey(event.code))
                navigate(event);
            else
                EditBox::keyPressed(event);
        }
    };
    TguiWidgets &bridge;
    std::shared_ptr<Rows> list;
    std::shared_ptr<Editor> edit = std::make_shared<Editor>();
    tgui::Button::Ptr arrow;
    int selected = -1;
    int dropHeight = 0;
    bool selectAfterPick = false;

    Combo(TguiWidgets &bridge_, const MemoryItem &m, const Palette &colors) :
        bridge(bridge_),
        list(std::make_shared<Rows>(bridge_, m.templ.id, colors)) {
        auto *r = edit->getRenderer();
        r->setBorders(1);
        r->setPadding({ 4, 1 });
        r->setBackgroundColor(colors.field);
        r->setTextColor(colors.text);
        r->setBorderColor(colors.border);
        r->setBorderColorFocused(colors.focus);
        r->setCaretColor(colors.text);
        r->setSelectedTextColor(Color::White);
        r->setSelectedTextBackgroundColor("#1469be");
        edit->setReadOnly(!m.Editable());
        add(edit);
        list->popup = (m.style & 3) != win32::CBS_SIMPLE;
        if(list->popup) {
            list->setVisible(false);
            arrow = std::make_shared<Arrow>();
            auto *button = arrow->getRenderer();
            button->setBorders(1);
            button->setTextColor(colors.text);
            button->setTextColorHover(colors.text);
            button->setBorderColor(colors.border);
            button->setBackgroundColor(colors.field);
            button->setBackgroundColorHover(colors.hover);
            arrow->setFocusable(false);
            add(arrow);
        } else {
            list->setFocusable(false);
            add(list);
        }
    }
    void Bind(const std::shared_ptr<Combo> &self) {
        const std::weak_ptr<Combo> weak = self;
        edit->onFocus([weak] {
            if(auto combo = weak.lock()) {
                combo->bridge.editing_ = combo;
                combo->edit->RememberSelection();
            }
        });
        edit->toggle = [weak] {
            if(auto combo = weak.lock())
                combo->Toggle();
        };
        edit->navigate = [weak](const tgui::Event::KeyEvent &event) {
            if(auto combo = weak.lock())
                combo->list->keyPressed(event);
        };
        edit->onTextChange([weak](const tgui::String &text) {
            auto combo = weak.lock();
            if(!combo || !combo->bridge.recording_)
                return;
            auto &ui = combo->bridge;
            ui.Emit(Action::Edit, combo->list->id, 0, text.toStdString());
            ui.input_->caret =
                combo->edit->Units(combo->edit->getCaretPosition());
        });
        if(arrow)
            arrow->onMousePress(edit->toggle);
        list->picked = [weak] {
            if(auto combo = weak.lock()) {
                combo->selectAfterPick = true;
                combo->Hide(true, true);
            }
        };
    }
    void setFocused(bool focused) override {
        Group::setFocused(focused);
        if(focused && !getFocusedChild())
            edit->setFocused(true);
    }
    void Hide(bool restore, bool accepted = false) {
        if(list->popup && list->isVisible()) {
            if(bridge.recording_)
                bridge.popupEvents_.push_back({ list->id, false, accepted });
            list->setVisible(false);
            bridge.opened_.reset();
        }
        if(restore && isEnabled() && isVisible())
            edit->setFocused(true);
    }
    void Toggle() {
        if(!list->popup || !getParent())
            return;
        if(list->isVisible()) {
            Hide(true);
            return;
        }
        if(auto previous = bridge.opened_.lock())
            previous->Hide(false);
        auto *root = getParent();
        while(root->getParent())
            root = root->getParent();
        if(!list->getParent())
            root->add(list);
        list->moveToFront();
        list->setInheritedFont(m_fontCached);
        list->setTextSize(m_textSizeCached);
        PlacePopup();
        list->ResetPopup(selected);
        bridge.opened_ = std::static_pointer_cast<Combo>(shared_from_this());
        list->setVisible(true);
        list->setFocused(true);
        if(bridge.recording_)
            bridge.popupEvents_.push_back({ list->id, true, false });
    }
    void PlacePopup() {
        auto *root = list->getParent();
        if(!root)
            return;
        const auto origin = getAbsolutePosition();
        const auto size = getSize();
        const float space =
            std::max(0.f, root->getSize().y - origin.y - size.y);
        const float wanted = std::min(
            float(dropHeight), std::max(22.f, float(list->offsets.back()) + 2));
        const bool above = space < wanted && origin.y > space;
        const float height =
            std::max(1.f, std::min(wanted, above ? origin.y : space));
        list->setPosition(origin.x,
                          above ? origin.y - height : origin.y + size.y);
        list->setSize(size.x, height);
    }
    void Sync(const MemoryItem &m) {
        const int width = std::max(1, m.pw);
        const int row = std::clamp(m.editHeight, 1, std::max(1, m.ph));
        if(!isVisible() || !isEnabled())
            Hide(false);
        if(arrow) {
            const int button = std::min(width, row);
            setSize(float(width), float(row));
            edit->setSize(float(width - button), float(row));
            arrow->setSize(float(button), float(row));
            arrow->setPosition(float(width - button), 0);
            const int itemHeight = std::clamp(m.itemHeight, 1, 65535);
            dropHeight =
                m.ph >= row + itemHeight + 2 ? m.ph - row : itemHeight * 6 + 2;
        } else {
            edit->setSize(float(width), float(row));
            list->setPosition(0, float(row));
            list->setSize(float(width), float(std::max(0, m.ph - row)));
        }
        selected = m.sel;
        list->Sync(m);
        const bool valid = selected >= 0 && selected < list->Count();
        if(m.Editable()) {
            if(edit->getText() != m.text) {
                edit->setText(m.text);
                Select(m);
            }
        } else {
            const auto *custom = valid && std::size_t(selected) < m.draw.size()
                ? &m.draw[selected]
                : nullptr;
            edit->getRenderer()->setBackgroundColor(RowColor(
                custom ? custom->background : -1, list->palette.field));
            const auto fg =
                RowColor(custom ? custom->foreground : -1, list->palette.text);
            edit->getRenderer()->setTextColor(fg);
            edit->SetCaption(valid ? RowText(m, selected) : std::string{},
                             custom, fg, false);
        }
        if(selectAfterPick && m.Editable())
            edit->selectText();
        selectAfterPick = false;
        if(list->popup && isVisible() && isEnabled() &&
           list->isVisible() != m.dropped)
            Toggle();
        else if(list->popup && list->isVisible())
            PlacePopup();
    }
    void Select(const MemoryItem &m) {
        const auto &text = edit->getText();
        auto index = [&](int limit) {
            std::size_t n = 0;
            for(int units = 0; n < text.size() && (limit < 0 || units < limit);
                ++n)
                units += text[n] > 0xffff ? 2 : 1;
            return n;
        };
        const auto start = index(m.editSelStart), end = index(m.editSelEnd);
        edit->selectText(std::min(start, end),
                         start > end ? start - end : end - start);
    }
};
