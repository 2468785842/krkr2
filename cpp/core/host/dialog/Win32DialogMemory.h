#pragma once

#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"

#include <algorithm>
#include <cmath>
#include <utility>
#include <unordered_map>

namespace krkr::dialog {
    // Shared model for the memory and remote hosts, also used by native
    // adapters to mirror their control state on the engine thread.
    struct MemoryItem {
        DialogItemTemplate templ;
        std::string text;
        bool enabled = true;
        int check = 0;
        std::vector<std::string> list;
        int sel = -1;
        std::vector<int> selected;
        int caret = 0, anchor = -1;
        int itemHeight = 22, editHeight = 22;
        bool dropped = false, popupChanging = false;
        std::vector<int> itemHeights;
        std::vector<long> itemData;
        std::vector<DialogDrawItem> draw;

        bool Multiple() const {
            return templ.type == ItemType::ListBox &&
                (style & (win32::LBS_MULTIPLESEL | win32::LBS_EXTENDEDSEL));
        }
        bool Editable() const {
            return templ.type == ItemType::ComboBox &&
                ((style & 3) == win32::CBS_SIMPLE ||
                 (style & 3) == win32::CBS_DROPDOWN);
        }
        bool Variable() const {
            return (templ.type == ItemType::ListBox &&
                    (style & win32::LBS_OWNERDRAWVARIABLE)) ||
                (templ.type == ItemType::ComboBox &&
                 (style & win32::CBS_OWNERDRAWVARIABLE));
        }
        int OwnerType() const {
            using namespace win32;
            switch(templ.type) {
                case ItemType::Button:
                    return (style & BS_TYPEMASK) == BS_OWNERDRAW ? ODT_BUTTON
                                                                 : 0;
                case ItemType::Static:
                    return (style & SS_TYPEMASK) == SS_OWNERDRAW ? ODT_STATIC
                                                                 : 0;
                case ItemType::ListBox:
                    return style & (LBS_OWNERDRAWFIXED | LBS_OWNERDRAWVARIABLE)
                        ? ODT_LISTBOX
                        : 0;
                case ItemType::ComboBox:
                    return style & (CBS_OWNERDRAWFIXED | CBS_OWNERDRAWVARIABLE)
                        ? ODT_COMBOBOX
                        : 0;
                case ItemType::ListView:
                    return style & LVS_OWNERDRAWFIXED ? ODT_LISTVIEW : 0;
                case ItemType::Tab:
                    return style & TCS_OWNERDRAWFIXED ? ODT_TAB : 0;
                default:
                    return 0;
            }
        }
        std::uint64_t rowsVersion = 0, editVersion = 0;

        bool Selected(int index) const {
            return Multiple()
                ? std::binary_search(selected.begin(), selected.end(), index)
                : sel == index;
        }
        void SetComboText() {
            text =
                sel >= 0 && sel < int(list.size()) ? list[sel] : std::string{};
            editSelStart = editSelEnd = 0;
            ++editVersion;
        }
        void SetSelection(int start, int end, int size) {
            if(start < 0)
                editSelStart = editSelEnd;
            else {
                editSelStart = std::min(start, size);
                editSelEnd = end < 0 ? size : std::min(end, size);
                if(editSelStart > editSelEnd)
                    std::swap(editSelStart, editSelEnd);
            }
        }
        int rangeMin = 0;
        int rangeMax = 100;
        int pos = 0;
        int page = 0;
        int step = 1;
        int topIndex = 0;
        int progressState = 1;
        int ticFreq = 0;
        int editSelStart = 0;
        int editSelEnd = 0;
        int editLimit = -1;
        int style = 0;
        int exStyle = 0;
        int px = 0;
        int py = 0;
        int pw = 0;
        int ph = 0;
        std::vector<std::string> lvColumns;
        std::vector<int> lvWidths;
        std::vector<std::vector<std::string>> lvRows;
        int lvSel = -1;
    };

    class MemoryDialogBackend : public DialogBackend {
    public:
        explicit MemoryDialogBackend(int command = win32::IDOK) :
            simulatedCommand_(command) {}

        bool Create(const DialogTemplate &templ,
                    DialogCallback *callback) override {
            templ_ = templ;
            callback_ = callback;
            baseX_ = 8;
            baseY_ = 16;
            clientW_ = DluToPxX(templ_.cx);
            clientH_ = DluToPxY(templ_.cy);
            left_ = templ_.x;
            top_ = templ_.y;
            items_.clear();
            order_.clear();
            progress_ = progressCanceled_ = false;
            updateLocked_ = false;
            images_.clear();
            icon_ = {};
            progressValue_ = 0;
            InitItems(templ_.items);
            created_ = true;
            closed_ = false;
            result_ = 0;
            dirty_ = true;
            focusId_ = inputFocus_ = 0;
            shown_ = true;
            return true;
        }

        bool
        AppendItems(const std::vector<DialogItemTemplate> &items) override {
            if(!IsValid())
                return false;
            for(const auto &item : items)
                if(Find(item.id))
                    return false;
            InitItems(items);
            dirty_ = true;
            return true;
        }

        void InitItems(const std::vector<DialogItemTemplate> &items) {
            for(const auto &it : items) {
                MemoryItem m;
                m.templ = it;
                m.text = it.text;
                m.style = it.style;
                m.exStyle = it.exStyle;
                m.enabled = !(it.style & win32::WS_DISABLED);
                m.check = 0;
                if(it.type == ItemType::Progress)
                    m.step = 10;
                m.px = DluToPxX(it.x);
                m.py = DluToPxY(it.y);
                m.pw = DluToPxX(it.cx);
                m.ph = DluToPxY(it.cy);
                items_[it.id] = m;
                order_.push_back(it.id);
            }
        }

        int Open(bool modeless) override {
            if(!created_)
                return 0;
            InitializeControls();
            RefreshOwnerDraw();
            if(modeless)
                return 0;
            if(!closed_ && callback_)
                callback_->OnCommand(win32::WM_COMMAND, simulatedCommand_, 0);
            if(!closed_)
                Close(simulatedCommand_);
            return result_;
        }
        void Close(int id) override {
            if(closed_)
                return;
            result_ = id;
            closed_ = true;
        }
        void Show(int cmd) override {
            shown_ = cmd != 0;
            dirty_ = true;
        }
        void Destroy() override {
            callback_ = nullptr;
            created_ = false;
            closed_ = true;
            items_.clear();
            order_.clear();
        }
        bool IsValid() const override { return created_ && !closed_; }
        void Pump() override {}

