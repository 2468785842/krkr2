#include "Win32DialogMemory.h"

#include "AndroidActivity.h"

#include <limits>
#include <unordered_set>

namespace krkr::dialog {
    namespace {
        using android::ActivityCall;
        using android::FromJava;
        using android::ToJava;

        // All JNI references other than session_ live in one local frame.
        // Use the Activity's factory so the SDL thread need not FindClass
        // through a platform class loader.
        class SessionCall : public ActivityCall {
            jobject session_;
            jclass type_;

        public:
            explicit SessionCall(jobject session) : session_(session) {
                if(!session || !Environment())
                    throw std::runtime_error("win32dialog: no JNI session");
                type_ = Environment()->GetObjectClass(session_);
                Check();
            }

            jmethodID Lookup(const char *name, const char *signature) const {
                auto method =
                    Environment()->GetMethodID(type_, name, signature);
                Check();
                return method;
            }

            template <typename... Args>
            void Invoke(const char *name, const char *signature,
                        Args... args) const {
                Check();
                Environment()->CallVoidMethod(session_, Lookup(name, signature),
                                              args...);
                Check();
            }
        };

        const char *ControlType(ItemType type, int style) {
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
                case ItemType::Bitmap:
                    return "bitmap";
                case ItemType::ComboBox:
                    return "combo";
                case ItemType::ListBox:
                case ItemType::ListView:
                    return "list";
                case ItemType::TrackBar:
                case ItemType::ScrollBar:
                    return "slider";
                case ItemType::Static:
                    if((style & 31) == win32::SS_BITMAP ||
                       (style & 31) == win32::SS_ICON)
                        return "bitmap";
                    break;
                default:
                    break;
            }
            return "text";
        }

        class AndroidDialogBackend final : public MemoryDialogBackend {
            jobject session_ = nullptr;
            bool modeless_ = false;
            std::unordered_set<int> dirtyLists_;

            void AddControl(const DialogItemTemplate &item) {
                SessionCall call(session_);
                auto *env = call.Environment();
                auto type =
                    env->NewStringUTF(ControlType(item.type, item.style));
                call.Check();
                call.Invoke("add",
                            "(ILjava/lang/String;ILjava/lang/String;IIII)V",
                            item.id, type, item.style, ToJava(env, item.text),
                            DluToPxX(item.x), DluToPxY(item.y),
                            DluToPxX(item.cx), DluToPxY(item.cy));
                if(item.type == ItemType::Radio && Find(item.id)->check)
                    call.Invoke("setChecked", "(IZ)V", item.id, JNI_TRUE);
            }

            void UpdateBounds(int id) {
                if(auto *item = Find(id))
                    SessionCall(session_).Invoke("move", "(IIIII)V", id,
                                                 item->px, item->py, item->pw,
                                                 item->ph);
            }

            void UpdateChecks(const MemoryItem &item) {
                if(item.templ.type == ItemType::Radio) {
                    for(const auto &[id, other] : items_)
                        if(other.templ.type == ItemType::Radio)
                            SessionCall(session_).Invoke(
                                "setChecked", "(IZ)V", id,
                                other.check ? JNI_TRUE : JNI_FALSE);
                } else {
                    SessionCall(session_).Invoke(
                        "setChecked", "(IZ)V", item.templ.id,
                        item.check ? JNI_TRUE : JNI_FALSE);
                }
            }

            // Batch repeated LB/CB_ADDSTRING calls from the same script
            // callback. The next event always sees the completed list.
            void FlushLists() {
                for(int id : dirtyLists_) {
                    if(const auto *item = Find(id)) {
                        SessionCall call(session_);
                        call.Invoke("setList", "(I[Ljava/lang/String;I)V", id,
                                    ToJava(call.Environment(), item->list),
                                    item->sel);
                    }
                }
                dirtyLists_.clear();
            }

            void Command(int id, int code) {
                const long wp = (id & 0xffff) | (static_cast<long>(code) << 16);
                const bool handled =
                    callback_ && callback_->OnCommand(win32::WM_COMMAND, wp, 0);
                if(!handled && IsValid() && code == win32::BN_CLICKED &&
                   (id == win32::IDOK || id == win32::IDCANCEL))
                    Close(id);
            }

