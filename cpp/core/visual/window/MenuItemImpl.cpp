//---------------------------------------------------------------------------
/*
        TVP2 ( T Visual Presenter 2 )  A script authoring tool
        Copyright (C) 2000-2007 W.Dee <dee@kikyou.info> and
   contributors

        See details of license at "license.txt"
*/
//---------------------------------------------------------------------------
// "MenuItem" class implementation
//---------------------------------------------------------------------------
#include "tjsCommHead.h"

#include "EventIntf.h"
#include "MenuItemImpl.h"
#include "MsgIntf.h"
#include "WindowIntf.h"
#include "Application.h"
#include "tjsDictionary.h"
#include "vkdefine.h"
#include "ScriptMgnIntf.h"

// 菜单随 TJS Window 存活。Android 脚本窗口共用 Surface，不能按 HWND 索引。
tTJSNI_MenuItem *tTJSNI_BaseWindow::GetMenuRoot() const {
    if(MenuObject.Type() != tvtObject)
        return nullptr;
    auto *obj = MenuObject.AsObjectNoAddRef();
    tTJSNI_MenuItem *root = nullptr;
    if(!obj ||
       TJS_FAILED(obj->NativeInstanceSupport(
           TJS_NIS_GETINSTANCE, tTJSNC_MenuItem::ClassID,
           reinterpret_cast<iTJSNativeInstance **>(&root))) ||
       !root || !root->GetOwnerNoAddRef())
        return nullptr;
    return root;
}

iTJSDispatch2 *tTJSNI_BaseWindow::GetOrCreateMenu() {
    if(!Owner || ObjectVectorLocked)
        return nullptr;
    if(auto *root = GetMenuRoot())
        return root->GetOwnerNoAddRef();
    // 根菜单由窗口持有。需要回调时再借用窗口 owner，避免形成强引用环。
    auto *object = TVPCreateMenuItemObject(nullptr);
    MenuObject = tTJSVariant(object);
    object->Release();
    auto *root = GetMenuRoot();
    if(!root)
        TVPThrowInternalError;
    root->Window = static_cast<tTJSNI_Window *>(this);
    return object;
}

tjs_error WindowMenuProperty::PropGet(tjs_uint32 flag,
                                      const tjs_char *membername,
                                      tjs_uint32 *hint, tTJSVariant *result,
                                      iTJSDispatch2 *objthis) {
    TJS_GET_NATIVE_INSTANCE_OUTER(tTJSNC_Window, window, tTJSNI_Window);
    auto *menu = window->GetOrCreateMenu();
    if(!menu)
        return TJS_E_INVALIDOBJECT;
    if(result)
        *result = tTJSVariant(menu, menu);
    return TJS_S_OK;
}

tjs_error WindowMenuProperty::PropSet(tjs_uint32 flag,
                                      const tjs_char *membername,
                                      tjs_uint32 *hint,
                                      const tTJSVariant *param,
                                      iTJSDispatch2 *objthis) {
    return TJS_E_ACCESSDENYED;
}

//---------------------------------------------------------------------------
// tTJSNI_MenuItem
//---------------------------------------------------------------------------
tTJSNI_MenuItem::tTJSNI_MenuItem() {
    IsChecked = false;
    IsEnabled = true;
    IsRadio = false;
    IsVisible = true;
    GroupIndex = 0;
}
//---------------------------------------------------------------------------
tjs_error tTJSNI_MenuItem::Construct(tjs_int numparams, tTJSVariant **param,
                                     iTJSDispatch2 *tjs_obj) {
    const auto result = inherited::Construct(numparams, param, tjs_obj);
    if(TJS_FAILED(result))
        return result;
    if(numparams >= 2)
        Caption = *param[1];
    return TJS_S_OK;
}

bool tTJSNI_MenuItem::CanDeliverEvents() const {
    for(auto *item = this; item;
        item = static_cast<const tTJSNI_MenuItem *>(item->Parent)) {
        if(!item->Owner || !item->IsEnabled)
            return false;
    }
    return true;
}

