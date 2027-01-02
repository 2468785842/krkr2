// Included in WIN32Dialog. A page has a local control ID namespace. Flatten
// its controls into the parent template so TGUI and stdio see one dialog.
struct PropertySheet;
struct PageBackend final : MemoryDialogBackend {
    tTJSVariant object;
    std::shared_ptr<DialogBackend> host;
    PropertySheet *sheet = nullptr;
    std::unordered_map<int, int> local;
    std::unordered_map<int, int> mapped;
    int firstControl = 0;
    bool visible = false;
    bool changed = false;
    tjs_int messageResult = 0;

    static WIN32Dialog *Instance(const tTJSVariant &value) {
        auto *obj =
            value.Type() == tvtObject ? value.AsObjectNoAddRef() : nullptr;
        return obj ? ncbInstanceAdaptor<WIN32Dialog>::GetNativeInstance(obj)
                   : nullptr;
    }
    WIN32Dialog *Current() const {
        auto *child = Instance(object);
        return child && child->backend_.get() == this ? child : nullptr;
    }
    bool Prepare(const tTJSVariant &value, int &next, int x, int y,
                 std::vector<DialogItemTemplate> &out) {
        auto *child = Instance(value);
        if(!child || child->backend_)
            return false;
        object = value;
        Create(child->templ_, nullptr);
        auto pos = MapRect({ x, y });
        MemoryDialogBackend::SetWindowPos(pos.left, pos.top);
        for(auto item : child->templ_.items) {
            while(host && next > 0 && host->IsExistentItem(next))
                --next;
            if(next <= 0)
                return false;
            if(local.empty()) {
                firstControl = next;
                item.style |= win32::WS_GROUP;
            }
            mapped[item.id] = next;
            local[next] = item.id;
            item.id = next--;
            item.x += x;
            item.y += y;
            item.style &= ~win32::WS_VISIBLE;
            out.emplace_back(std::move(item));
        }
        return true;
    }
    // A property page may itself contain a tab control. Pass appended controls
    // through every ID namespace instead of adding them to a private model.
    bool AppendItems(const std::vector<DialogItemTemplate> &items) override {
        if(!IsValid())
            return false;
        auto controls = items;
        int next = 0x7fff;
        for(auto &item : controls) {
            if(IsExistentItem(item.id))
                return false;
            while(next > 0 && host->IsExistentItem(next))
                --next;
            if(next <= 0)
                return false;
            item.id = next--;
        }
        if(!host->AppendItems(controls) ||
           !MemoryDialogBackend::AppendItems(items))
            return false;
        for(std::size_t i = 0; i < items.size(); ++i) {
            local[controls[i].id] = items[i].id;
            mapped[items[i].id] = controls[i].id;
        }
        return true;
    }
    bool Attach(bool show) {
        auto *child = Instance(object);
        if(!child || child->backend_ || !IsValid())
            return false;
        child->objthis_ = object.AsObjectNoAddRef();
        child->backend_ = shared_from_this();
        Show(show ? win32::SW_SHOW : win32::SW_HIDE);
        child->OnInit(win32::WM_INITDIALOG, 0, 0);
        return Current() && IsValid();
    }
    void Release() {
        sheet = nullptr;
        if(auto *child = Current())
            child->Detach();
        // Keep the TJS object pinned until the last dispatch frame releases
        // this page. Its callback may be the one that finalized the parent.
    }
    bool Command(int msg, long wp, long lp) {
        auto *child = Current();
        const int id = local.at(wp & 0xffff);
        return child && visible &&
            child->OnCommand(msg, (wp & ~0xffffL) | (id & 0xffff), lp ? id : 0);
    }
    bool OwnerItem(int msg, DialogDrawItem &item) {
        auto *child = Current();
        if(!child)
            return false;
        const int mappedID = item.id;
        item.id = local.at(mappedID);
        const bool handled = child->OnOwnerItem(msg, item);
        item.id = mappedID;
        return handled;
    }
    bool Notify(long wp, int from, int code, long lp) {
        auto *child = Current();
        const int id = local.at(from);
        return child && visible &&
            child->OnNotify(wp == from ? id : wp, id, code, lp);
    }
    bool Scroll(int msg, long wp, long lp) {
        auto *child = Current();
        const int id = local.at(static_cast<int>(lp));
        return child && visible &&
            (msg == win32::WM_VSCROLL ? child->OnVScroll(msg, wp, id)
                                      : child->OnHScroll(msg, wp, id));
    }
    bool IsValid() const override {
        return MemoryDialogBackend::IsValid() && host && host->IsValid();
    }
    void Close(int id) override {
        Show(win32::SW_HIDE);
        MemoryDialogBackend::Close(id);
        if(sheet) {
            if(host->IsValid())
                host->Close(id);
        } else if(auto *child = Current()) {
            child->Detach();
        }
    }
    void Show(int cmd) override {
        visible = cmd != win32::SW_HIDE;
        if(!IsValid())
            return;
        for(auto [global, id] : local) {
            auto style = GetItemLong(id, win32::GWL_STYLE);
            // Preserve the group boundary when restoring visibility.
            if(global == firstControl)
                style |= win32::WS_GROUP;
            host->SetItemLong(global, win32::GWL_STYLE,
                              visible ? style : style & ~win32::WS_VISIBLE);
        }
    }
    void SetWindowPos(int x, int y) override {
        MemoryDialogBackend::SetWindowPos(x, y);
        for(auto [global, id] : local) {
            auto rect = GetItemRect(id);
            host->SetItemPos(global, x + rect.left, y + rect.top);
        }
    }
    std::vector<int> GetSelectedItems(int id) const override {
        return mapped.count(id) ? host->GetSelectedItems(mapped.at(id))
                                : std::vector<int>{};
    }
    std::string GetItemText(int id) const override {
        return mapped.count(id) ? host->GetItemText(mapped.at(id))
                                : std::string();
    }
    int GetItemInt(int id) const override {
        return mapped.count(id) ? host->GetItemInt(mapped.at(id)) : 0;
    }
    void SetItemText(int id, const std::string &text) override {
        if(mapped.count(id))
            host->SetItemText(mapped.at(id), text);
    }
    void SetItemEnabled(int id, bool enabled) override {
        MemoryDialogBackend::SetItemEnabled(id, enabled);
        if(mapped.count(id))
            host->SetItemEnabled(mapped.at(id), enabled);
    }
    void SetItemFocus(int id) override {
        if(visible && mapped.count(id))
            host->SetItemFocus(mapped.at(id));
    }
    void SetItemPos(int id, int x, int y) override {
        MemoryDialogBackend::SetItemPos(id, x, y);
        if(mapped.count(id))
            host->SetItemPos(mapped.at(id), GetLeft() + x, GetTop() + y);
    }
    void SetItemSize(int id, int w, int h) override {
        MemoryDialogBackend::SetItemSize(id, w, h);
        if(mapped.count(id))
            host->SetItemSize(mapped.at(id), w, h);
    }
    void SetItemBitmap(int id, const DialogImage &image) override {
        if(mapped.count(id))
            host->SetItemBitmap(mapped.at(id), image);
    }
    void SetItemLong(int id, int index, long value) override {
        MemoryDialogBackend::SetItemLong(id, index, value);
        if(!mapped.count(id))
            return;
        const int global = mapped.at(id);
        if(index == win32::GWL_STYLE) {
            if(!visible)
                value &= ~win32::WS_VISIBLE;
            if(global == firstControl)
                value |= win32::WS_GROUP;
        }
        host->SetItemLong(global, index, value);
    }
    long SendItemMessage(int id, unsigned msg, std::uintptr_t wp,
                         std::uintptr_t lp,
                         const std::string *text = nullptr) override {
        return mapped.count(id)
            ? host->SendItemMessage(mapped.at(id), msg, wp, lp, text)
            : 0;
    }
    bool GetScrollInfo(int id, DialogScrollInfo &info) const override {
        return mapped.count(id) && host->GetScrollInfo(mapped.at(id), info);
    }
    bool SetScrollInfo(int id, const DialogScrollInfo &info) override {
        return mapped.count(id) && host->SetScrollInfo(mapped.at(id), info);
    }
};

