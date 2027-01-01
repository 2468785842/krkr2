#pragma once

#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"

#include <algorithm>
#include <unordered_map>

namespace krkr::dialog {
    // Headless/state-only backend.  Used when modal dialogs are suppressed
    // (headless control host) so TJS onInit/onCommand/close still run and
    // item results are meaningful.
    // ------------------------------------------------------------------
    struct MemoryItem {
        DialogItemTemplate templ;
        std::string text;
        int intValue = 0;
        bool enabled = true;
        int check = 0;
        std::vector<std::string> list;
        int sel = -1;
        int rangeMin = 0;
        int rangeMax = 100;
        int pos = 0;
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
        std::vector<std::vector<std::string>> lvRows;
        int lvSel = -1;
    };

    class MemoryDialogBackend : public DialogBackend {
    public:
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
            for(const auto &it : templ_.items) {
                MemoryItem m;
                m.templ = it;
                m.text = it.text;
                m.style = it.style;
                m.exStyle = it.exStyle;
                m.enabled = !(it.style & win32::WS_DISABLED);
                m.check = 0;
                m.px = DluToPxX(it.x);
                m.py = DluToPxY(it.y);
                m.pw = DluToPxX(it.cx);
                m.ph = DluToPxY(it.cy);
                items_[it.id] = m;
                order_.push_back(it.id);
            }
            // Start each contiguous group with a selection, as in GTK.
            bool inRadio = false;
            for(const auto &it : templ_.items) {
                if(it.type == ItemType::Radio) {
                    if(!inRadio || (it.style & win32::WS_GROUP)) {
                        if(auto p = Find(it.id))
                            p->check = 1;
                    }
                    inRadio = true;
                } else {
                    inRadio = false;
                }
            }
            created_ = true;
            closed_ = false;
            result_ = 0;
            return true;
        }