bool tTJSNI_MenuItem::IsSelectable(bool ignoreBarVisibility) const {
    if(!Children.empty() || !CanDeliverEvents())
        return false;
    for(auto *item = this; item;
        item = static_cast<const tTJSNI_MenuItem *>(item->Parent)) {
        if(item->IsSeparator() ||
           (!item->IsVisible && (item->Parent || !ignoreBarVisibility)))
            return false;
    }
    return true;
}

tTJSNI_MenuItem *tTJSNI_MenuItem::FindShortcut(tjs_uint key,
                                               tjs_uint32 modifiers) {
    if(!Owner || !key || !IsVisible || !IsEnabled || IsSeparator())
        return nullptr;
    if(Parent && Children.empty() && ShortcutKey == key &&
       ShortcutModifiers == modifiers)
        return this;
    for(auto *entry : Children) {
        if(auto *match = static_cast<tTJSNI_MenuItem *>(entry)->FindShortcut(
               key, modifiers))
            return match;
    }
    return nullptr;
}

void tTJSNI_MenuItem::Add(tTJSNI_MenuItem *item) {
    if(item->Parent != this)
        Insert(item, static_cast<tjs_int>(Children.size()));
}

void tTJSNI_MenuItem::Insert(tTJSNI_MenuItem *item, tjs_int index) {
    if(!Owner || !item->Owner)
        TVPThrowExceptionMessage(TJSInvalidObject);
    const auto count = static_cast<tjs_int>(Children.size());
    if(index < 0 || index > count)
        TVPThrowExceptionMessage(TJSRangeError);
    if(item->Window)
        TVPThrowExceptionMessage(TJS_W("Cannot insert a window menu root."));
    for(tTJSNI_BaseMenuItem *p = this; p; p = p->GetParent()) {
        if(p == item)
            TVPThrowExceptionMessage(TJS_W("Cannot create a menu cycle."));
    }
    if(item->Parent == this) {
        item->SetIndex(std::min(index, count - 1));
        return;
    }

    // 原父项可能是当前唯一的持有者，先取得新引用再解除旧关系。
    tTJSVariant keepAlive(item->Owner);
    if(item->Parent)
        item->Parent->RemoveChild(item);
    if(Children.Add(item, index)) {
        ChildrenArrayValid = false;
        item->Owner->AddRef();
        item->Parent = this;
        if(item->IsChecked && item->IsRadio)
            item->SetChecked(true);
        Changed();
    }
}

void tTJSNI_MenuItem::Remove(tTJSNI_MenuItem *item) {
    if(item->Parent != this)
        TVPThrowExceptionMessage(TVPNotChildMenuItem);
    RemoveChild(item);
}

void *tTJSNI_MenuItem::GetMenuItemHandleForPlugin() const {
    /*if(!MenuItem)*/ return nullptr;
    // return MenuItem->getHandle();
}
//---------------------------------------------------------------------------
tjs_int tTJSNI_MenuItem::GetIndex() const {
    return Parent ? Parent->Children.Find(this) : 0;
}

void tTJSNI_MenuItem::SetIndex(tjs_int newIndex) {
    if(!Parent)
        return;
    auto &siblings = Parent->Children;
    if(newIndex < 0 || newIndex >= static_cast<tjs_int>(siblings.size()))
        TVPThrowExceptionMessage(TJSRangeError);
    const auto index = GetIndex();
    if(index == newIndex)
        return;
    tTJSSpinLockHolder holder(siblings.Lock);
    const auto from = siblings.begin() + index;
    const auto to = siblings.begin() + newIndex;
    if(index < newIndex)
        std::rotate(from, from + 1, to + 1);
    else
        std::rotate(to, from, from + 1);
    Parent->ChildrenArrayValid = false;
    Changed();
}