using Page = std::shared_ptr<PageBackend>;
std::vector<Page> tabPages_;
Page TabPageFor(int id) const {
    for(const auto &page : tabPages_)
        if(page->local.count(id))
            return page;
    return {};
}
void DetachTabPages() {
    std::vector<Page> pages;
    pages.swap(tabPages_);
    for(auto &page : pages)
        page->Release();
}

static tjs_error selectTab(tTJSVariant *result, tjs_int numparams,
                           tTJSVariant **param, iTJSDispatch2 *objthis) {
    if(numparams < 2)
        return TJS_E_BADPARAMCOUNT;
    if(result)
        *result = 0;
    const auto id = static_cast<int>(param[0]->AsInteger());
    auto *self = ncbInstanceAdaptor<WIN32Dialog>::GetNativeInstance(objthis);
    auto *child = PageBackend::Instance(*param[1]);
    if(!self || !child || self == child || !self->IsValid() ||
       !self->backend_->IsExistentItem(id))
        return TJS_S_OK;
    const auto host = self->backend_;
    const int style = static_cast<int>(host->GetItemLong(id, win32::GWL_STYLE));
    if(ClassifyItem(host->GetItemClassName(id), style) != ItemType::Tab)
        return TJS_S_OK;
    const auto tab = host->GetItemRect(id);
    const bool vertical = (style & win32::TCS_VERTICAL) != 0;
    const bool opposite = (style & win32::TCS_BOTTOM) != 0;
    const auto offset = host->MapRect(
        { vertical && !opposite ? 58 : 4, vertical || opposite ? 4 : 18 });
    const int left = tab.left + offset.left, top = tab.top + offset.top;
    for(const auto &page : self->tabPages_) {
        if(page->Current() == child && page->IsValid()) {
            page->SetWindowPos(left, top);
            page->Show(win32::SW_SHOW);
            if(result)
                *result = 1;
            return TJS_S_OK;
        }
    }
    auto page = std::make_shared<PageBackend>();
    page->host = host;
    std::vector<DialogItemTemplate> items;
    int next = 0x7fff;
    if(!page->Prepare(*param[1], next, 0, 0, items) ||
       !page->host->AppendItems(items))
        return TJS_S_OK;
    page->SetWindowPos(left, top);
    self->tabPages_.push_back(page);
    const bool opened = page->Attach(true);
    if(result)
        *result = static_cast<tjs_int>(opened);
    return TJS_S_OK;
}