            void Dispatch(int id, int value, const std::string &text) {
                auto *item = Find(id);
                if(!item || !item->enabled || !callback_)
                    return;
                switch(item->templ.type) {
                    case ItemType::Edit:
                        item->text = text;
                        Command(id, win32::EN_CHANGE);
                        break;
                    case ItemType::Radio:
                    case ItemType::CheckBox:
                        SetCheckInternal(id, value);
                        UpdateChecks(*item);
                        [[fallthrough]];
                    case ItemType::Button:
                        Command(id, win32::BN_CLICKED);
                        break;
                    case ItemType::ComboBox:
                    case ItemType::ListBox:
                        item->sel = value;
                        Command(id,
                                item->templ.type == ItemType::ComboBox
                                    ? win32::CBN_SELCHANGE
                                    : win32::LBN_SELCHANGE);
                        break;
                    case ItemType::ListView:
                        item->lvSel = value;
                        callback_->OnNotify(0, id, win32::LVN_ITEMCHANGED, 0);
                        break;
                    case ItemType::ScrollBar:
                    case ItemType::TrackBar: {
                        item->pos = value;
                        const long wp =
                            (static_cast<long>(value & 0xffff) << 16) |
                            win32::TB_THUMBTRACK;
                        if(item->style & 1)
                            callback_->OnVScroll(win32::WM_VSCROLL, wp, id);
                        else
                            callback_->OnHScroll(win32::WM_HSCROLL, wp, id);
                        break;
                    }
                    default:
                        break;
                }
            }

            bool NextEvent(bool wait) {
                FlushLists();
                SessionCall call(session_);
                auto *env = call.Environment();
                auto method = call.Lookup(
                    "nextEvent",
                    "(Z)Lorg/github/krkr2/win32dialog/Win32Dialog$Event;");
                auto event = env->CallObjectMethod(session_, method,
                                                   wait ? JNI_TRUE : JNI_FALSE);
                call.Check();
                if(!event)
                    return false;
                auto type = env->GetObjectClass(event);
                call.Check();
                auto field = [&](const char *name, const char *signature) {
                    auto f = env->GetFieldID(type, name, signature);
                    call.Check();
                    return f;
                };
                if(env->GetBooleanField(event, field("cancelled", "Z"))) {
                    Command(win32::IDCANCEL, win32::BN_CLICKED);
                    if(IsValid())
                        Close(win32::IDCANCEL);
                } else {
                    const int id = env->GetIntField(event, field("id", "I"));
                    const int value =
                        env->GetIntField(event, field("value", "I"));
                    auto text = static_cast<jstring>(env->GetObjectField(
                        event, field("text", "Ljava/lang/String;")));
                    call.Check();
                    Dispatch(id, value, FromJava(env, text));
                }
                return true;
            }

        public:
            ~AndroidDialogBackend() override { Destroy(); }

            bool Create(const DialogTemplate &templ,
                        DialogCallback *callback) override {
                Destroy();
                ActivityCall call;
                if(!call || !MemoryDialogBackend::Create(templ, callback))
                    return false;
                auto *env = call.Environment();
                auto factory = call.Method("createWin32Dialog",
                                           "(Ljava/lang/String;III)Lorg/github/"
                                           "krkr2/win32dialog/Win32Dialog;");
                auto title = ToJava(env, templ.title);
                call.Check();
                auto session =
                    env->CallObjectMethod(call.Activity(), factory, title,
                                          clientW_, clientH_, templ.pointSize);
                call.Check();
                session_ = env->NewGlobalRef(session);
                call.Check();
                if(!session_)
                    return false;
                for(const auto &item : templ.items)
                    AddControl(item);
                return true;
            }

            int Open(bool modeless) override {
                modeless_ = modeless;
                if(callback_)
                    callback_->OnInit(win32::WM_INITDIALOG, 0, 0);
                if(!IsValid())
                    return result_;
                FlushLists();
                Show(win32::SW_SHOW);
                if(modeless)
                    return 0;
                while(IsValid())
                    NextEvent(true);
                return result_;
            }

            void Pump() override {
                // Limit the work in a frame while a slider is dragged or
                // an IME is producing composition changes.
                for(int i = 0; i < 64 && IsValid() && NextEvent(false); ++i) {
                }
            }

            void Show(int cmd) override {
                if(IsValid())
                    SessionCall(session_).Invoke(
                        "show", "(ZZ)V",
                        cmd == win32::SW_HIDE ? JNI_FALSE : JNI_TRUE,
                        modeless_ ? JNI_TRUE : JNI_FALSE);
            }

            void SetActive() override { Show(win32::SW_SHOW); }

            void Close(int id) noexcept override {
                MemoryDialogBackend::Close(id);
                if(!session_)
                    return;
                try {
                    SessionCall(session_).Invoke("close", "()V");
                } catch(const std::exception &error) {
                    SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "%s",
                                 error.what());
                }
            }

            void Destroy() noexcept override {
                if(session_) {
                    if(!closed_)
                        Close(win32::IDCANCEL);
                    if(auto *env =
                           static_cast<JNIEnv *>(SDL_GetAndroidJNIEnv()))
                        env->DeleteGlobalRef(session_);
                    session_ = nullptr;
                }
                dirtyLists_.clear();
                MemoryDialogBackend::Destroy();
            }

            void SetWindowSize(int w, int h) override {
                MemoryDialogBackend::SetWindowSize(w, h);
                SessionCall(session_).Invoke("resize", "(II)V", w, h);
            }