void tTJSNI_MenuItem::SetCaption(const ttstr &caption) {
    if(Caption != caption) {
        Caption = caption;
        Changed();
    }
}
void tTJSNI_MenuItem::GetCaption(ttstr &caption) const { caption = Caption; }

void tTJSNI_MenuItem::SetChecked(bool b) {
    if(b && IsRadio && Parent) {
        for(auto *entry : Parent->Children) {
            auto *item = static_cast<tTJSNI_MenuItem *>(entry);
            if(item != this && item->IsRadio && item->GroupIndex == GroupIndex)
                item->SetChecked(false);
        }
    }
    if(IsChecked != b) {
        IsChecked = b;
        Changed();
    }
}
bool tTJSNI_MenuItem::GetChecked() const { return IsChecked; }

void tTJSNI_MenuItem::SetEnabled(bool b) {
    if(IsEnabled != b) {
        IsEnabled = b;
        Changed();
    }
}
bool tTJSNI_MenuItem::GetEnabled() const { return IsEnabled; }

void tTJSNI_MenuItem::SetGroup(tjs_int g) {
    if(GroupIndex != g) {
        GroupIndex = g;
        if(IsChecked && IsRadio)
            SetChecked(true);
        Changed();
    }
}
tjs_int tTJSNI_MenuItem::GetGroup() const { return GroupIndex; }

void tTJSNI_MenuItem::SetRadio(bool b) {
    if(IsRadio != b) {
        IsRadio = b;
        if(IsChecked && b)
            SetChecked(true);
        Changed();
    }
}
bool tTJSNI_MenuItem::GetRadio() const { return IsRadio; }

void tTJSNI_MenuItem::SetVisible(bool b) {
    if(IsVisible != b) {
        IsVisible = b;
        Changed();
    }
}
bool tTJSNI_MenuItem::GetVisible() const { return IsVisible; }

void TVPShowPopMenu(tTJSNI_MenuItem *menu);

//---------------------------------------------------------------------------
tjs_int tTJSNI_MenuItem::TrackPopup(tjs_uint32 flags, tjs_int x,
                                    tjs_int y) const {
    // if (!MenuItem) return 0;
    //  TODO
    TVPShowPopMenu((tTJSNI_MenuItem *)this);
    return 1;
    //
    // 	HWND  hWindow;
    // 	if (GetRootMenuItem() && GetRootMenuItem()->GetWindow()) {
    // 		hWindow =
    // GetRootMenuItem()->GetWindow()->GetMenuOwnerWindowHandle(); 	}
    // else { return 0;
    // 	}
    // 	HMENU hMenuItem = GetMenuItemHandleForPlugin();
    //
    // 	// we assume where that x and y are in client coordinates.
    // 	// TrackPopupMenuEx requires screen coordinates, so here
    // converts them. 	POINT scrPoint;	// screen 	scrPoint.x = x;
    // 	scrPoint.y = y;
    // 	BOOL rvScr = ::ClientToScreen(hWindow, &scrPoint);
    // 	if (!rvScr)
    // 	{
    // 		// TODO
    // 	}
    //
    // 	BOOL rvPopup = TrackPopupMenuEx(hMenuItem, flags, scrPoint.x,
    // scrPoint.y, hWindow, nullptr); 	if (!rvPopup)
    // 	{
    // 		// TODO
    // 		// should raise an exception when the API fails
    // 	}
    //
    // 	return rvPopup;
}

static iTJSDispatch2 *textToKeycodeMap = nullptr;
static iTJSDispatch2 *keycodeToTextList = nullptr;

static void SetShortCutKeyCode(ttstr text, int key) {
    tTJSVariant vtext(text);
    tTJSVariant vkey(key);
    text.ToLowerCase();
    textToKeycodeMap->PropSet(TJS_MEMBERENSURE, text.c_str(), nullptr, &vkey,
                              textToKeycodeMap);
    tTJSVariant var;
    keycodeToTextList->PropGetByNum(0, key, &var, keycodeToTextList);
    if(var.Type() != tvtString)
        keycodeToTextList->PropSetByNum(TJS_MEMBERENSURE, key, &vtext,
                                        keycodeToTextList);
}