struct PropertySheet final : DialogCallback {
    static constexpr int tabs = 10;
    static constexpr int apply = 11;
    std::shared_ptr<DialogBackend> host;
    std::vector<Page> pages;
    int initial = 0;
    int active = -1;
    bool notifying = false;
    bool initializing = false;
    int pendingPage = -1;
    int pendingButton = -1;
    bool cancelToClose = false;

    ~PropertySheet() override {
        for(auto &page : pages)
            page->Release();
        if(host)
            host->Destroy();
    }
    int Open(iTJSDispatch2 *array, tTJSVariant *options) {
        const int count = TJSGetArrayElementCount(array);
        if(count <= 0 || count > 100)
            return -1;
        DialogTemplate dialog;
        dialog.title = "Properties";
        dialog.style = static_cast<int>(win32::WS_POPUP | win32::WS_CAPTION |
                                        win32::WS_SYSMENU);
        if(options && options->Type() == tvtObject &&
           options->AsObjectNoAddRef()) {
            ncbPropAccessor opts(*options);
            dialog.title = GetStr(opts, TJS_W("caption"), dialog.title);
            initial = GetInt(opts, TJS_W("page"));
            if(initial < 0 || initial >= count)
                initial = 0;
        }
        int next = 0x7fff;
        dialog.cx = 180;
        for(int i = 0; i < count; ++i) {
            tTJSVariant value;
            if(TJS_FAILED(array->PropGetByNum(0, i, &value, array)))
                return -1;
            auto *child = PageBackend::Instance(value);
            if(!child ||
               std::any_of(pages.begin(), pages.end(), [&](const Page &p) {
                   return p->object.AsObjectNoAddRef() ==
                       value.AsObjectNoAddRef();
               }))
                return -1;
            auto page = std::make_shared<PageBackend>();
            if(!page->Prepare(value, next, 10, 24, dialog.items) ||
               next <= apply)
                return -1;
            dialog.cx = std::max(dialog.cx, child->templ_.cx + 20);
            dialog.cy = std::max(dialog.cy, child->templ_.cy + 56);
            pages.emplace_back(std::move(page));
        }
        constexpr int control =
            win32::WS_CHILD | win32::WS_VISIBLE | win32::WS_TABSTOP;
        dialog.items.insert(dialog.items.begin(),
                            DialogItemTemplate{ tabs,
                                                "SysTabControl32",
                                                ItemType::Tab,
                                                control,
                                                0,
                                                6,
                                                6,
                                                dialog.cx - 12,
                                                dialog.cy - 34,
                                                {} });
        const auto button = [&](int id, int offset, const char *label,
                                int style = 0) {
            dialog.items.push_back({ id, "Button", ItemType::Button,
                                     control | style, 0, dialog.cx - offset,
                                     dialog.cy - 21, 50, 15, label });
        };
        button(win32::IDOK, 164, "OK", win32::BS_DEFPUSHBUTTON);
        button(win32::IDCANCEL, 110, "Cancel");
        button(apply, 56, "Apply", win32::WS_DISABLED);
        DialogIdentity identity;
        host = CreateDialogHost(identity, dialog, false);
        if(!host || !host->Create(dialog, this))
            return -1;
        for(auto &page : pages) {
            page->sheet = this;
            page->host = host;
        }
        const int result = host->Open(false);
        return result == win32::IDCANCEL ? 0 : result;
    }
    int Signal(int index, int code) {
        auto &page = pages[index];
        auto *child = page->Current();
        if(!child)
            return 0;
        page->messageResult = 0;
        child->OnNotify(0, 0, code, 0);
        return page->messageResult;
    }
    bool Activate(int index) {
        if(index < 0 || index >= static_cast<int>(pages.size()) ||
           !host->IsValid())
            return false;
        if(index == active)
            return true;
        const int previous = active;
        if(previous >= 0 &&
           (Signal(previous, win32::PSN_KILLACTIVE) || !host->IsValid()))
            return false;
        auto &page = pages[index];
        active = index;
        initializing = !page->Current();
        const bool ready = !initializing || page->Attach(false);
        initializing = false;
        if(!ready || Signal(index, win32::PSN_SETACTIVE) || !host->IsValid()) {
            active = previous;
            pendingPage = pendingButton = -1;
            if(previous >= 0 && host->IsValid())
                Signal(previous, win32::PSN_SETACTIVE);
            return false;
        }
        if(previous >= 0)
            pages[previous]->Show(win32::SW_HIDE);
        page->Show(win32::SW_SHOW);
        return true;
    }
    bool Select(int index) {
        if(initializing && index >= 0 &&
           index < static_cast<int>(pages.size())) {
            pendingPage = index;
            return true;
        }
        if(notifying)
            return false;
        notifying = true;
        const bool ok = Activate(index);
        // A page may request another page or press a button from WM_INITDIALOG.
        // Finish attaching it before delivering the deactivation notifications.
        while(ok && pendingPage >= 0 && host->IsValid()) {
            const int target = pendingPage;
            pendingPage = -1;
            Activate(target);
        }
        if(host->IsValid())
            host->SendItemMessage(tabs, win32::TCM_SETCURSEL, active, 0);
        notifying = false;
        if(ok && pendingButton >= 0 && host->IsValid()) {
            const int target = pendingButton;
            pendingButton = -1;
            Finish(target);
        }
        return ok;
    }
    void UpdateApply() {
        host->SetItemEnabled(
            apply,
            std::any_of(pages.begin(), pages.end(),
                        [](const Page &page) { return page->changed; }));
    }
    bool Finish(int id) {
        if(initializing) {
            pendingButton = id;
            return true;
        }
        if(notifying || active < 0 || !host->IsValid())
            return false;
        notifying = true;
        bool ok = true;
        if(id == win32::IDCANCEL) {
            ok = !Signal(active, win32::PSN_QUERYCANCEL);
            if(ok && host->IsValid()) {
                for(int i = 0;
                    i < static_cast<int>(pages.size()) && host->IsValid(); ++i)
                    Signal(i, win32::PSN_RESET);
                if(host->IsValid())
                    host->Close(0);
            }
        } else {
            ok = !Signal(active, win32::PSN_KILLACTIVE);
            for(int i = 0;
                i < static_cast<int>(pages.size()) && ok && host->IsValid();
                ++i) {
                const int result = Signal(i, win32::PSN_APPLY);
                if(result != win32::PSNRET_NOERROR) {
                    ok = false;
                    if(host->IsValid() && result == win32::PSNRET_INVALID &&
                       active != i) {
                        pages[active]->Show(win32::SW_HIDE);
                        active = i;
                        pages[active]->Show(win32::SW_SHOW);
                        host->SendItemMessage(tabs, win32::TCM_SETCURSEL,
                                              active, 0);
                        Signal(active, win32::PSN_SETACTIVE);
                    }
                }
            }
            if(ok && host->IsValid()) {
                for(auto &page : pages)
                    page->changed = false;
                UpdateApply();
                if(id == win32::IDOK)
                    host->Close(win32::IDOK);
                else
                    Signal(active, win32::PSN_SETACTIVE);
            }
        }
        notifying = false;
        return ok;
    }
    int Message(PageBackend &page, int msg, int wp) {
        switch(msg) {
            case win32::PSM_CHANGED:
            case win32::PSM_UNCHANGED:
                page.changed = msg == win32::PSM_CHANGED;
                UpdateApply();
                return 1;
            case win32::PSM_GETTABCONTROL:
                return tabs;
            case win32::PSM_SETCURSEL:
                return Select(wp);
            case win32::PSM_APPLY:
                return Finish(apply);
            case win32::PSM_CANCELTOCLOSE:
                cancelToClose = true;
                host->SetItemText(win32::IDOK, "Close");
                host->SetItemEnabled(win32::IDCANCEL, false);
                return 1;
            case win32::PSM_PRESSBUTTON:
                if(wp == win32::PSBTN_OK)
                    return Finish(win32::IDOK);
                if(wp == win32::PSBTN_CANCEL && !cancelToClose)
                    return Finish(win32::IDCANCEL);
                if(wp == win32::PSBTN_APPLYNOW)
                    return Finish(apply);
                if(wp == win32::PSBTN_HELP && active >= 0 && !notifying) {
                    notifying = true;
                    Signal(active, win32::PSN_HELP);
                    notifying = false;
                    return 1;
                }
        }
        return 0;
    }
    bool OnInit(int, long, long) override {
        for(int i = 0; i < static_cast<int>(pages.size()); ++i) {
            auto *child = PageBackend::Instance(pages[i]->object);
            if(!child) {
                host->Close(-1);
                return false;
            }
            host->SendItemMessage(tabs, win32::TCM_INSERTITEMW, i, 0,
                                  &child->templ_.title);
        }
        if(!Select(initial) && host->IsValid())
            host->Close(-1);
        return true;
    }
    Page FindPage(int id) const {
        for(const auto &page : pages)
            if(page->local.count(id))
                return page;
        return {};
    }
    bool OnCommand(int msg, long wp, long lp) override {
        const int id = wp & 0xffff;
        if(auto page = FindPage(id))
            return page->Command(msg, wp, lp);
        if(id != win32::IDOK && id != win32::IDCANCEL && id != apply)
            return false;
        Finish(id);
        return true;
    }
    bool OnOwnerItem(int msg, DialogDrawItem &item) override {
        auto page = FindPage(item.id);
        return page && page->OwnerItem(msg, item);
    }
    bool OnNotify(long wp, int from, int code, long lp) override {
        if(auto page = FindPage(from))
            return page->Notify(wp, from, code, lp);
        if(from == tabs && code == win32::TCN_SELCHANGE) {
            Select(static_cast<int>(
                host->SendItemMessage(tabs, win32::TCM_GETCURSEL, 0, 0)));
            return true;
        }
        return false;
    }
    bool OnHScroll(int msg, long wp, long lp) override {
        auto page = FindPage(static_cast<int>(lp));
        return page && page->Scroll(msg, wp, lp);
    }
    bool OnVScroll(int msg, long wp, long lp) override {
        return OnHScroll(msg, wp, lp);
    }
    bool OnSize(int, long, long) override { return false; }
};