            void SetItemText(int id, const std::string &text) override {
                MemoryDialogBackend::SetItemText(id, text);
                SessionCall call(session_);
                call.Invoke("setText", "(ILjava/lang/String;)V", id,
                            ToJava(call.Environment(), text));
            }

            void SetItemInt(int id, int value) override {
                SetItemText(id, std::to_string(value));
            }

            void SetItemEnabled(int id, bool enabled) override {
                if(!Find(id))
                    return;
                MemoryDialogBackend::SetItemEnabled(id, enabled);
                SessionCall(session_).Invoke("setEnabled", "(IZ)V", id,
                                             enabled ? JNI_TRUE : JNI_FALSE);
            }

            void SetItemLong(int id, int index, long value) override {
                if(!Find(id))
                    return;
                const long previous = GetItemLong(id, index);
                MemoryDialogBackend::SetItemLong(id, index, value);
                if(index != win32::GWL_STYLE)
                    return;
                SetItemEnabled(id, !(value & win32::WS_DISABLED));
                if((previous ^ value) & win32::WS_VISIBLE)
                    SessionCall(session_).Invoke(
                        "setVisible", "(IZ)V", id,
                        value & win32::WS_VISIBLE ? JNI_TRUE : JNI_FALSE);
            }

            void SetItemFocus(int id) override {
                SessionCall(session_).Invoke("focus", "(I)V", id);
            }

            void SetItemPos(int id, int x, int y) override {
                MemoryDialogBackend::SetItemPos(id, x, y);
                UpdateBounds(id);
            }

            void SetItemSize(int id, int w, int h) override {
                MemoryDialogBackend::SetItemSize(id, w, h);
                UpdateBounds(id);
            }

            void SetItemBitmap(int id, const DialogImage &image) override {
                if(!Find(id) || image.width <= 0 || image.height <= 0 ||
                   image.rgba.size() > std::numeric_limits<jsize>::max() ||
                   image.rgba.size() !=
                       static_cast<std::size_t>(image.width) * image.height * 4)
                    return;
                SessionCall call(session_);
                auto *env = call.Environment();
                const auto size = static_cast<jsize>(image.rgba.size());
                auto bytes = env->NewByteArray(size);
                call.Check();
                env->SetByteArrayRegion(
                    bytes, 0, size,
                    reinterpret_cast<const jbyte *>(image.rgba.data()));
                call.Invoke("setBitmap", "(III[B)V", id, image.width,
                            image.height, bytes);
            }

            long SendItemMessage(int id, unsigned msg, std::uintptr_t wp,
                                 std::uintptr_t lp,
                                 const std::string *text) override {
                auto *item = Find(id);
                if(!item)
                    return 0;
                const auto result =
                    MemoryDialogBackend::SendItemMessage(id, msg, wp, lp, text);
                switch(msg) {
                    case win32::BM_CLICK:
                        if(item->templ.type == ItemType::Button ||
                           item->templ.type == ItemType::CheckBox ||
                           item->templ.type == ItemType::Radio)
                            Dispatch(id,
                                     item->templ.type == ItemType::Radio ||
                                         !item->check,
                                     {});
                        break;
                    case win32::BM_SETCHECK:
                        UpdateChecks(*item);
                        break;
                    case win32::EM_SETSEL:
                        SessionCall(session_).Invoke("select", "(III)V", id,
                                                     item->editSelStart,
                                                     item->editSelEnd);
                        break;
                    case win32::EM_LIMITTEXT:
                        SessionCall(session_).Invoke("limit", "(II)V", id,
                                                     item->editLimit);
                        break;
                    case win32::EM_REPLACESEL:
                        if(text)
                            SetItemText(id, item->text);
                        break;
                    case win32::LB_ADDSTRING:
                    case win32::CB_ADDSTRING:
                    case win32::LB_INSERTSTRING:
                    case win32::CB_INSERTSTRING:
                    case win32::LB_DELETESTRING:
                    case win32::CB_DELETESTRING:
                    case win32::LB_RESETCONTENT:
                    case win32::CB_RESETCONTENT:
                    case win32::LB_SETCURSEL:
                    case win32::CB_SETCURSEL:
                    case win32::LB_SETSEL:
                        dirtyLists_.insert(id);
                        break;
                    case win32::TBM_SETPOS:
                    case win32::TBM_SETRANGE:
                    case win32::TBM_SETRANGEMIN:
                    case win32::TBM_SETRANGEMAX:
                        SessionCall(session_).Invoke("setRange", "(IIII)V", id,
                                                     item->rangeMin,
                                                     item->rangeMax, item->pos);
                        break;
                    default:
                        break;
                }
                return result;
            }
        };
    } // namespace

    std::unique_ptr<DialogBackend> CreatePlatformDialogBackend() {
        return std::make_unique<AndroidDialogBackend>();
    }

    bool PlatformDialogBackendAvailable() { return true; }
} // namespace krkr::dialog