void CreateShortCutKeyCodeTable() {
    textToKeycodeMap = TJSCreateDictionaryObject();
    keycodeToTextList = TJSCreateArrayObject();
    if(!textToKeycodeMap || !keycodeToTextList)
        return;
    for(int key = '0'; key <= 'Z'; ++key) {
        if(key > '9' && key < 'A')
            continue;
        const tjs_char text[] = { static_cast<tjs_char>(key), 0 };
        SetShortCutKeyCode(text, key);
    }
    for(int n = 1; n <= 24; ++n)
        SetShortCutKeyCode(ttstr(TJS_W("F")) + ttstr(n), VK_F1 + n - 1);
    for(int n = 0; n <= 9; ++n)
        SetShortCutKeyCode(ttstr(TJS_W("Num")) + ttstr(n), VK_NUMPAD0 + n);
    static const std::pair<const tjs_char *, int> names[] = {
        { TJS_W("BkSp"), VK_BACK },     { TJS_W("Tab"), VK_TAB },
        { TJS_W("Enter"), VK_RETURN },  { TJS_W("Esc"), VK_ESCAPE },
        { TJS_W("Space"), VK_SPACE },   { TJS_W("PgUp"), VK_PRIOR },
        { TJS_W("PgDn"), VK_NEXT },     { TJS_W("End"), VK_END },
        { TJS_W("Home"), VK_HOME },     { TJS_W("Left"), VK_LEFT },
        { TJS_W("Up"), VK_UP },         { TJS_W("Right"), VK_RIGHT },
        { TJS_W("Down"), VK_DOWN },     { TJS_W("Ins"), VK_INSERT },
        { TJS_W("Del"), VK_DELETE },    { TJS_W("Backspace"), VK_BACK },
        { TJS_W("Return"), VK_RETURN }, { TJS_W("Escape"), VK_ESCAPE },
        { TJS_W("Insert"), VK_INSERT }, { TJS_W("Delete"), VK_DELETE },
        { TJS_W("PageUp"), VK_PRIOR },  { TJS_W("PageDown"), VK_NEXT },
        { TJS_W("-"), VK_OEM_MINUS },   { TJS_W("="), VK_OEM_PLUS },
        { TJS_W(","), VK_OEM_COMMA },   { TJS_W("."), VK_OEM_PERIOD },
        { TJS_W("/"), VK_OEM_2 },       { TJS_W(";"), VK_OEM_1 },
        { TJS_W("["), VK_OEM_4 },       { TJS_W("]"), VK_OEM_6 },
    };
    for(const auto &name : names)
        SetShortCutKeyCode(name.first, name.second);
}

static tjs_uint ParseShortcut(ttstr shortcut, tjs_uint32 &modifiers) {
    shortcut.ToLowerCase();
    const auto text = shortcut.AsU8String();
    std::size_t start = 0;
    for(;;) {
        const auto plus = text.find('+', start);
        const auto token = text.substr(start, plus - start);
        if(token.empty())
            return 0;
        if(plus == std::string::npos) {
            tTJSVariant value;
            if(!textToKeycodeMap ||
               TJS_FAILED(textToKeycodeMap->PropGet(
                   0, ttstr(token.c_str()).c_str(), nullptr, &value,
                   textToKeycodeMap)) ||
               value.Type() != tvtInteger)
                return 0;
            const auto key = value.AsInteger();
            return key > 0 && key <= 255 ? static_cast<tjs_uint>(key) : 0;
        }
        const auto modifier = token == "ctrl" ? TVP_SS_CTRL
            : token == "shift"                ? TVP_SS_SHIFT
            : token == "alt"                  ? TVP_SS_ALT
                                              : 0;
        if(!modifier || (modifiers & modifier))
            return 0;
        modifiers |= modifier;
        start = plus + 1;
    }
}