bool GetPropsheet() const {
    auto *page = dynamic_cast<PageBackend *>(backend_.get());
    return page && page->sheet;
}
void setMessageResult(tjs_int value) {
    if(auto *page = dynamic_cast<PageBackend *>(backend_.get()))
        page->messageResult = value;
}
static tjs_error openPropertySheet(tTJSVariant *result, tjs_int numparams,
                                   tTJSVariant **param, iTJSDispatch2 *) {
    if(numparams < 2)
        return TJS_E_BADPARAMCOUNT;
    auto *array =
        param[1]->Type() == tvtObject ? param[1]->AsObjectNoAddRef() : nullptr;
    try {
        PropertySheet sheet;
        const int code =
            array ? sheet.Open(array, numparams > 2 ? param[2] : nullptr) : -1;
        if(result)
            *result = static_cast<tjs_int>(code);
        return TJS_S_OK;
    } catch(const TJS::eTJS &) {
        throw;
    } catch(const std::exception &e) {
        TVPThrowExceptionMessage(ttstr(e.what()).c_str());
    }
    return TJS_E_FAIL;
}
static tjs_error propSheetMessage(tTJSVariant *result, tjs_int numparams,
                                  tTJSVariant **param, WIN32Dialog *self) {
    if(numparams < 1 || !self)
        return TJS_E_BADPARAMCOUNT;
    auto page = std::dynamic_pointer_cast<PageBackend>(self->backend_);
    int code = 0;
    if(page && page->sheet && page->IsValid()) {
        const int msg = static_cast<int>(param[0]->AsInteger());
        const int wp = numparams > 1 && param[1]->Type() == tvtInteger
            ? static_cast<int>(param[1]->AsInteger())
            : 0;
        code = page->sheet->Message(*page, msg, wp);
    }
    if(result)
        *result = static_cast<tjs_int>(code);
    return TJS_S_OK;
}