        void SetWindowPos(int x, int y) override {
            dirty_ = true;
            left_ = x;
            top_ = y;
        }
        void SetWindowSize(int w, int h) override {
            dirty_ = true;
            clientW_ = w;
            clientH_ = h;
        }
        void SetActive() override { activeRequested_ = dirty_ = true; }
        int GetLeft() const override { return left_; }
        int GetTop() const override { return top_; }
        int GetWidth() const override { return clientW_; }
        int GetHeight() const override { return clientH_; }
        DialogRect GetWindowRect() const override {
            return { left_, top_, left_ + clientW_, top_ + clientH_ };
        }
        DialogRect GetClientRect() const override {
            return { 0, 0, clientW_, clientH_ };
        }
        void SetIcon(const DialogImage &image) override {
            icon_ = image;
            dirty_ = true;
        }
        void GetBaseUnits(int &h, int &v) const override {
            h = baseX_;
            v = baseY_;
        }
        DialogRect MapRect(const DialogRect &r) const override {
            return { DluToPxX(r.left), DluToPxY(r.top), DluToPxX(r.right),
                     DluToPxY(r.bottom) };
        }

        std::vector<int> GetSelectedItems(int id) const override {
            const auto *item = Find(id);
            return item && item->Multiple() ? item->selected
                                            : std::vector<int>{};
        }
        std::string GetItemText(int id) const override {
            auto *m = Find(id);
            if(m && m->templ.type == ItemType::ComboBox && !m->Editable() &&
               m->sel >= 0 && static_cast<std::size_t>(m->sel) < m->list.size())
                return m->list[m->sel];
            return m ? m->text : std::string();
        }
        void SetItemText(int id, const std::string &text) override {
            dirty_ = true;
            if(auto *m = Find(id)) {
                if(m->templ.type == ItemType::ComboBox && !m->Editable())
                    return;
                ++m->editVersion;
                m->text = text;
                m->editSelStart = m->editSelEnd = 0;
            }
        }
        int GetItemInt(int id) const override {
            auto *m = Find(id);
            if(!m)
                return 0;
            if(!m->text.empty()) {
                try {
                    return std::stoi(m->text);
                } catch(...) {
                }
            }
            return 0;
        }
        void SetItemInt(int id, int value) override {
            SetItemText(id, std::to_string(value));
        }
        bool GetItemEnabled(int id) const override {
            auto *m = Find(id);
            return m ? m->enabled : false;
        }
        void SetItemEnabled(int id, bool enabled) override {
            dirty_ = true;
            if(auto *m = Find(id)) {
                m->enabled = enabled;
                if(enabled)
                    m->style &= ~win32::WS_DISABLED;
                else
                    m->style |= win32::WS_DISABLED;
            }
        }
        void SetItemFocus(int id) override {
            if(GetItemEnabled(id)) {
                focusId_ = inputFocus_ = id;
                dirty_ = true;
            }
        }
        void SetItemPos(int id, int x, int y) override {
            dirty_ = true;
            if(auto *m = Find(id)) {
                m->px = x;
                m->py = y;
            }
        }
        void SetItemSize(int id, int w, int h) override {
            dirty_ = true;
            if(auto *m = Find(id)) {
                m->pw = w;
                m->ph = h;
            }
        }
        DialogRect GetItemRect(int id) const override {
            auto *m = Find(id);
            if(!m)
                return {};
            return { m->px, m->py, m->px + m->pw, m->py + m->ph };
        }
        void SetItemBitmap(int id, const DialogImage &image) override {
            if(Find(id)) {
                images_[id] = image;
                dirty_ = true;
            }
        }
        void SetItemLong(int id, int index, long value) override {
            dirty_ = true;
            auto *m = Find(id);
            if(!m)
                return;
            if(index == win32::GWL_STYLE) {
                m->style = static_cast<int>(value);
                m->enabled = !(value & win32::WS_DISABLED);
            } else if(index == win32::GWL_EXSTYLE)
                m->exStyle = static_cast<int>(value);
        }
        long GetItemLong(int id, int index) const override {
            auto *m = Find(id);
            if(!m)
                return 0;
            if(index == win32::GWL_STYLE)
                return m->style;
            if(index == win32::GWL_EXSTYLE)
                return m->exStyle;
            return 0;
        }
        std::string GetItemClassName(int id) const override {
            auto *m = Find(id);
            return m ? m->templ.windowClass : std::string();
        }
        bool IsExistentItem(int id) const override {
            return Find(id) != nullptr;
        }
        void LockItemUpdate(int id) override {
            if(Find(id))
                updateLocked_ = true;
        }
        void UnlockItemUpdate() override {
            updateLocked_ = false;
            dirty_ = true;
        }
        void InvalidateRect(const DialogRect &, bool) override {
            dirty_ = true;
        }
        void InvalidateAll(bool) override { dirty_ = true; }

        bool GetScrollInfo(int id, DialogScrollInfo &info) const override {
            auto *m = Find(id);
            if(!m || m->templ.type != ItemType::ScrollBar)
                return false;
            info = { m->pos, m->rangeMin, m->rangeMax, m->page };
            return true;
        }
        bool SetScrollInfo(int id, const DialogScrollInfo &info) override {
            auto *m = Find(id);
            if(!m || m->templ.type != ItemType::ScrollBar)
                return false;
            m->rangeMin = info.min;
            m->rangeMax = std::max(info.min, info.max);
            m->page = static_cast<int>(std::clamp<std::int64_t>(
                info.page, 0, std::int64_t(m->rangeMax) - m->rangeMin + 1));
            m->pos = std::clamp(info.pos, m->rangeMin, MaxPos(*m));
            dirty_ = true;
            return true;
        }

        static int MaxPos(const MemoryItem &m) {
            return m.rangeMax -
                (m.templ.type == ItemType::ScrollBar && m.page > 0 ? m.page - 1
                                                                   : 0);
        }

        // Edit and list offsets in the Win32 API count UTF-16 code units.
        static int Units(const std::string &text) {
            int units = 0;
            for(unsigned char c : text)
                if((c & 0xc0) != 0x80)
                    units += c >= 0xf0 ? 2 : 1;
            return units;
        }
        static std::size_t ByteOffset(const std::string &text, int units) {
            for(std::size_t i = 0; i < text.size(); ++i) {
                unsigned char c = text[i];
                if((c & 0xc0) == 0x80)
                    continue;
                if(units <= 0)
                    return i;
                units -= c >= 0xf0 ? 2 : 1;
            }
            return text.size();
        }