void tTJSNI_MenuItem::SetShortcut(const ttstr &shortcut) {
    tjs_uint32 modifiers = 0;
    const auto key = ParseShortcut(shortcut, modifiers);
    const auto text = key ? shortcut : ttstr();
    if(Shortcut != text || ShortcutKey != key) {
        Shortcut = text;
        ShortcutKey = key;
        ShortcutModifiers = modifiers;
        Changed();
    }
}

void tTJSNI_MenuItem::GetShortcut(ttstr &shortcut) const {
    shortcut = Shortcut;
}

//---------------------------------------------------------------------------
// tTJSNC_MenuItem::CreateNativeInstance
//---------------------------------------------------------------------------
tTJSNativeInstance *tTJSNC_MenuItem::CreateNativeInstance() {
    return new tTJSNI_MenuItem();
}
//---------------------------------------------------------------------------

//---------------------------------------------------------------------------
// TVPCreateNativeClass_MenuItem
//---------------------------------------------------------------------------
tTJSNativeClass *TVPCreateNativeClass_MenuItem() {
    tTJSNativeClass *cls = new tTJSNC_MenuItem();
    static tjs_uint32 TJS_NCM_CLASSID;
    TJS_NCM_CLASSID = tTJSNC_MenuItem::ClassID;

    //---------------------------------------------------------------------------
    TJS_BEGIN_NATIVE_PROP_DECL(HMENU){
        TJS_BEGIN_NATIVE_PROP_GETTER{ TJS_GET_NATIVE_INSTANCE(
            /*var. name*/ _this, /*var. type*/ tTJSNI_MenuItem);
    if(result)
        *result = (tTVInteger)(void *)_this->GetMenuItemHandleForPlugin();
    return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_PROP_DECL_OUTER(cls, HMENU)
//---------------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(textToKeycode){ TJS_BEGIN_NATIVE_PROP_GETTER{
    if(result) *result = tTJSVariant(textToKeycodeMap, textToKeycodeMap);
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_STATIC_PROP_DECL_OUTER(cls, textToKeycode)
//---------------------------------------------------------------------------
TJS_BEGIN_NATIVE_PROP_DECL(keycodeToText){ TJS_BEGIN_NATIVE_PROP_GETTER{
    if(result) *result = tTJSVariant(keycodeToTextList, keycodeToTextList);
return TJS_S_OK;
}
TJS_END_NATIVE_PROP_GETTER

TJS_DENY_NATIVE_PROP_SETTER
}
TJS_END_NATIVE_STATIC_PROP_DECL_OUTER(cls, keycodeToText)
//---------------------------------------------------------------------------

//    if (!textToKeycodeMap) {
//        CreateShortCutKeyCodeTable();
//
//        tTJSVariant val;
//
//        iTJSDispatch2 * global = TVPGetScriptDispatch();
//
//        {
//            gWindowMenuProperty = new WindowMenuProperty();
//            val = tTJSVariant(gWindowMenuProperty);
//            gWindowMenuProperty->Release();
//            tTJSVariant win;
//            if (TJS_SUCCEEDED(global->PropGet(0, TJS_W("Window"),
//            nullptr, &win, global))) {
//                iTJSDispatch2* obj = win.AsObjectNoAddRef();
//                obj->PropSet(TJS_MEMBERENSURE, TJS_W("menu"),
//                nullptr, &val, obj); win.Clear();
//            }
//            val.Clear();
//
//            //-----------------------------------------------------------------------
//            iTJSDispatch2 * tjsclass =
//            TVPCreateNativeClass_MenuItem(); val =
//            tTJSVariant(tjsclass); tjsclass->Release();
//            global->PropSet(TJS_MEMBERENSURE, TJS_W("MenuItem"),
//            nullptr, &val, global);
//            //-----------------------------------------------------------------------
//
//        }
//
//        global->Release();
//        val.Clear();
//    }

return cls;
}
//---------------------------------------------------------------------------