        int Open(bool modeless) override {
            if(!created_)
                return 0;
            if(callback_)
                callback_->OnInit(win32::WM_INITDIALOG, 0, 0);
            if(modeless)
                return 0;
            if(!closed_ && callback_)
                callback_->OnCommand(win32::WM_COMMAND, win32::IDOK, 0);
            if(!closed_)
                Close(win32::IDOK);
            return result_;
        }
        void Close(int id) override {
            result_ = id;
            closed_ = true;
        }
        void Show(int) override {}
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
            left_ = x;
            top_ = y;
        }
        void SetWindowSize(int w, int h) override {
            clientW_ = w;
            clientH_ = h;
        }
        void SetActive() override {}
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
        void SetIcon(const DialogImage &) override {}
        void GetBaseUnits(int &h, int &v) const override {
            h = baseX_;
            v = baseY_;
        }
        DialogRect MapRect(const DialogRect &r) const override {
            return { DluToPxX(r.left), DluToPxY(r.top), DluToPxX(r.right),
                     DluToPxY(r.bottom) };
        }

        std::string GetItemText(int id) const override {
            auto *m = Find(id);
            return m ? m->text : std::string();
        }
        void SetItemText(int id, const std::string &text) override {
            if(auto *m = Find(id))
                m->text = text;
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
            return m->intValue;
        }
        void SetItemInt(int id, int value) override {
            if(auto *m = Find(id)) {
                m->intValue = value;
                m->text = std::to_string(value);
            }
        }
        bool GetItemEnabled(int id) const override {
            auto *m = Find(id);
            return m ? m->enabled : false;
        }
        void SetItemEnabled(int id, bool enabled) override {
            if(auto *m = Find(id)) {
                m->enabled = enabled;
                if(enabled)
                    m->style &= ~win32::WS_DISABLED;
                else
                    m->style |= win32::WS_DISABLED;
            }
        }
        void SetItemFocus(int) override {}
        void SetItemPos(int id, int x, int y) override {
            if(auto *m = Find(id)) {
                m->px = x;
                m->py = y;
            }
        }
        void SetItemSize(int id, int w, int h) override {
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
        void SetItemBitmap(int, const DialogImage &) override {}
        void SetItemLong(int id, int index, long value) override {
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
        void LockItemUpdate(int) override {}
        void UnlockItemUpdate() override {}
        void InvalidateRect(const DialogRect &, bool) override {}
        void InvalidateAll(bool) override {}

        long SendItemMessage(int id, unsigned msg, std::uintptr_t wparam,
                             std::uintptr_t lparam,
                             const std::string *text = nullptr) override {
            auto *m = Find(id);
            if(!m)
                return 0;
            switch(msg) {
                case win32::WM_SETTEXT:
                    if(!text)
                        return 0;
                    SetItemText(id, *text);
                    return 1;
                case win32::BM_SETCHECK:
                    SetCheckInternal(id, static_cast<int>(wparam));
                    return 0;
                case win32::BM_GETCHECK:
                    return m->check;
                case win32::BM_GETSTATE:
                    return m->check ? win32::BST_CHECKED : 0;
                case win32::EM_SETSEL:
                    m->editSelStart = static_cast<int>(wparam);
                    m->editSelEnd = static_cast<int>(lparam);
                    return 0;
                case win32::EM_LIMITTEXT:
                    m->editLimit = static_cast<int>(wparam);
                    return 0;
                case win32::EM_GETLIMITTEXT:
                    return m->editLimit;
                case win32::EM_REPLACESEL:
                    if(text)
                        m->text = *text;
                    return 0;
                case win32::LB_ADDSTRING:
                case win32::CB_ADDSTRING:
                    m->list.push_back(text ? *text : std::string());
                    return static_cast<long>(m->list.size() - 1);
                case win32::LB_INSERTSTRING:
                case win32::CB_INSERTSTRING: {
                    const int at = wparam >= m->list.size()
                        ? static_cast<int>(m->list.size())
                        : static_cast<int>(wparam);
                    m->list.insert(m->list.begin() + at,
                                   text ? *text : std::string());
                    return at;
                }
                case win32::LB_DELETESTRING:
                case win32::CB_DELETESTRING:
                    if(wparam < m->list.size()) {
                        m->list.erase(m->list.begin() + wparam);
                        if(m->sel >= static_cast<int>(wparam))
                            --m->sel;
                    }
                    return 0;
                case win32::LB_RESETCONTENT:
                case win32::CB_RESETCONTENT:
                    m->list.clear();
                    m->sel = -1;
                    return 0;
                case win32::LB_SETCURSEL:
                case win32::CB_SETCURSEL:
                    m->sel = static_cast<int>(wparam);
                    return 0;
                case win32::LB_GETCURSEL:
                case win32::CB_GETCURSEL:
                    return m->sel;
                case win32::LB_GETCOUNT:
                case win32::CB_GETCOUNT:
                    return static_cast<long>(m->list.size());
                case win32::LB_GETSEL:
                    return m->sel == static_cast<int>(wparam) ? 1 : 0;
                case win32::LB_SETSEL:
                    if(wparam && lparam < m->list.size())
                        m->sel = static_cast<int>(lparam);
                    return 0;
                case win32::LB_GETTOPINDEX:
                case win32::CB_GETTOPINDEX:
                    return 0;
                case win32::TBM_SETPOS:
                    m->pos = static_cast<int>(lparam);
                    return 0;
                case win32::TBM_GETPOS:
                    return m->pos;
                case win32::TBM_GETRANGEMIN:
                    return m->rangeMin;
                case win32::TBM_GETRANGEMAX:
                    return m->rangeMax;
                case win32::TBM_SETRANGE:
                    m->rangeMin = static_cast<std::int16_t>(lparam);
                    m->rangeMax = static_cast<std::int16_t>(lparam >> 16);
                    return 0;
                case win32::TBM_SETRANGEMIN:
                    m->rangeMin = static_cast<int>(lparam);
                    return 0;
                case win32::TBM_SETRANGEMAX:
                    m->rangeMax = static_cast<int>(lparam);
                    return 0;
                case win32::TBM_SETTICFREQ:
                    m->ticFreq = static_cast<int>(wparam);
                    return 0;
                case win32::LVM_DELETEALLITEMS:
                    m->lvRows.clear();
                    m->lvSel = -1;
                    return 0;
                case win32::LVM_DELETECOLUMN:
                    if(wparam < m->lvColumns.size())
                        m->lvColumns.erase(m->lvColumns.begin() + wparam);
                    return 0;
                case win32::LVM_INSERTCOLUMNW:
                    // A numeric TJS argument is not a trusted native pointer.
                    if(!text)
                        return -1;
                    m->lvColumns.push_back(*text);
                    return static_cast<long>(m->lvColumns.size() - 1);
                default:
                    return 0;
            }
        }

        bool OpenProgress(const std::string &, int, bool, bool, bool) override {
            progress_ = true;
            progressValue_ = 0;
            progressCanceled_ = false;
            return true;
        }
        void CloseProgress() override { progress_ = false; }
        void SetProgressValue(double v) override { progressValue_ = v; }
        double GetProgressValue() const override { return progressValue_; }
        void SetProgressCanceled(bool b) override { progressCanceled_ = b; }
        bool GetProgressCanceled() const override { return progressCanceled_; }
        bool IsProgress() const override { return progress_; }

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
            // Uncheck the other radios in the contiguous group.
            int pos = -1;
            for(std::size_t i = 0; i < order_.size(); ++i)
                if(order_[i] == id) {
                    pos = static_cast<int>(i);
                    break;
                }
            if(pos < 0)
                return;
            for(int i = pos - 1; i >= 0; --i) {
                auto *next = Find(order_[i + 1]);
                if(next && (next->style & win32::WS_GROUP))
                    break;
                auto *other = Find(order_[i]);
                if(!other || other->templ.type != ItemType::Radio)
                    break;
                other->check = 0;
            }
            for(std::size_t i = pos + 1; i < order_.size(); ++i) {
                auto *other = Find(order_[i]);
                if(!other || other->templ.type != ItemType::Radio ||
                   (other->style & win32::WS_GROUP))
                    break;
                other->check = 0;
            }
        }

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
        bool created_ = false;
        bool closed_ = false;
        bool progress_ = false;
        double progressValue_ = 0;
        bool progressCanceled_ = false;
    };

} // namespace krkr::dialog