        // Progress and trackbar messages share the same WM_USER offsets.
        long ProgressMessage(MemoryItem &m, unsigned msg, int wp, int lp) {
            const int old = m.pos;
            switch(msg) {
                case win32::PBM_GETPOS:
                    return old;
                case win32::PBM_GETRANGE:
                    return wp ? m.rangeMin : m.rangeMax;
                case win32::PBM_GETSTEP:
                    return m.step;
                case win32::PBM_GETSTATE:
                    return m.progressState;
                case win32::PBM_SETSTEP:
                    return std::exchange(m.step, wp);
                case win32::PBM_SETSTATE:
                    dirty_ = true;
                    return std::exchange(m.progressState, wp);
                case win32::PBM_SETRANGE:
                case win32::PBM_SETRANGE32: {
                    const auto range =
                        (m.rangeMin & 0xffffu) | (unsigned(m.rangeMax) << 16);
                    m.rangeMin = msg == win32::PBM_SETRANGE
                        ? static_cast<std::int16_t>(lp)
                        : wp;
                    m.rangeMax =
                        std::max(m.rangeMin,
                                 msg == win32::PBM_SETRANGE
                                     ? static_cast<std::int16_t>(lp >> 16)
                                     : lp);
                    m.pos = std::clamp(old, m.rangeMin, m.rangeMax);
                    dirty_ = true;
                    return static_cast<std::int32_t>(range);
                }
                case win32::PBM_SETPOS:
                case win32::PBM_DELTAPOS:
                case win32::PBM_STEPIT: {
                    std::int64_t pos = wp;
                    if(msg != win32::PBM_SETPOS)
                        pos = std::int64_t(old) +
                            (msg == win32::PBM_STEPIT ? m.step : wp);
                    m.pos = static_cast<int>(
                        std::clamp<std::int64_t>(pos, m.rangeMin, m.rangeMax));
                    dirty_ = true;
                    return old;
                }
                default:
                    return 0;
            }
        }

        // Measuring and drawing can reenter the host through script code.
        // Suppress recursive paints and still let nested insertions complete.
        void OwnerItem(int msg, DialogDrawItem &item) {
            if(inOwnerCallback_ || !IsValid() || !callback_)
                return;
            struct Reset {
                bool &flag;
                ~Reset() { flag = false; }
            } reset{ inOwnerCallback_ };
            inOwnerCallback_ = true;
            callback_->OnOwnerItem(msg, item);
        }

        void Measure(MemoryItem &item, int index) {
            if(!callback_ || !IsValid())
                return;
            DialogDrawItem draw;
            draw.type = item.OwnerType();
            draw.id = item.templ.id;
            draw.index = index;
            draw.height = item.itemHeight;
            if(index >= 0) {
                draw.text = item.list[index];
                draw.data = item.itemData[index];
            }
            const auto version = item.rowsVersion;
            OwnerItem(win32::WM_MEASUREITEM, draw);
            auto *live = Find(draw.id);
            if(!IsValid() || !live || draw.height < 1 || draw.height > 255)
                return;
            if(index < 0)
                live->itemHeight = draw.height;
            else if(live->rowsVersion == version &&
                    index < int(live->itemHeights.size()))
                live->itemHeights[index] = draw.height;
        }

        void InitializeControls() {
            const auto ids = order_;
            for(int id : ids) {
                auto *m = Find(id);
                if(!IsValid() || !m)
                    return;
                if(m->OwnerType() && !m->Variable() &&
                   (m->templ.type == ItemType::ListBox ||
                    m->templ.type == ItemType::ComboBox ||
                    m->templ.type == ItemType::ListView))
                    Measure(*m, -1);
            }
            if(IsValid() && callback_)
                callback_->OnInit(win32::WM_INITDIALOG, 0, 0);
        }

        // Resolve script drawing once per published update, outside the GPU
        // pass. Work from a copy because a handler may change or close the
        // dialog.
        void RefreshOwnerDraw() {
            const auto ids = order_;
            for(int id : ids) {
                auto *live = Find(id);
                if(!IsValid() || !live || !callback_)
                    return;
                const int type = live->OwnerType();
                if(!type || !(live->style & win32::WS_VISIBLE)) {
                    live->draw.clear();
                    continue;
                }
                const bool single =
                    type == win32::ODT_STATIC || type == win32::ODT_BUTTON;
                const bool view = type == win32::ODT_LISTVIEW;
                const int count = single
                    ? 1
                    : int(view ? live->lvRows.size() : live->list.size());
                const auto version = live->rowsVersion;
                std::vector<DialogDrawItem> rows;
                rows.reserve(count);
                int y = 0;
                for(int i = 0; i < count; ++i) {
                    DialogDrawItem d;
                    d.id = id;
                    d.type = type;
                    d.index = i;
                    d.action = win32::ODA_DRAWENTIRE;
                    d.height = single      ? live->ph
                        : live->Variable() ? live->itemHeights[i]
                                           : live->itemHeight;
                    const int bottom =
                        y + std::clamp(d.height, 0, INT32_MAX - y);
                    d.rect = { 0, y, live->pw, bottom };
                    y = bottom;
                    if(!live->enabled)
                        d.state |= win32::ODS_DISABLED;
                    if(single)
                        d.text = live->text;
                    else if(view) {
                        if(!live->lvRows[i].empty())
                            d.text = live->lvRows[i][0];
                    } else {
                        d.text = live->list[i];
                        d.data = live->itemData[i];
                    }
                    if(!single && (view ? live->lvSel == i : live->Selected(i)))
                        d.state |= win32::ODS_SELECTED;
                    if(inputFocus_ == id &&
                       (single ||
                        (view                   ? live->lvSel
                             : live->Multiple() ? live->caret
                                                : live->sel) == i))
                        d.state |= win32::ODS_FOCUS;
                    OwnerItem(win32::WM_DRAWITEM, d);
                    live = Find(id);
                    if(!IsValid() || !live || !callback_)
                        return;
                    if(live->rowsVersion != version) {
                        rows.clear();
                        break;
                    }
                    rows.push_back(std::move(d));
                }
                live->draw = std::move(rows);
            }
        }
        // LB_* and CB_* index the same row model. A multiselect box keeps
        // its caret and anchor even when the selection becomes empty.
        long ListMessage(MemoryItem &m, unsigned msg, int wp, int lp,
                         const std::string *text) {
            using namespace win32;
            const int count = static_cast<int>(m.list.size());
            const bool valid = wp >= 0 && wp < count;
            const bool multi = m.Multiple();
            int first = wp, last = lp;
            bool select = wp != 0;
            switch(msg) {
                case LB_ADDSTRING:
                case CB_ADDSTRING:
                case LB_INSERTSTRING:
                case CB_INSERTSTRING:
                case TCM_INSERTITEMW: {
                    if(!text)
                        return -1;
                    int at = count;
                    if(msg != LB_ADDSTRING && msg != CB_ADDSTRING && wp >= 0)
                        at = std::min(at, wp);
                    ++m.rowsVersion;
                    m.list.insert(m.list.begin() + at, *text);
                    m.itemData.insert(m.itemData.begin() + at, 0);
                    m.itemHeights.insert(m.itemHeights.begin() + at,
                                         m.itemHeight);
                    for(auto &index : m.selected)
                        if(index >= at)
                            ++index;
                    if(m.sel >= at)
                        ++m.sel;
                    if(msg == TCM_INSERTITEMW && !count)
                        m.sel = 0;
                    dirty_ = true;
                    if(m.Variable())
                        Measure(m, at);
                    return at;
                }
                case LB_DELETESTRING:
                case CB_DELETESTRING:
                case TCM_DELETEITEM: {
                    if(!valid)
                        return msg == TCM_DELETEITEM ? 0 : -1;
                    ++m.rowsVersion;
                    m.list.erase(m.list.begin() + wp);
                    m.itemData.erase(m.itemData.begin() + wp);
                    m.itemHeights.erase(m.itemHeights.begin() + wp);
                    auto &s = m.selected;
                    s.erase(std::remove(s.begin(), s.end(), wp), s.end());
                    for(auto &index : s)
                        if(index > wp)
                            --index;
                    if(m.sel == wp) {
                        m.sel = -1;
                        if(m.Editable())
                            m.SetComboText();
                    } else if(m.sel > wp)
                        --m.sel;
                    m.caret = std::min(m.caret, std::max(0, count - 2));
                    m.anchor = -1;
                    m.topIndex = std::min(m.topIndex, std::max(0, count - 2));
                    dirty_ = true;
                    return msg == TCM_DELETEITEM ? 1 : count - 1;
                }
                case LB_RESETCONTENT:
                case CB_RESETCONTENT:
                case TCM_DELETEALLITEMS:
                    dirty_ = true;
                    ++m.rowsVersion;
                    m.list.clear();
                    m.itemData.clear();
                    m.itemHeights.clear();
                    m.selected.clear();
                    m.sel = m.anchor = -1;
                    m.topIndex = m.caret = 0;
                    if(m.Editable())
                        m.SetComboText();
                    return msg == TCM_DELETEALLITEMS;
                case LB_FINDSTRING:
                case CB_FINDSTRING:
                case LB_SELECTSTRING:
                case CB_SELECTSTRING:
                case LB_FINDSTRINGEXACT:
                case CB_FINDSTRINGEXACT: {
                    if(!text || wp < -1 || wp >= count)
                        return -1;
                    bool exact =
                        msg == LB_FINDSTRINGEXACT || msg == CB_FINDSTRINGEXACT;
                    for(int i = 1; i <= count; ++i) {
                        const int pos = (wp + i) % count;
                        const auto &row = m.list[pos];
                        if(row.size() < text->size() ||
                           (exact && row.size() != text->size()))
                            continue;
                        const auto lower = [](char ch) {
                            return ch >= 'A' && ch <= 'Z' ? ch + 'a' - 'A'
                                                          : int(ch);
                        };
                        if(!std::equal(text->begin(), text->end(), row.begin(),
                                       [&](char a, char b) {
                                           return lower(a) == lower(b);
                                       }))
                            continue;
                        if(msg == LB_SELECTSTRING || msg == CB_SELECTSTRING) {
                            if(multi)
                                return -1;
                            m.sel = m.caret = pos;
                            if(m.Editable())
                                m.SetComboText();
                            dirty_ = true;
                        }
                        return pos;
                    }
                    return -1;
                }
                case LB_SETCURSEL:
                case CB_SETCURSEL:
                case TCM_SETCURSEL: {
                    if(multi)
                        return -1;
                    const int old = m.sel;
                    if(valid || wp == -1) {
                        m.sel = wp;
                        if(valid)
                            m.caret = wp;
                    }
                    if(m.Editable())
                        m.SetComboText();
                    dirty_ = true;
                    if(!valid && wp != -1)
                        return -1;
                    return msg == TCM_SETCURSEL ? old : wp;
                }
                case LB_GETCURSEL:
                case CB_GETCURSEL:
                case TCM_GETCURSEL:
                    return multi ? m.caret : m.sel;
                case LB_GETCOUNT:
                case CB_GETCOUNT:
                case TCM_GETITEMCOUNT:
                    return count;
                case LB_GETTEXTLEN:
                case CB_GETLBTEXTLEN:
                    return valid ? Units(m.list[wp]) : -1;
                case LB_GETITEMDATA:
                case CB_GETITEMDATA:
                    return valid ? m.itemData[wp] : -1;
                case LB_SETITEMDATA:
                case CB_SETITEMDATA:
                    if(!valid)
                        return -1;
                    m.itemData[wp] = lp;
                    dirty_ = true;
                    return 1;
                case LB_GETITEMHEIGHT:
                case CB_GETITEMHEIGHT:
                case LB_SETITEMHEIGHT:
                case CB_SETITEMHEIGHT: {
                    const bool edit =
                        (msg == CB_GETITEMHEIGHT || msg == CB_SETITEMHEIGHT) &&
                        wp == -1;
                    if(m.Variable() && !valid)
                        return -1;
                    int &height = edit ? m.editHeight
                        : m.Variable() ? m.itemHeights[wp]
                                       : m.itemHeight;
                    if(msg == LB_GETITEMHEIGHT || msg == CB_GETITEMHEIGHT)
                        return height;
                    if(!(lp & 0xffff))
                        return -1;
                    height = lp & 0xffff;
                    dirty_ = true;
                    return 0;
                }
                case CB_GETDROPPEDSTATE:
                    return m.dropped;
                case CB_SHOWDROPDOWN:
                    SetPopup(m.templ.id, wp != 0);
                    return 1;
                case CB_GETEDITSEL:
                    if(!m.Editable())
                        return -1;
                    return static_cast<std::int32_t>(
                        (m.editSelStart & 0xffffu) |
                        (unsigned(m.editSelEnd) << 16));
                case CB_SETEDITSEL:
                    if(!m.Editable())
                        return -1;
                    m.SetSelection(static_cast<std::int16_t>(lp),
                                   static_cast<std::int16_t>(lp >> 16),
                                   Units(m.text));
                    dirty_ = true;
                    return 1;
                case CB_LIMITTEXT:
                    if(!m.Editable())
                        return -1;
                    m.editLimit = wp;
                    dirty_ = true;
                    return 1;
                case LB_GETSEL:
                    return valid ? m.Selected(wp) : -1;
                case LB_GETSELCOUNT:
                    return multi ? int(m.selected.size()) : -1;
                case LB_GETSELITEMS:
                    return multi && wp >= 0 && !lp && !text
                        ? std::min(wp, int(m.selected.size()))
                        : -1;
                case LB_GETCARETINDEX:
                    return m.caret;
                case LB_GETANCHORINDEX:
                    return m.anchor;
                case LB_SETANCHORINDEX:
                    if(wp >= count)
                        return -1;
                    m.anchor = wp;
                    dirty_ = true;
                    return 0;
                case LB_SETCARETINDEX:
                    if((!multi && m.sel != -1) || wp >= std::max(count, 1))
                        return -1;
                    m.caret = wp;
                    dirty_ = true;
                    return 0;
                case LB_SETTOPINDEX:
                case CB_SETTOPINDEX:
                    if(!valid)
                        return -1;
                    m.topIndex = wp;
                    dirty_ = true;
                    return 0;
                case LB_GETTOPINDEX:
                case CB_GETTOPINDEX:
                    return m.topIndex;
                case LB_SETSEL:
                    if(!multi || lp >= count)
                        return -1;
                    if(lp == -1) {
                        first = 0;
                        last = count - 1;
                    } else {
                        first = lp;
                        if(select && lp >= 0)
                            m.anchor = m.caret = lp;
                    }
                    break;
                case LB_SELITEMRANGE:
                    first = lp & 0xffff;
                    last = (unsigned(lp) >> 16);
                    break;
                case LB_SELITEMRANGEEX:
                    select = first < last;
                    break;
                default:
                    return 0;
            }
            if(!multi)
                return -1;
            if(last < first)
                std::swap(first, last);
            first = std::max(0, first);
            last = std::min(last, count - 1);
            if(last >= first) {
                auto &s = m.selected;
                auto start = std::lower_bound(s.begin(), s.end(), first);
                auto end = std::upper_bound(start, s.end(), last);
                start = s.erase(start, end);
                if(select) {
                    auto pos = s.insert(start, last - first + 1, 0);
                    for(int i = first; i <= last; ++i)
                        *pos++ = i;
                }
                dirty_ = true;
            }
            return 0;
        }
        long SendItemMessage(int id, unsigned msg, std::uintptr_t wparam,
                             std::uintptr_t lparam,
                             const std::string *text = nullptr) override {
            auto *m = Find(id);
            if(!m)
                return 0;
            const int wp = static_cast<int>(wparam),
                      lp = static_cast<int>(lparam);
            if(msg == win32::LB_GETSELITEMS && (wparam > INT32_MAX || lparam))
                return -1;
            if(m->templ.type == ItemType::Progress && msg >= 1024)
                return ProgressMessage(*m, msg, wp, lp);
            if((m->templ.type == ItemType::ListBox &&
                msg >= win32::LB_ADDSTRING &&
                msg <= win32::LB_FINDSTRINGEXACT) ||
               (m->templ.type == ItemType::ComboBox &&
                msg >= win32::CB_GETEDITSEL && msg <= win32::CB_SETTOPINDEX))
                return ListMessage(*m, msg, wp, lp, text);
            switch(msg) {
                case win32::WM_GETTEXTLENGTH:
                    return Units(GetItemText(id));
                case win32::WM_SETTEXT:
                    if(m->templ.type == ItemType::ComboBox && !m->Editable())
                        return -1;
                    if(!text)
                        return 0;
                    SetItemText(id, *text);
                    return 1;
                case win32::BM_CLICK:
                    if(m->templ.type == ItemType::Button)
                        DispatchInput(Action::Click, id);
                    else
                        DispatchInput(Action::Check, id,
                                      m->templ.type == ItemType::Radio ||
                                          !m->check);
                    return 0;
                case win32::BM_SETCHECK:
                    dirty_ = true;
                    SetCheckInternal(id, wp);
                    return 0;
                case win32::BM_GETCHECK:
                case win32::BM_GETSTATE:
                    return m->check;
                case win32::EM_GETSEL:
                    if(m->editSelStart > 65535 || m->editSelEnd > 65535)
                        return -1;
                    return static_cast<std::int32_t>(
                        m->editSelStart | (unsigned(m->editSelEnd) << 16));
                case win32::EM_SETSEL: {
                    m->SetSelection(wp, lp, Units(m->text));
                    dirty_ = true;
                    return 0;
                }
                case win32::EM_SETREADONLY:
                    if(wp)
                        m->style |= win32::ES_READONLY;
                    else
                        m->style &= ~win32::ES_READONLY;
                    dirty_ = true;
                    return 1;
                case win32::EM_LIMITTEXT:
                    dirty_ = true;
                    m->editLimit = wp;
                    return 0;
                case win32::EM_GETLIMITTEXT:
                    return m->editLimit;
                case win32::EM_REPLACESEL:
                    if(text) {
                        auto start = ByteOffset(m->text, m->editSelStart);
                        auto end = ByteOffset(m->text, m->editSelEnd);
                        m->text.replace(start, end - start, *text);
                        m->editSelStart = m->editSelEnd =
                            Units(m->text.substr(0, start + text->size()));
                        dirty_ = true;
                    }
                    return 0;
                case win32::TCM_INSERTITEMW:
                case win32::TCM_DELETEITEM:
                case win32::TCM_DELETEALLITEMS:
                case win32::TCM_SETCURSEL:
                case win32::TCM_GETCURSEL:
                case win32::TCM_GETITEMCOUNT:
                    return ListMessage(*m, msg, wp, lp, text);
                case win32::SBM_GETPOS:
                case win32::TBM_GETPOS:
                    return m->pos;
                case win32::SBM_SETPOS: {
                    const int old = m->pos;
                    if(!SetScrollInfo(
                           id, { wp, m->rangeMin, m->rangeMax, m->page }))
                        return 0;
                    return old;
                }
                case win32::SBM_SETRANGE:
                case win32::SBM_SETRANGEREDRAW:
                    SetScrollInfo(id, { m->pos, wp, lp, m->page });
                    return 0;
                case win32::TBM_SETPOS:
                    if(m->templ.type != ItemType::TrackBar)
                        return 0;
                    dirty_ = true;
                    m->pos = std::clamp(lp, m->rangeMin, m->rangeMax);
                    return 0;
                case win32::TBM_GETRANGEMIN:
                    return m->rangeMin;
                case win32::TBM_GETRANGEMAX:
                    return m->rangeMax;
                case win32::TBM_SETRANGE:
                case win32::TBM_SETRANGEMIN:
                case win32::TBM_SETRANGEMAX:
                    if(m->templ.type != ItemType::TrackBar)
                        return 0;
                    if(msg == win32::TBM_SETRANGE) {
                        m->rangeMin = static_cast<std::int16_t>(lp);
                        m->rangeMax = static_cast<std::int16_t>(lp >> 16);
                    } else if(msg == win32::TBM_SETRANGEMIN)
                        m->rangeMin = lp;
                    else
                        m->rangeMax = lp;
                    m->rangeMax = std::max(m->rangeMin, m->rangeMax);
                    m->pos = std::clamp(m->pos, m->rangeMin, m->rangeMax);
                    dirty_ = true;
                    return 0;
                case win32::TBM_SETTICFREQ:
                    m->ticFreq = wp;
                    return 0;
                case win32::TBM_GETLINESIZE:
                    return m->step;
                case win32::TBM_SETLINESIZE:
                    return std::exchange(m->step, lp);
                case win32::TBM_GETPAGESIZE:
                    return m->page;
                case win32::TBM_SETPAGESIZE:
                    if(m->templ.type != ItemType::TrackBar)
                        return 0;
                    return std::exchange(m->page, lp);
                case win32::LVM_DELETEALLITEMS:
                    ++m->rowsVersion;
                    m->lvRows.clear();
                    m->lvSel = -1;
                    dirty_ = true;
                    return 1;
                case win32::LVM_DELETECOLUMN:
                    if(wparam >= m->lvColumns.size())
                        return 0;
                    m->lvColumns.erase(m->lvColumns.begin() + wp);
                    m->lvWidths.erase(m->lvWidths.begin() + wp);
                    dirty_ = true;
                    return 1;
                case win32::LVM_INSERTCOLUMNW: {
                    if(!text || wp < 0)
                        return -1;
                    const int at = std::min(wp, int(m->lvColumns.size()));
                    m->lvColumns.insert(m->lvColumns.begin() + at, *text);
                    m->lvWidths.insert(m->lvWidths.begin() + at, 100);
                    dirty_ = true;
                    return at;
                }
                case win32::LVM_SETCOLUMNWIDTH:
                    if(wparam >= m->lvWidths.size())
                        return 0;
                    m->lvWidths[wp] = lp;
                    dirty_ = true;
                    return 1;
                case win32::LVM_GETCOLUMNWIDTH:
                    return wparam < m->lvWidths.size() ? m->lvWidths[wp] : 0;
                case win32::LVM_INSERTITEMW: {
                    if(!text || wp < 0)
                        return -1;
                    const int at = std::min(wp, int(m->lvRows.size()));
                    ++m->rowsVersion;
                    m->lvRows.insert(m->lvRows.begin() + at,
                                     std::vector<std::string>{ *text });
                    if(m->lvSel >= at)
                        ++m->lvSel;
                    dirty_ = true;
                    return at;
                }
                case win32::LVM_SETITEMTEXTW:
                    if(!text || wparam >= m->lvRows.size())
                        return 0;
                    m->lvRows[wp][0] = *text;
                    dirty_ = true;
                    return 1;
                case win32::LVM_GETITEMCOUNT:
                    return static_cast<long>(m->lvRows.size());
                case win32::LVM_DELETEITEM:
                    if(wparam >= m->lvRows.size())
                        return 0;
                    ++m->rowsVersion;
                    m->lvRows.erase(m->lvRows.begin() + wp);
                    if(m->lvSel == wp)
                        m->lvSel = -1;
                    else if(m->lvSel > wp)
                        --m->lvSel;
                    dirty_ = true;
                    return 1;
                case win32::LVM_GETSELECTIONMARK:
                    return m->lvSel;
                case win32::LVM_SETSELECTIONMARK:
                    if(lp != -1 && lparam >= m->lvRows.size())
                        return -1;
                    dirty_ = true;
                    return std::exchange(m->lvSel, lp);
                case win32::LVM_GETSELECTEDCOUNT:
                    return m->lvSel >= 0;
                case win32::LVM_GETITEMSTATE:
                    return m->lvSel >= 0 && wp == m->lvSel
                        ? (lp & (win32::LVIS_FOCUSED | win32::LVIS_SELECTED))
                        : 0;
                case win32::LVM_GETNEXTITEM:
                    if(lp & (win32::LVNI_SELECTED | win32::LVNI_FOCUSED))
                        return m->lvSel > wp ? m->lvSel : -1;
                    return wp >= -1 && wp < int(m->lvRows.size()) - 1 ? wp + 1
                                                                      : -1;
                default:
                    return 0;
            }
        }

        bool OpenProgress(const std::string &, int id, bool, bool,
                          bool activate) override {
            auto *m = Find(id);
            if(!m || m->templ.type != ItemType::Progress)
                return false;
            progressId_ = id;
            progress_ = true;
            progressCanceled_ = false;
            m->rangeMin = 0;
            m->rangeMax = 100;
            m->style |= win32::WS_VISIBLE;
            SetProgressValue(0);
            if(activate)
                SetActive();
            return true;
        }
        void CloseProgress() override {
            if(progress_)
                if(auto *m = Find(progressId_))
                    m->style &= ~win32::WS_VISIBLE;
            progress_ = false;
            dirty_ = true;
        }
        void SetProgressValue(double value) override {
            progressValue_ =
                std::isfinite(value) ? std::clamp(value, 0., 100.) : 0.;
            if(progress_)
                if(auto *m = Find(progressId_)) {
                    m->pos = static_cast<int>(progressValue_);
                    dirty_ = true;
                }
        }
        double GetProgressValue() const override { return progressValue_; }
        void SetProgressCanceled(bool b) override { progressCanceled_ = b; }
        bool GetProgressCanceled() const override { return progressCanceled_; }
        bool IsProgress() const override { return progress_; }

        // A host can supply typed input only. Never forward a client-provided
        // Win32 message, code or lparam. A callback can destroy this instance
        // or reopen the same TJS object, so don't retain item pointers across
        // it.
        enum class Action {
            Click,
            Edit,
            Check,
            Select,
            Browse,
            Scroll,
            Cancel
        };
        bool Command(int id, int code) {
            return IsValid() && callback_ &&
                callback_->OnCommand(win32::WM_COMMAND,
                                     (id & 0xffff) | (code << 16), id);
        }

        // Focus changes run before the input notification. A focus handler
        // can close the dialog, disable a control or rebuild its entire list.
        MemoryItem *FocusInput(int id) {
            auto *item = Find(id);
            if(!IsValid() || !shown_ || progress_ || !item || !item->enabled ||
               !(item->style & win32::WS_VISIBLE))
                return nullptr;
            if(inputFocus_ == id)
                return item;
            const auto version = item->rowsVersion;
            const int previous = std::exchange(inputFocus_, id);
            dirty_ = true;
            if(auto *old = Find(previous); previous && old) {
                if(old->templ.type == ItemType::ListBox &&
                   (old->style & win32::LBS_NOTIFY))
                    Command(previous, win32::LBN_KILLFOCUS);
                else if(old->templ.type == ItemType::ComboBox) {
                    if(old->dropped)
                        SetPopup(previous, false);
                    else if((old->style & 3) != win32::CBS_SIMPLE)
                        Command(previous, win32::CBN_SELENDCANCEL);
                    Command(previous, win32::CBN_KILLFOCUS);
                }
            }
            item = Find(id);
            if(!IsValid() || !item || inputFocus_ != id)
                return nullptr;
            if(item->templ.type == ItemType::ListBox &&
               (item->style & win32::LBS_NOTIFY))
                Command(id, win32::LBN_SETFOCUS);
            else if(item->templ.type == ItemType::ComboBox)
                Command(id, win32::CBN_SETFOCUS);
            item = Find(id);
            return IsValid() && item && item->enabled &&
                    (item->style & win32::WS_VISIBLE) &&
                    item->rowsVersion == version && inputFocus_ == id
                ? item
                : nullptr;
        }

        bool SelectText(int id, int start, int end) {
            auto *item = Find(id);
            if(!IsValid() || progress_ || !shown_ || !item || !item->enabled ||
               !(item->style & win32::WS_VISIBLE) ||
               (!item->Editable() && item->templ.type != ItemType::Edit) ||
               start < 0 || start > end || end > Units(item->text))
                return false;
            item = FocusInput(id);
            if(!item || end > Units(item->text))
                return false;
            item->editSelStart = start;
            item->editSelEnd = end;
            dirty_ = true;
            return true;
        }

        // USER32 reports the previous dropped state while notifying the
        // parent, then commits the change before sending CBN_CLOSEUP.
        bool SetPopup(int id, bool open, bool user = false,
                      bool accept = false) {
            auto *item = Find(id);
            if(!IsValid() || !item || item->templ.type != ItemType::ComboBox ||
               (item->style & 3) == win32::CBS_SIMPLE || item->popupChanging ||
               (user &&
                (progress_ || !shown_ || !item->enabled ||
                 !(item->style & win32::WS_VISIBLE))))
                return false;
            if(user && open) {
                item = FocusInput(id);
                if(!item)
                    return false;
            }
            if(item->dropped == open)
                return !user;
            if(open) {
                const auto previous = std::find_if(
                    items_.begin(), items_.end(),
                    [](const auto &it) { return it.second.dropped; });
                if(previous != items_.end() &&
                   !SetPopup(previous->first, false))
                    return false;
                item = Find(id);
                if(!IsValid() || !item || item->dropped)
                    return true;
            }
            item->popupChanging = true;
            Command(id,
                    open         ? win32::CBN_DROPDOWN
                        : accept ? win32::CBN_SELENDOK
                                 : win32::CBN_SELENDCANCEL);
            item = Find(id);
            if(!IsValid() || !item)
                return true;
            item->popupChanging = false;
            item->dropped = open;
            dirty_ = true;
            if(!open)
                Command(id, win32::CBN_CLOSEUP);
            return true;
        }

        bool DispatchInput(Action action, int id = 0, int value = 0,
                           const std::string &text = {}, int caret = -1,
                           const std::vector<int> *selection = nullptr,
                           int anchor = -1) {
            if(!IsValid() || !callback_)
                return false;
            if(progress_) {
                if(action == Action::Cancel ||
                   (action == Action::Click && id == win32::IDCANCEL)) {
                    SetProgressCanceled(true);
                    return true;
                }
                return false;
            }
            if(action == Action::Cancel) {
                if(!callback_->OnCommand(win32::WM_COMMAND, win32::IDCANCEL,
                                         0) &&
                   IsValid())
                    Close(win32::IDCANCEL);
                return true;
            }
            auto *item = Find(id);
            if(!shown_ || !item || !item->enabled ||
               !(item->style & win32::WS_VISIBLE))
                return false;
            const auto type = item->templ.type;
            long code = win32::BN_CLICKED;
            switch(action) {
                case Action::Click:
                    if(type != ItemType::Button &&
                       !(type == ItemType::Static &&
                         (item->style & win32::SS_NOTIFY)))
                        return false;
                    if(!FocusInput(id))
                        return true;
                    break;
                case Action::Edit: {
                    if(!item->Editable() &&
                       (type != ItemType::Edit ||
                        (item->style & win32::ES_READONLY)))
                        return false;
                    const int units = Units(text);
                    if((item->editLimit > 0 && units > item->editLimit) ||
                       caret < -1 || caret > units)
                        return false;
                    item = FocusInput(id);
                    if(!item)
                        return true;
                    item->text = text;
                    item->editSelEnd = item->editSelStart =
                        caret < 0 ? units : caret;
                    if(item->Editable()) {
                        dirty_ = true;
                        const auto version = ++item->editVersion;
                        Command(id, win32::CBN_EDITUPDATE);
                        Command(id, win32::CBN_EDITCHANGE);
                        // USER32 leaves the old list selection visible during
                        // both callbacks.
                        if(auto *live = Find(id);
                           IsValid() && live && live->editVersion == version)
                            live->sel = -1;
                        return true;
                    }
                    code = win32::EN_CHANGE;
                } break;
                case Action::Check:
                    if((type != ItemType::CheckBox &&
                        type != ItemType::Radio) ||
                       (value != 0 && value != 1))
                        return false;
                    item = FocusInput(id);
                    if(!item)
                        return true;
                    if((item->style & win32::BS_TYPEMASK) ==
                           win32::BS_AUTOCHECKBOX ||
                       (item->style & win32::BS_TYPEMASK) ==
                           win32::BS_AUTORADIOBUTTON)
                        SetCheckInternal(id,
                                         type == ItemType::Radio ? 1 : value);
                    break;
                case Action::Browse:
                    if(!item->dropped || type != ItemType::ComboBox ||
                       value < 0)
                        return false;
                    [[fallthrough]];
                case Action::Select:
                    if(type == ItemType::Tab || type == ItemType::ListView) {
                        const int count = static_cast<int>(
                            type == ItemType::Tab ? item->list.size()
                                                  : item->lvRows.size());
                        if(value < -1 || value >= count)
                            return false;
                        item = FocusInput(id);
                        if(!item)
                            return true;
                        auto &selected =
                            type == ItemType::Tab ? item->sel : item->lvSel;
                        if(selected == value)
                            return true;
                        dirty_ = true;
                        if(type == ItemType::Tab) {
                            if(callback_->OnNotify(id, id,
                                                   win32::TCN_SELCHANGING, 0))
                                return true;
                            item = Find(id);
                            if(!IsValid() || !item || !callback_ ||
                               value >= int(item->list.size()))
                                return true;
                            item->sel = value;
                            callback_->OnNotify(id, id, win32::TCN_SELCHANGE,
                                                0);
                        } else {
                            selected = value;
                            callback_->OnNotify(id, id, win32::LVN_ITEMCHANGED,
                                                0);
                        }
                        return true;
                    }
                    if((type != ItemType::ComboBox &&
                        type != ItemType::ListBox) ||
                       value < -1 ||
                       value >= static_cast<int>(item->list.size()))
                        return false;
                    if(item->Multiple()) {
                        if(!selection || value < 0 || anchor < -1 ||
                           anchor >= int(item->list.size()) ||
                           selection->size() > item->list.size())
                            return false;
                        auto rows = *selection;
                        std::sort(rows.begin(), rows.end());
                        if(!rows.empty() &&
                           (rows.front() < 0 ||
                            rows.back() >= int(item->list.size()) ||
                            std::adjacent_find(rows.begin(), rows.end()) !=
                                rows.end()))
                            return false;
                        item = FocusInput(id);
                        if(!item)
                            return true;
                        item->selected = std::move(rows);
                        item->caret = value;
                        item->anchor = anchor;
                    } else {
                        if(selection)
                            return false;
                        item = FocusInput(id);
                        if(!item)
                            return true;
                        item->sel = value;
                        item->caret = value;
                    }
                    dirty_ = true;
                    if(type == ItemType::ComboBox) {
                        const auto version = ++item->editVersion;
                        if(action != Action::Browse) {
                            if(item->dropped)
                                SetPopup(id, false, false, true);
                            else
                                Command(id, win32::CBN_SELENDOK);
                        }
                        Command(id, win32::CBN_SELCHANGE);
                        if(auto *live = Find(id); IsValid() && live &&
                           live->Editable() && live->editVersion == version) {
                            live->SetComboText();
                            live->editSelEnd = Units(live->text);
                        }
                        return true;
                    }
                    if(!(item->style & win32::LBS_NOTIFY))
                        return true;
                    code = win32::LBN_SELCHANGE;
                    break;
                case Action::Scroll: {
                    if((type != ItemType::ScrollBar &&
                        type != ItemType::TrackBar) ||
                       value < item->rangeMin || value > MaxPos(*item))
                        return false;
                    item = FocusInput(id);
                    if(!item)
                        return true;
                    item->pos = value;
                    dirty_ = true;
                    const auto wp = ((unsigned(value) & 0xffffu) << 16) |
                        win32::SB_THUMBTRACK;
                    // SBS_VERT is bit 0 for scrollbars, TBS_VERT bit 1.
                    if(item->style &
                       (type == ItemType::ScrollBar ? 1 : win32::TBS_VERT))
                        callback_->OnVScroll(win32::WM_VSCROLL, wp, id);
                    else
                        callback_->OnHScroll(win32::WM_HSCROLL, wp, id);
                    return true;
                }
                default:
                    return false;
            }
            dirty_ = true;
            const bool handled = Command(id, int(code));
            if(!handled && IsValid() && action == Action::Click &&
               (id == win32::IDOK || id == win32::IDCANCEL))
                Close(id);
            return true;
        }

        bool DispatchResize(int w, int h) {
            if(!IsValid() || !callback_ || !shown_ || w <= 0 || w > 65535 ||
               h <= 0 || h > 65535)
                return false;
            MemoryDialogBackend::SetWindowSize(w, h);
            if(!progress_)
                callback_->OnSize(win32::WM_SIZE, 0, w | (unsigned(h) << 16));
            return true;
        }

    protected:
        int DluToPxX(int dlu) const { return (dlu * baseX_ + 2) / 4; }
        int DluToPxY(int dlu) const { return (dlu * baseY_ + 4) / 8; }
        MemoryItem *Find(int id) {
            auto it = items_.find(id);
            return it == items_.end() ? nullptr : &it->second;
        }
        const MemoryItem *Find(int id) const {
            auto it = items_.find(id);
            return it == items_.end() ? nullptr : &it->second;
        }
        void SetCheckInternal(int id, int state) {
            auto *m = Find(id);
            if(!m)
                return;
            m->check = state ? 1 : 0;
            if(!state || m->templ.type != ItemType::Radio)
                return;
            // WS_GROUP boundaries apply across intervening labels and edits.
            auto first = std::find(order_.begin(), order_.end(), id);
            if(first == order_.end())
                return;
            while(first != order_.begin() &&
                  !(Find(*first)->style & win32::WS_GROUP))
                --first;
            for(auto i = first; i != order_.end(); ++i) {
                auto *other = Find(*i);
                if(i != first && (other->style & win32::WS_GROUP))
                    break;
                if(*i != id && other->templ.type == ItemType::Radio)
                    other->check = 0;
            }
        }

        bool inOwnerCallback_ = false;
        int inputFocus_ = 0;
        DialogTemplate templ_;
        DialogCallback *callback_ = nullptr;
        std::unordered_map<int, MemoryItem> items_;
        std::vector<int> order_;
        int baseX_ = 8;
        int baseY_ = 16;
        int clientW_ = 200;
        int clientH_ = 200;
        int left_ = 0;
        int top_ = 0;
        int result_ = 0;
        int simulatedCommand_;
        int focusId_ = 0;
        bool dirty_ = false;
        std::unordered_map<int, DialogImage> images_;
        DialogImage icon_;
        bool activeRequested_ = false;
        bool shown_ = true;
        bool created_ = false;
        bool closed_ = false;
        bool updateLocked_ = false;
        int progressId_ = 0;
        bool progress_ = false;
        double progressValue_ = 0;
        bool progressCanceled_ = false;
    };

} // namespace krkr::dialog
