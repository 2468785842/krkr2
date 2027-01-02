// macOS (Cocoa) backend for the win32dialog template dialog API.
//
// The TJS plugin (cpp/plugins/win32dialog/main.cpp) owns the Win32-compatible API,
// template storage and message semantics.  This file maps the template to
// native AppKit controls and reports user events through DialogCallback.

#include "Win32DialogBackend.h"
#include "Win32DialogConstants.h"
#include "tjsCommHead.h"

#import <Cocoa/Cocoa.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace krkr::dialog { class MacDialogBackend; }

namespace {
    NSString *ToNSString(const std::string &s) {
        if(s.empty())
            return @"";
        NSString *r = [NSString stringWithUTF8String:s.c_str()];
        return r ? r : @"";
    }
    std::string ToStdString(NSString *s) {
        if(!s)
            return {};
        const char *u = [s UTF8String];
        return u ? std::string(u) : std::string();
    }
    NSString *NSStringFromUTF16(const tjs_char *p) {
        if(!p)
            return @"";
        std::size_t n = 0;
        while(p[n])
            ++n;
        return [NSString stringWithCharacters:reinterpret_cast<const unichar *>(p)
                                       length:n];
    }
    std::string StripMnemonic(const std::string &s) {
        std::string out;
        out.reserve(s.size());
        for(std::size_t i = 0; i < s.size(); ++i) {
            if(s[i] == '&' && i + 1 < s.size() && s[i + 1] != '&') {
                continue;
            }
            out.push_back(s[i]);
        }
        return out;
    }
    NSFont *MakeFont(int pointSize, int weight, bool italic,
                     const std::string &face) {
        const CGFloat size = std::max<CGFloat>(6.0, static_cast<CGFloat>(pointSize) * 4.0 / 3.0);
        NSFont *font = nil;
        if(!face.empty()) {
            NSString *name = ToNSString(face);
            if(name.length)
                font = [NSFont fontWithName:name size:size];
        }
        if(!font) {
            if(weight >= 600)
                font = [NSFont boldSystemFontOfSize:size];
            else
                font = [NSFont systemFontOfSize:size];
        }
        if(italic && font) {
            NSFont *converted = [[NSFontManager sharedFontManager]
                convertFont:font
                toHaveTrait:NSItalicFontMask];
            if(converted)
                font = converted;
        }
        return font;
    }
    NSImage *MakeImage(const krkr::dialog::DialogImage &img) {
        if(img.width <= 0 || img.height <= 0 ||
           img.rgba.size() < static_cast<std::size_t>(img.width) * img.height * 4)
            return nil;
        NSBitmapImageRep *rep = [[NSBitmapImageRep alloc]
            initWithBitmapDataPlanes:NULL
                          pixelsWide:img.width
                          pixelsHigh:img.height
                       bitsPerSample:8
                     samplesPerPixel:4
                            hasAlpha:YES
                            isPlanar:NO
                      colorSpaceName:NSCalibratedRGBColorSpace
                        bitmapFormat:NSBitmapFormatAlphaNonpremultiplied
                         bytesPerRow:img.width * 4
                        bitsPerPixel:32];
        if(!rep)
            return nil;
        unsigned char *dst = [rep bitmapData];
        const std::size_t rowBytes = static_cast<std::size_t>(img.width) * 4;
        for(int y = 0; y < img.height; ++y) {
            std::memcpy(dst + static_cast<std::size_t>(y) * rowBytes,
                        img.rgba.data() + static_cast<std::size_t>(y) * rowBytes,
                        rowBytes);
        }
        NSImage *image = [[NSImage alloc]
            initWithSize:NSMakeSize(img.width, img.height)];
        [image addRepresentation:rep];
        return image;
    }
} // namespace

struct MacItem {
    krkr::dialog::DialogItemTemplate templ;
    krkr::dialog::ItemType type = krkr::dialog::ItemType::Unknown;
    int style = 0;
    int exStyle = 0;
    int px = 0;
    int py = 0;
    int pw = 0;
    int ph = 0;
    bool enabled = true;
    void *view = nullptr; // __unsafe_unretained NSView*
    int editLimit = -1;
    int editSelStart = 0;
    int editSelEnd = 0;
    std::vector<std::string> list;
    std::vector<std::string> columns;
    std::vector<std::vector<std::string>> rows;
    int sel = -1;
    int rangeMin = 0;
    int rangeMax = 100;
    int pos = 0;
    int ticFreq = 0;
    int listSel = -1;
    int listViewSel = -1;
};

@interface KWin32DialogController : NSObject <NSWindowDelegate,
                                               NSTextFieldDelegate,
                                               NSTextViewDelegate,
                                               NSTableViewDataSource,
                                               NSTableViewDelegate,
                                               NSComboBoxDelegate>
{
@public
    krkr::dialog::MacDialogBackend *backend;
    NSWindow *window;
    NSView *content;
}
@end

@interface KWin32DialogContentView : NSView
@end

namespace krkr::dialog {
class MacDialogBackend final : public DialogBackend {
public:
    MacDialogBackend() = default;
    ~MacDialogBackend() override { Destroy(); }

    bool Create(const krkr::dialog::DialogTemplate &templ,
                krkr::dialog::DialogCallback *callback) override;
    int Open(bool modeless) override;
    void Close(int id) override;
    void Show(int cmdShow) override;
    void Destroy() override;
    bool IsValid() const override { return created_ && !closed_; }
    void Pump() override {}

    void SetWindowPos(int x, int y) override;
    void SetWindowSize(int w, int h) override;
    void SetActive() override;
    int GetLeft() const override;
    int GetTop() const override;
    int GetWidth() const override;
    int GetHeight() const override;
    krkr::dialog::DialogRect GetWindowRect() const override;
    krkr::dialog::DialogRect GetClientRect() const override;
    void SetIcon(const krkr::dialog::DialogImage &image) override;
    void GetBaseUnits(int &h, int &v) const override;
    krkr::dialog::DialogRect MapRect(const krkr::dialog::DialogRect &r) const override;

    std::string GetItemText(int id) const override;
    void SetItemText(int id, const std::string &text) override;
    int GetItemInt(int id) const override;
    void SetItemInt(int id, int value) override;
    bool GetItemEnabled(int id) const override;
    void SetItemEnabled(int id, bool enabled) override;
    void SetItemFocus(int id) override;
    void SetItemPos(int id, int x, int y) override;
    void SetItemSize(int id, int w, int h) override;
    krkr::dialog::DialogRect GetItemRect(int id) const override;
    void SetItemBitmap(int id, const krkr::dialog::DialogImage &image) override;
    void SetItemLong(int id, int index, long value) override;
    long GetItemLong(int id, int index) const override;
    std::string GetItemClassName(int id) const override;
    bool IsExistentItem(int id) const override;
    void LockItemUpdate(int id) override {}
    void UnlockItemUpdate() override {}
    void InvalidateRect(const krkr::dialog::DialogRect &rect, bool erase) override;
    void InvalidateAll(bool erase) override;
    long SendItemMessage(int id, unsigned msg, std::uintptr_t wparam,
                         std::uintptr_t lparam,
                         const std::string *stringParam) override;

    bool OpenProgress(const std::string &title, int prgid, bool appDisable,
                      bool breathe, bool activate) override;
    void CloseProgress() override;
    void SetProgressValue(double value) override;
    double GetProgressValue() const override;
    void SetProgressCanceled(bool canceled) override;
    bool GetProgressCanceled() const override;
    bool IsProgress() const override { return progressWindow_ != nullptr; }

    // Called by the Objective-C controller.
    void HandleButton(int id);
    void HandleTextChanged(int id);
    void HandleTextAction(int id);
    void HandleComboChanged(int id);
    void HandleSlider(int id);
    void HandleTableSelection(int id);
    void HandleTableDoubleClick(int id);
    void HandleWindowClose();
    void HandleEscape();
    int IdForView(NSView *view) const;
    NSString *TableText(NSInteger tag, NSInteger row, NSInteger column) const;
    NSInteger TableRowCount(NSInteger tag) const;
    NSInteger TableColumnCount(NSInteger tag) const;

private:
    int DluToPxX(int dlu) const { return (dlu * baseX_ + 2) / 4; }
    int DluToPxY(int dlu) const { return (dlu * baseY_ + 4) / 8; }
    NSRect FrameFromTopLeft(int x, int y, int w, int h) const;
    MacItem *Find(int id);
    const MacItem *Find(int id) const;
    NSView *ViewOf(const MacItem &item) const {
        return (__bridge NSView *)item.view;
    }
    void ApplyCheck(int id, int state);
    void ReloadTable(int id);
    void SetEditText(const MacItem &item, const std::string &text);
    void CallCommand(int id, int code);
    void CallNotify(int id, int code);
    void CloseInternal(int id, bool stopModal);

    krkr::dialog::DialogTemplate templ_;
    krkr::dialog::DialogCallback *callback_ = nullptr;
    void *controller_ = nullptr; // retained KWin32DialogController*
    void *content_ = nullptr; // content view (retained by window)
    void *window_ = nullptr; // NSWindow*
    std::vector<MacItem> items_;
    std::unordered_map<int, std::size_t> idIndex_;
    int baseX_ = 8;
    int baseY_ = 16;
    int clientW_ = 200;
    int clientH_ = 200;
    int left_ = 0;
    int top_ = 0;
    bool created_ = false;
    bool closed_ = false;
    bool modal_ = false;
    int result_ = 0;
    int focusedId_ = 0;

    void *progressWindow_ = nullptr;
    void *progressIndicator_ = nullptr;
    double progressValue_ = 0;
    bool progressCanceled_ = false;
    int progressId_ = 0;
};
} // namespace krkr::dialog

@implementation KWin32DialogController
- (void)buttonAction:(id)sender {
    if(backend)
        backend->HandleButton(static_cast<int>([sender tag]));
}
- (void)textFieldAction:(id)sender {
    if(backend)
        backend->HandleTextAction(static_cast<int>([sender tag]));
}
- (void)controlTextDidChange:(NSNotification *)notification {
    if(backend)
        backend->HandleTextChanged(
            static_cast<int>([[notification object] tag]));
}
- (void)textDidChange:(NSNotification *)notification {
    if(backend)
        backend->HandleTextChanged(
            backend->IdForView([notification object]));
}
- (void)comboAction:(id)sender {
    if(backend)
        backend->HandleComboChanged(static_cast<int>([sender tag]));
}
- (void)comboBoxSelectionDidChange:(NSNotification *)notification {
    if(backend)
        backend->HandleComboChanged(
            static_cast<int>([[notification object] tag]));
}
- (void)sliderAction:(id)sender {
    if(backend)
        backend->HandleSlider(static_cast<int>([sender tag]));
}
- (void)tableViewSelectionDidChange:(NSNotification *)notification {
    NSTableView *table = [notification object];
    if(backend)
        backend->HandleTableSelection(static_cast<int>([table tag]));
}
- (void)tableViewDoubleClick:(id)sender {
    if(backend)
        backend->HandleTableDoubleClick(static_cast<int>([sender tag]));
}
- (NSInteger)numberOfRowsInTableView:(NSTableView *)tableView {
    if(!backend)
        return 0;
    return backend->TableRowCount([tableView tag]);
}
- (id)tableView:(NSTableView *)tableView
    objectValueForTableColumn:(NSTableColumn *)tableColumn
                          row:(NSInteger)row {
    if(!backend)
        return @"";
    const NSInteger col = [tableView tableColumns].count > 1
        ? [[tableView tableColumns] indexOfObject:tableColumn]
        : 0;
    return backend->TableText([tableView tag], row, col);
}
- (BOOL)windowShouldClose:(NSWindow *)sender {
    (void)sender;
    if(backend)
        backend->HandleWindowClose();
    return NO;
}
- (void)windowDidResize:(NSNotification *)notification {
    (void)notification;
}
@end

@implementation KWin32DialogContentView
- (void)cancelOperation:(id)sender {
    (void)sender;
    id d = [self.window delegate];
    if([d isKindOfClass:[KWin32DialogController class]]) {
        KWin32DialogController *c = (KWin32DialogController *)d;
        if(c->backend)
            c->backend->HandleEscape();
    }
}
- (BOOL)acceptsFirstResponder {
    return YES;
}
@end

namespace krkr::dialog {

    // ------------------------------------------------------------------
    // helpers
    // ------------------------------------------------------------------
    NSRect MacDialogBackend::FrameFromTopLeft(int x, int y, int w, int h) const {
        return NSMakeRect(x, clientH_ - (y + h), std::max(1, w),
                          std::max(1, h));
    }

    MacItem *MacDialogBackend::Find(int id) {
        if(id <= 0)
            return nullptr;
        auto it = idIndex_.find(id);
        if(it == idIndex_.end())
            return nullptr;
        return &items_[it->second];
    }
    const MacItem *MacDialogBackend::Find(int id) const {
        if(id <= 0)
            return nullptr;
        auto it = idIndex_.find(id);
        if(it == idIndex_.end())
            return nullptr;
        return &items_[it->second];
    }

    void MacDialogBackend::CallCommand(int id, int code) {
        if(!callback_)
            return;
        const long wp = static_cast<long>(id) |
            (static_cast<long>(code) << 16);
        callback_->OnCommand(win32::WM_COMMAND, wp, 0);
    }
    void MacDialogBackend::CallNotify(int id, int code) {
        if(!callback_)
            return;
        callback_->OnNotify(0, id, code, 0);
    }

    void MacDialogBackend::CloseInternal(int id, bool stopModal) {
        result_ = id;
        closed_ = true;
        NSWindow *win = (__bridge NSWindow *)window_;
        if(win)
            [win orderOut:nil];
        if(stopModal && modal_)
            [NSApp stopModalWithCode:id];
    }

    // ------------------------------------------------------------------
    // Create / lifecycle
    // ------------------------------------------------------------------
    bool MacDialogBackend::Create(const DialogTemplate &templ,
                                  DialogCallback *callback) {
        Destroy();
        templ_ = templ;
        callback_ = callback;
        baseX_ = 8;
        baseY_ = 16;
        clientW_ = std::max(80, DluToPxX(templ_.cx));
        clientH_ = std::max(40, DluToPxY(templ_.cy));
        left_ = templ_.x;
        top_ = templ_.y;
        items_.clear();
        idIndex_.clear();

        KWin32DialogController *ctrl = [[KWin32DialogController alloc] init];
        ctrl->backend = this;
        controller_ = (__bridge_retained void *)ctrl;

        NSRect contentRect = NSMakeRect(0, 0, clientW_, clientH_);
        NSWindowStyleMask mask = NSWindowStyleMaskTitled |
            NSWindowStyleMaskClosable;
        NSWindow *win = [[NSWindow alloc] initWithContentRect:contentRect
                                                    styleMask:mask
                                                      backing:NSBackingStoreBuffered
                                                        defer:NO];
        if(!win) {
            Destroy();
            return false;
        }
        [win setTitle:ToNSString(templ_.title.empty() ? "Dialog" : templ_.title)];
        [win setReleasedWhenClosed:NO];
        [win setDelegate:ctrl];
        [win setBackgroundColor:[NSColor windowBackgroundColor]];
        KWin32DialogContentView *content =
            [[KWin32DialogContentView alloc] initWithFrame:contentRect];
        [content setAutoresizingMask:NSViewWidthSizable | NSViewHeightSizable];
        [content setWantsLayer:YES];
        [win setContentView:content];
        ctrl->window = win;
        ctrl->content = content;
        [win setAutorecalculatesKeyViewLoop:YES];
        window_ = (__bridge void *)win;
        content_ = (__bridge void *)content;

        NSFont *font = MakeFont(templ_.pointSize, templ_.weight, templ_.italic,
                                templ_.typeFace);

        for(const auto &it : templ_.items) {
            MacItem item;
            item.templ = it;
            item.style = it.style;
            item.exStyle = it.exStyle;
            item.type = it.type;
            item.px = DluToPxX(it.x);
            item.py = DluToPxY(it.y);
            item.pw = std::max(1, DluToPxX(it.cx));
            item.ph = std::max(1, DluToPxY(it.cy));
            item.enabled = (it.style & win32::WS_DISABLED) == 0;
            NSRect frame = FrameFromTopLeft(item.px, item.py, item.pw, item.ph);
            NSView *view = nil;
            const std::string text = StripMnemonic(it.text);

            switch(item.type) {
                case ItemType::GroupBox: {
                    NSBox *box = [[NSBox alloc] initWithFrame:frame];
                    [box setTitle:ToNSString(text)];
                    [box setTitleFont:font];
                    [box setTitlePosition:NSAtTop];
                    [box setBoxType:NSBoxPrimary];
                    [box setBorderType:NSLineBorder];
                    [box setTransparent:YES];
                    [box setContentViewMargins:NSMakeSize(0, 0)];
                    view = box;
                    break;
                }
                case ItemType::CheckBox:
                case ItemType::Radio: {
                    NSButton *btn = [NSButton buttonWithTitle:ToNSString(text)
                                                       target:ctrl
                                                       action:@selector(buttonAction:)];
                    if(item.type == ItemType::CheckBox)
                        [btn setButtonType:NSButtonTypeSwitch];
                    else
                        [btn setButtonType:NSButtonTypeRadio];
                    [btn setFont:font];
                    [btn setTag:it.id];
                    [btn setFrame:frame];
                    [btn setState:NSControlStateValueOff];
                    [btn setEnabled:item.enabled];
                    view = btn;
                    break;
                }
                case ItemType::Button: {
                    NSButton *btn = [NSButton buttonWithTitle:ToNSString(text)
                                                       target:ctrl
                                                       action:@selector(buttonAction:)];
                    [btn setBezelStyle:NSBezelStyleRounded];
                    [btn setFont:font];
                    [btn setTag:it.id];
                    [btn setFrame:frame];
                    [btn setEnabled:item.enabled];
                    if(it.style & win32::BS_DEFPUSHBUTTON)
                        [btn setKeyEquivalent:@"\r"];
                    if(it.id == win32::IDCANCEL)
                        [btn setKeyEquivalent:@"\x1b"];
                    view = btn;
                    break;
                }
                case ItemType::Edit: {
                    const bool multiline =
                        (it.style & win32::ES_MULTILINE) != 0;
                    const bool readonly =
                        (it.style & win32::ES_READONLY) != 0;
                    if(multiline) {
                        NSScrollView *scroll =
                            [[NSScrollView alloc] initWithFrame:frame];
                        [scroll setBorderType:NSBezelBorder];
                        [scroll setHasVerticalScroller:YES];
                        [scroll setHasHorizontalScroller:NO];
                        [scroll setAutohidesScrollers:YES];
                        [scroll setDrawsBackground:YES];
                        [scroll setBackgroundColor:[NSColor textBackgroundColor]];
                        NSTextView *tv = [[NSTextView alloc]
                            initWithFrame:NSMakeRect(0, 0, item.pw, item.ph)];
                        [tv setRichText:NO];
                        [tv setFont:font];
                        [tv setString:ToNSString(it.text)];
                        [tv setEditable:!readonly];
                        [tv setSelectable:YES];
                        [tv setDrawsBackground:YES];
                        [tv setBackgroundColor:readonly
                            ? [NSColor controlBackgroundColor]
                            : [NSColor textBackgroundColor]];
                        [tv setTextColor:[NSColor textColor]];
                        [tv setDelegate:ctrl];
                        [tv setIdentifier:[NSString stringWithFormat:@"%d", it.id]];
                        [tv setHorizontallyResizable:NO];
                        [tv setVerticallyResizable:YES];
                        [tv setAutoresizingMask:NSViewWidthSizable];
                        [[tv textContainer] setWidthTracksTextView:YES];
                        [[tv textContainer]
                            setContainerSize:NSMakeSize(item.pw, CGFLOAT_MAX)];
                        [tv setMinSize:NSMakeSize(0, item.ph)];
                        [tv setMaxSize:NSMakeSize(item.pw, CGFLOAT_MAX)];
                        [scroll setDocumentView:tv];
                        view = scroll;
                    } else {
                        NSTextField *tf;
                        if(it.style & win32::ES_PASSWORD)
                            tf = [[NSSecureTextField alloc]
                                initWithFrame:frame];
                        else
                            tf = [[NSTextField alloc] initWithFrame:frame];
                        [tf setStringValue:ToNSString(it.text)];
                        [tf setFont:font];
                        [tf setEditable:!readonly];
                        [tf setSelectable:YES];
                        [tf setBezeled:YES];
                        [tf setDrawsBackground:YES];
                        [tf setBackgroundColor:readonly
                            ? [NSColor controlBackgroundColor]
                            : [NSColor textBackgroundColor]];
                        [tf setDelegate:ctrl];
                        [tf setTarget:ctrl];
                        [tf setAction:@selector(textFieldAction:)];
                        [tf setTag:it.id];
                        if(it.style & win32::ES_CENTER)
                            [tf setAlignment:NSTextAlignmentCenter];
                        else if(it.style & win32::ES_RIGHT)
                            [tf setAlignment:NSTextAlignmentRight];
                        else
                            [tf setAlignment:NSTextAlignmentLeft];
                        view = tf;
                    }
                    break;
                }
                case ItemType::Static: {
                    const int kind = it.style & win32::SS_TYPEMASK;
                    if(kind == win32::SS_BITMAP || kind == win32::SS_ICON) {
                        NSImageView *iv = [[NSImageView alloc] initWithFrame:frame];
                        [iv setImageScaling:NSImageScaleProportionallyUpOrDown];
                        [iv setImageAlignment:NSImageAlignCenter];
                        [iv setEditable:NO];
                        [iv setAnimates:NO];
                        [iv setEnabled:item.enabled];
                        view = iv;
                    } else {
                        NSTextField *tf = [[NSTextField alloc] initWithFrame:frame];
                        [tf setStringValue:ToNSString(it.text)];
                        [tf setEditable:NO];
                        [tf setSelectable:NO];
                        [tf setBezeled:NO];
                        [tf setBordered:NO];
                        [tf setDrawsBackground:NO];
                        [tf setFont:font];
                        [tf setTextColor:item.enabled
                            ? [NSColor labelColor]
                            : [NSColor disabledControlTextColor]];
                        [tf setAlignment:(it.style & win32::SS_CENTER)
                            ? NSTextAlignmentCenter
                            : ((it.style & win32::SS_RIGHT)
                                ? NSTextAlignmentRight
                                : NSTextAlignmentLeft)];
                        [[tf cell] setWraps:YES];
                        [[tf cell] setLineBreakMode:NSLineBreakByWordWrapping];
                        [tf setUsesSingleLineMode:NO];
                        [tf setMaximumNumberOfLines:0];
                        [tf setEnabled:item.enabled];
                        view = tf;
                    }
                    break;
                }
                case ItemType::ListBox: {
                    NSScrollView *scroll =
                        [[NSScrollView alloc] initWithFrame:frame];
                    [scroll setBorderType:NSBezelBorder];
                    [scroll setHasVerticalScroller:YES];
                    [scroll setHasHorizontalScroller:NO];
                    [scroll setAutohidesScrollers:YES];
                    [scroll setDrawsBackground:YES];
                    [scroll setBackgroundColor:[NSColor textBackgroundColor]];
                    NSTableView *table =
                        [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, item.pw, item.ph)];
                    NSTableColumn *col = [[NSTableColumn alloc]
                        initWithIdentifier:@"item"];
                    [col setWidth:std::max<CGFloat>(40, item.pw - 18)];
                    [table addTableColumn:col];
                    [table setHeaderView:nil];
                    [table setDataSource:ctrl];
                    [table setDelegate:ctrl];
                    [table setTag:it.id];
                    [table setAllowsMultipleSelection:
                        (it.style & (win32::LBS_MULTIPLESEL | win32::LBS_EXTENDEDSEL)) != 0];
                    [table setAllowsEmptySelection:YES];
                    [table setUsesAlternatingRowBackgroundColors:NO];
                    [table setRowHeight:std::max<CGFloat>(16, std::ceil([font pointSize] * 1.5))];
                    [table setDoubleAction:@selector(tableViewDoubleClick:)];
                    [table setTarget:ctrl];
                    [scroll setDocumentView:table];
                    [table setEnabled:item.enabled];
                    view = scroll;
                    break;
                }
                case ItemType::ComboBox: {
                    NSComboBox *combo = [[NSComboBox alloc] initWithFrame:frame];
                    [combo setFont:font];
                    [combo setTag:it.id];
                    [combo setDelegate:ctrl];
                    [combo setTarget:ctrl];
                    [combo setAction:@selector(comboAction:)];
                    if(it.style & win32::CBS_DROPDOWNLIST) {
                        [combo setEditable:NO];
                        [combo setSelectable:NO];
                    }
                    [combo setNumberOfVisibleItems:8];
                    [combo setEnabled:item.enabled];
                    view = combo;
                    break;
                }
                case ItemType::TrackBar: {
                    NSSlider *slider = [[NSSlider alloc] initWithFrame:frame];
                    [slider setMinValue:0];
                    [slider setMaxValue:100];
                    [slider setDoubleValue:0];
                    [slider setContinuous:YES];
                    [slider setTag:it.id];
                    [slider setTarget:ctrl];
                    [slider setAction:@selector(sliderAction:)];
                    [slider setEnabled:item.enabled];
                    view = slider;
                    break;
                }
                case ItemType::ListView: {
                    NSScrollView *scroll =
                        [[NSScrollView alloc] initWithFrame:frame];
                    [scroll setBorderType:NSBezelBorder];
                    [scroll setHasVerticalScroller:YES];
                    [scroll setHasHorizontalScroller:YES];
                    [scroll setAutohidesScrollers:YES];
                    [scroll setDrawsBackground:YES];
                    [scroll setBackgroundColor:[NSColor textBackgroundColor]];
                    NSTableView *table =
                        [[NSTableView alloc] initWithFrame:NSMakeRect(0, 0, item.pw, item.ph)];
                    [table setDataSource:ctrl];
                    [table setDelegate:ctrl];
                    [table setTag:it.id];
                    [table setAllowsMultipleSelection:NO];
                    [table setUsesAlternatingRowBackgroundColors:NO];
                    [table setRowHeight:std::max<CGFloat>(16, std::ceil([font pointSize] * 1.5))];
                    if(it.style & win32::LVS_EX_GRIDLINES)
                        [table setGridStyleMask:NSTableViewSolidHorizontalGridLineMask |
                                              NSTableViewSolidVerticalGridLineMask];
                    [scroll setDocumentView:table];
                    view = scroll;
                    break;
                }
                case ItemType::ScrollBar: {
                    NSScroller *scroller = [[NSScroller alloc]
                        initWithFrame:frame];
                    [scroller setTag:it.id];
                    [scroller setEnabled:item.enabled];
                    view = scroller;
                    break;
                }
                default:
                    break;
            }
            if(!view)
                continue;
            item.view = (__bridge void *)view;
            [view setAutoresizingMask:NSViewMinYMargin | NSViewMaxXMargin];
            [content addSubview:view];
            const std::size_t index = items_.size();
            if(it.id > 0)
                idIndex_[it.id] = index;
            items_.push_back(item);
        }
        created_ = true;
        closed_ = false;
        result_ = 0;
        focusedId_ = 0;
        return true;
    }

    int MacDialogBackend::Open(bool modeless) {
        if(!created_ || !window_)
            return 0;
        modal_ = !modeless;
        closed_ = false;
        result_ = 0;
        NSWindow *win = (__bridge NSWindow *)window_;
        if(callback_)
            callback_->OnInit(win32::WM_INITDIALOG, 0, 0);
        if(closed_) {
            modal_ = false;
            return result_;
        }
        [NSApp activateIgnoringOtherApps:YES];
        if(focusedId_ > 0)
            SetItemFocus(focusedId_);
        [win makeKeyAndOrderFront:nil];
        if(modeless)
            return 0;
        const int r = static_cast<int>([NSApp runModalForWindow:win]);
        [win orderOut:nil];
        closed_ = true;
        modal_ = false;
        return r;
    }

    void MacDialogBackend::Close(int id) {
        CloseInternal(id, true);
    }

    void MacDialogBackend::Show(int cmdShow) {
        NSWindow *win = (__bridge NSWindow *)window_;
        if(!win)
            return;
        if(cmdShow == win32::SW_HIDE)
            [win orderOut:nil];
        else
            [win makeKeyAndOrderFront:nil];
    }

    void MacDialogBackend::Destroy() {
        callback_ = nullptr;
        if(progressWindow_) {
            NSWindow *pw = (__bridge NSWindow *)progressWindow_;
            [pw orderOut:nil];
            [pw close];
            progressWindow_ = nullptr;
            progressIndicator_ = nullptr;
        }
        if(window_) {
            NSWindow *win = (__bridge NSWindow *)window_;
            [win setDelegate:nil];
            [win orderOut:nil];
            [win close];
            window_ = nullptr;
            content_ = nullptr;
        }
        if(controller_) {
            KWin32DialogController *ctrl =
                (__bridge_transfer KWin32DialogController *)controller_;
            ctrl->backend = nullptr;
            (void)ctrl;
            controller_ = nullptr;
        }
        items_.clear();
        idIndex_.clear();
        created_ = false;
        closed_ = true;
        modal_ = false;
    }

    // ------------------------------------------------------------------
    // window geometry
    // ------------------------------------------------------------------
    void MacDialogBackend::SetWindowPos(int x, int y) {
        left_ = x;
        top_ = y;
        NSWindow *win = (__bridge NSWindow *)window_;
        if(!win)
            return;
        NSScreen *screen = [NSScreen mainScreen];
        const CGFloat screenH = screen ? screen.frame.size.height : 1080.0;
        NSRect frame = [win frame];
        frame.origin.x = x;
        frame.origin.y = screenH - y - frame.size.height;
        [win setFrameOrigin:frame.origin];
    }
    void MacDialogBackend::SetWindowSize(int w, int h) {
        clientW_ = std::max(1, w);
        clientH_ = std::max(1, h);
        NSWindow *win = (__bridge NSWindow *)window_;
        if(win)
            [win setContentSize:NSMakeSize(clientW_, clientH_)];
    }
    void MacDialogBackend::SetActive() {
        NSWindow *win = (__bridge NSWindow *)window_;
        if(win) {
            [NSApp activateIgnoringOtherApps:YES];
            [win makeKeyAndOrderFront:nil];
        }
    }
    int MacDialogBackend::GetLeft() const {
        NSWindow *win = (__bridge NSWindow *)window_;
        if(!win)
            return left_;
        NSScreen *screen = [NSScreen mainScreen];
        const CGFloat screenH = screen ? screen.frame.size.height : 1080.0;
        NSRect frame = [win frame];
        return static_cast<int>(frame.origin.x);
    }
    int MacDialogBackend::GetTop() const {
        NSWindow *win = (__bridge NSWindow *)window_;
        if(!win)
            return top_;
        NSScreen *screen = [NSScreen mainScreen];
        const CGFloat screenH = screen ? screen.frame.size.height : 1080.0;
        NSRect frame = [win frame];
        return static_cast<int>(screenH - (frame.origin.y + frame.size.height));
    }
    int MacDialogBackend::GetWidth() const {
        NSWindow *win = (__bridge NSWindow *)window_;
        return win ? static_cast<int>([win frame].size.width) : clientW_;
    }
    int MacDialogBackend::GetHeight() const {
        NSWindow *win = (__bridge NSWindow *)window_;
        return win ? static_cast<int>([win frame].size.height) : clientH_;
    }
    DialogRect MacDialogBackend::GetWindowRect() const {
        const int l = GetLeft(), t = GetTop();
        return { l, t, l + GetWidth(), t + GetHeight() };
    }
    DialogRect MacDialogBackend::GetClientRect() const {
        NSWindow *win = (__bridge NSWindow *)window_;
        if(!win)
            return { 0, 0, clientW_, clientH_ };
        NSRect r = [[win contentView] frame];
        return { 0, 0, static_cast<int>(r.size.width),
                 static_cast<int>(r.size.height) };
    }
    void MacDialogBackend::SetIcon(const DialogImage &image) {
        NSImage *img = MakeImage(image);
        if(img)
            [NSApp setApplicationIconImage:img];
    }
    void MacDialogBackend::GetBaseUnits(int &h, int &v) const {
        h = baseX_;
        v = baseY_;
    }
    DialogRect MacDialogBackend::MapRect(const DialogRect &r) const {
        return { DluToPxX(r.left), DluToPxY(r.top), DluToPxX(r.right),
                 DluToPxY(r.bottom) };
    }

    // ------------------------------------------------------------------
    // item access
    // ------------------------------------------------------------------
    void MacDialogBackend::SetEditText(const MacItem &item,
                                       const std::string &text) {
        NSView *v = ViewOf(item);
        if(!v)
            return;
        if([v isKindOfClass:[NSScrollView class]]) {
            NSView *doc = [(NSScrollView *)v documentView];
            if([doc isKindOfClass:[NSTextView class]])
                [(NSTextView *)doc setString:ToNSString(text)];
        } else if([v isKindOfClass:[NSTextField class]]) {
            [(NSTextField *)v setStringValue:ToNSString(text)];
        } else if([v isKindOfClass:[NSComboBox class]]) {
            [(NSComboBox *)v setStringValue:ToNSString(text)];
        }
    }

    std::string MacDialogBackend::GetItemText(int id) const {
        const MacItem *item = Find(id);
        if(!item || !item->view)
            return {};
        NSView *v = ViewOf(*item);
        switch(item->type) {
            case ItemType::Button:
            case ItemType::CheckBox:
            case ItemType::Radio:
                if([v isKindOfClass:[NSButton class]])
                    return ToStdString([(NSButton *)v title]);
                break;
            case ItemType::GroupBox:
                if([v isKindOfClass:[NSBox class]])
                    return ToStdString([(NSBox *)v title]);
                break;
            case ItemType::Edit:
                if([v isKindOfClass:[NSScrollView class]]) {
                    NSView *doc = [(NSScrollView *)v documentView];
                    if([doc isKindOfClass:[NSTextView class]])
                        return ToStdString([(NSTextView *)doc string]);
                } else if([v isKindOfClass:[NSTextField class]]) {
                    return ToStdString([(NSTextField *)v stringValue]);
                }
                break;
            case ItemType::Static:
                if([v isKindOfClass:[NSTextField class]])
                    return ToStdString([(NSTextField *)v stringValue]);
                break;
            case ItemType::ComboBox:
                if([v isKindOfClass:[NSComboBox class]])
                    return ToStdString([(NSComboBox *)v stringValue]);
                break;
            case ItemType::ListBox:
                if(item->sel >= 0 &&
                   item->sel < static_cast<int>(item->list.size()))
                    return item->list[item->sel];
                break;
            case ItemType::ListView:
                if(item->listViewSel >= 0 &&
                   item->listViewSel < static_cast<int>(item->rows.size())) {
                    const auto &row = item->rows[item->listViewSel];
                    if(!row.empty())
                        return row[0];
                }
                break;
            default:
                break;
        }
        return {};
    }
    void MacDialogBackend::SetItemText(int id, const std::string &text) {
        MacItem *item = Find(id);
        if(!item || !item->view)
            return;
        NSView *v = ViewOf(*item);
        switch(item->type) {
            case ItemType::Button:
            case ItemType::CheckBox:
            case ItemType::Radio:
                if([v isKindOfClass:[NSButton class]])
                    [(NSButton *)v setTitle:ToNSString(text)];
                break;
            case ItemType::GroupBox:
                if([v isKindOfClass:[NSBox class]])
                    [(NSBox *)v setTitle:ToNSString(text)];
                break;
            case ItemType::Edit:
                SetEditText(*item, text);
                break;
            case ItemType::Static:
                if([v isKindOfClass:[NSTextField class]])
                    [(NSTextField *)v setStringValue:ToNSString(text)];
                break;
            case ItemType::ComboBox:
                if([v isKindOfClass:[NSComboBox class]])
                    [(NSComboBox *)v setStringValue:ToNSString(text)];
                break;
            default:
                break;
        }
    }
    int MacDialogBackend::GetItemInt(int id) const {
        const std::string s = GetItemText(id);
        if(s.empty())
            return 0;
        try {
            return std::stoi(s);
        } catch(...) {
            return 0;
        }
    }
    void MacDialogBackend::SetItemInt(int id, int value) {
        SetItemText(id, std::to_string(value));
    }
    bool MacDialogBackend::GetItemEnabled(int id) const {
        const MacItem *item = Find(id);
        return item ? item->enabled : false;
    }
    void MacDialogBackend::SetItemEnabled(int id, bool enabled) {
        MacItem *item = Find(id);
        if(!item)
            return;
        item->enabled = enabled;
        NSView *v = ViewOf(*item);
        if([v isKindOfClass:[NSControl class]])
            [(NSControl *)v setEnabled:enabled ? YES : NO];
    }
    void MacDialogBackend::SetItemFocus(int id) {
        MacItem *item = Find(id);
        if(!item)
            return;
        focusedId_ = id;
        NSWindow *win = (__bridge NSWindow *)window_;
        if(!win || !item->view)
            return;
        NSView *v = ViewOf(*item);
        NSView *target = v;
        if([v isKindOfClass:[NSScrollView class]]) {
            NSView *doc = [(NSScrollView *)v documentView];
            if(doc)
                target = doc;
        }
        [win makeFirstResponder:target];
    }
    void MacDialogBackend::SetItemPos(int id, int x, int y) {
        MacItem *item = Find(id);
        if(!item)
            return;
        item->px = x;
        item->py = y;
        NSView *v = ViewOf(*item);
        if(!v)
            return;
        NSRect frame = FrameFromTopLeft(x, y, item->pw, item->ph);
        [v setFrameOrigin:frame.origin];
    }
    void MacDialogBackend::SetItemSize(int id, int w, int h) {
        MacItem *item = Find(id);
        if(!item)
            return;
        item->pw = std::max(1, w);
        item->ph = std::max(1, h);
        NSView *v = ViewOf(*item);
        if(!v)
            return;
        NSRect frame = FrameFromTopLeft(item->px, item->py, item->pw, item->ph);
        [v setFrame:frame];
    }
    DialogRect MacDialogBackend::GetItemRect(int id) const {
        const MacItem *item = Find(id);
        if(!item)
            return {};
        return { item->px, item->py, item->px + item->pw,
                 item->py + item->ph };
    }
    void MacDialogBackend::SetItemBitmap(int id, const DialogImage &image) {
        MacItem *item = Find(id);
        if(!item)
            return;
        NSImage *img = MakeImage(image);
        if(!img)
            return;
        NSView *v = ViewOf(*item);
        if([v isKindOfClass:[NSImageView class]]) {
            [(NSImageView *)v setImage:img];
        } else if([v isKindOfClass:[NSButton class]]) {
            [(NSButton *)v setImage:img];
            [(NSButton *)v setImagePosition:NSImageOnly];
        }
    }
    void MacDialogBackend::SetItemLong(int id, int index, long value) {
        MacItem *item = Find(id);
        if(!item)
            return;
        if(index == win32::GWL_STYLE)
            item->style = static_cast<int>(value);
        else if(index == win32::GWL_EXSTYLE)
            item->exStyle = static_cast<int>(value);
    }
    long MacDialogBackend::GetItemLong(int id, int index) const {
        const MacItem *item = Find(id);
        if(!item)
            return 0;
        if(index == win32::GWL_STYLE)
            return item->style;
        if(index == win32::GWL_EXSTYLE)
            return item->exStyle;
        return 0;
    }
    std::string MacDialogBackend::GetItemClassName(int id) const {
        const MacItem *item = Find(id);
        return item ? item->templ.windowClass : std::string();
    }
    bool MacDialogBackend::IsExistentItem(int id) const {
        return Find(id) != nullptr;
    }
    void MacDialogBackend::InvalidateRect(const DialogRect &, bool) {
        NSView *content = (__bridge NSView *)content_;
        if(content)
            [content setNeedsDisplay:YES];
    }
    void MacDialogBackend::InvalidateAll(bool) {
        NSView *content = (__bridge NSView *)content_;
        if(content)
            [content setNeedsDisplay:YES];
    }

    // ------------------------------------------------------------------
    // table helpers
    // ------------------------------------------------------------------
    NSString *MacDialogBackend::TableText(NSInteger tag, NSInteger row,
                                          NSInteger column) const {
        const MacItem *item = Find(static_cast<int>(tag));
        if(!item)
            return @"";
        if(item->type == ItemType::ListBox) {
            if(row >= 0 && row < static_cast<NSInteger>(item->list.size()))
                return ToNSString(item->list[static_cast<std::size_t>(row)]);
        } else if(item->type == ItemType::ListView) {
            if(row >= 0 && row < static_cast<NSInteger>(item->rows.size())) {
                const auto &r = item->rows[static_cast<std::size_t>(row)];
                if(column >= 0 &&
                   column < static_cast<NSInteger>(r.size()))
                    return ToNSString(r[static_cast<std::size_t>(column)]);
            }
        }
        return @"";
    }
    NSInteger MacDialogBackend::TableRowCount(NSInteger tag) const {
        const MacItem *item = Find(static_cast<int>(tag));
        if(!item)
            return 0;
        if(item->type == ItemType::ListBox)
            return static_cast<NSInteger>(item->list.size());
        if(item->type == ItemType::ListView)
            return static_cast<NSInteger>(item->rows.size());
        return 0;
    }
    NSInteger MacDialogBackend::TableColumnCount(NSInteger tag) const {
        const MacItem *item = Find(static_cast<int>(tag));
        if(!item)
            return 0;
        if(item->type == ItemType::ListView)
            return static_cast<NSInteger>(item->columns.size());
        return 1;
    }
    void MacDialogBackend::ReloadTable(int id) {
        MacItem *item = Find(id);
        if(!item || !item->view)
            return;
        NSView *v = ViewOf(*item);
        if(![v isKindOfClass:[NSScrollView class]])
            return;
        NSView *doc = [(NSScrollView *)v documentView];
        if([doc isKindOfClass:[NSTableView class]])
            [(NSTableView *)doc reloadData];
    }

    // ------------------------------------------------------------------
    // event handlers
    // ------------------------------------------------------------------
    void MacDialogBackend::ApplyCheck(int id, int state) {
        MacItem *item = Find(id);
        if(!item)
            return;
        if(item->type == ItemType::Radio) {
            // Uncheck other radios in the contiguous group.
            for(std::size_t i = 0; i < items_.size(); ++i) {
                if(&items_[i] == item)
                    continue;
                MacItem &other = items_[i];
                if(other.type != ItemType::Radio)
                    continue;
                // Only contiguous radios are in the same group.
                const std::size_t lo = std::min(i, static_cast<std::size_t>(item - items_.data()));
                const std::size_t hi = std::max(i, static_cast<std::size_t>(item - items_.data()));
                bool contiguous = true;
                for(std::size_t k = lo; k <= hi; ++k)
                    if(items_[k].type != ItemType::Radio) {
                        contiguous = false;
                        break;
                    }
                if(!contiguous)
                    continue;
                if(NSView *ov = ViewOf(other)) {
                    if([ov isKindOfClass:[NSButton class]])
                        [(NSButton *)ov setState:NSControlStateValueOff];
                }
            }
        }
        if(NSView *v = ViewOf(*item)) {
            if([v isKindOfClass:[NSButton class]])
                [(NSButton *)v setState:state ? NSControlStateValueOn
                                              : NSControlStateValueOff];
        }
    }

    int MacDialogBackend::IdForView(NSView *view) const {
        if(!view)
            return 0;
        for(const auto &item : items_) {
            if((__bridge NSView *)item.view == view)
                return item.templ.id;
        }
        return 0;
    }

    void MacDialogBackend::HandleButton(int id) {
        MacItem *item = Find(id);
        if(!item || !item->enabled)
            return;
        if(item->type == ItemType::CheckBox || item->type == ItemType::Radio) {
            NSButton *btn = (NSButton *)ViewOf(*item);
            const bool on = btn ? [btn state] == NSControlStateValueOn : false;
            if(item->type == ItemType::Radio) {
                ApplyCheck(id, 1);
                CallCommand(id, win32::BN_CLICKED);
            } else {
                CallCommand(id, win32::BN_CLICKED);
            }
            (void)on;
        } else {
            CallCommand(id, win32::BN_CLICKED);
        }
    }
    void MacDialogBackend::HandleTextChanged(int id) {
        MacItem *item = Find(id);
        if(!item)
            return;
        if(item->editLimit >= 0) {
            std::string text = GetItemText(id);
            if(static_cast<int>(text.size()) > item->editLimit) {
                // UTF-8 byte limit is only an approximation for non-ASCII;
                // truncate by code point where possible.
                std::size_t cut = static_cast<std::size_t>(item->editLimit);
                while(cut > 0 && (static_cast<unsigned char>(text[cut]) & 0xC0) == 0x80)
                    --cut;
                text.resize(cut);
                SetItemText(id, text);
            }
        }
        CallCommand(id, win32::EN_CHANGE);
    }
    void MacDialogBackend::HandleTextAction(int id) {
        (void)id;
        // Enter in a single-line edit activates the default push button.
        for(auto &item : items_) {
            if(item.type == ItemType::Button &&
               (item.style & win32::BS_DEFPUSHBUTTON) && item.enabled) {
                HandleButton(item.templ.id);
                return;
            }
        }
        CallCommand(win32::IDOK, win32::BN_CLICKED);
    }
    void MacDialogBackend::HandleComboChanged(int id) {
        CallCommand(id, win32::CBN_SELCHANGE);
    }
    void MacDialogBackend::HandleSlider(int id) {
        MacItem *item = Find(id);
        if(!item)
            return;
        NSView *v = ViewOf(*item);
        int pos = item->pos;
        if([v isKindOfClass:[NSSlider class]])
            pos = static_cast<int>(std::lround([(NSSlider *)v doubleValue]));
        item->pos = pos;
        if(callback_) {
            const long wp = (static_cast<long>(pos) << 16) | win32::TB_THUMBTRACK;
            callback_->OnHScroll(win32::WM_HSCROLL, wp, 0);
        }
    }
    void MacDialogBackend::HandleTableSelection(int id) {
        MacItem *item = Find(id);
        if(!item || !item->view)
            return;
        NSView *v = ViewOf(*item);
        NSView *doc = [v isKindOfClass:[NSScrollView class]]
            ? [(NSScrollView *)v documentView]
            : nil;
        if(![doc isKindOfClass:[NSTableView class]])
            return;
        NSTableView *table = (NSTableView *)doc;
        const NSInteger row = [table selectedRow];
        if(item->type == ItemType::ListBox) {
            item->sel = row >= 0 ? static_cast<int>(row) : -1;
            CallCommand(id, win32::LBN_SELCHANGE);
        } else if(item->type == ItemType::ListView) {
            item->listViewSel = row >= 0 ? static_cast<int>(row) : -1;
            CallNotify(id, win32::LVN_ITEMCHANGED);
        }
    }
    void MacDialogBackend::HandleTableDoubleClick(int id) {
        MacItem *item = Find(id);
        if(!item)
            return;
        if(item->type == ItemType::ListBox)
            CallCommand(id, win32::LBN_DBLCLK);
        else if(item->type == ItemType::ListView)
            CallNotify(id, win32::LVN_ITEMACTIVATE);
    }
    void MacDialogBackend::HandleWindowClose() {
        const auto lifetime = weak_from_this().lock();
        if(callback_)
            callback_->OnCommand(win32::WM_COMMAND, win32::IDCANCEL, 0);
        if(!closed_)
            CloseInternal(win32::IDCANCEL, true);
    }
    void MacDialogBackend::HandleEscape() {
        const auto lifetime = weak_from_this().lock();
        if(callback_)
            callback_->OnCommand(win32::WM_COMMAND, win32::IDCANCEL, 0);
        if(!closed_)
            CloseInternal(win32::IDCANCEL, true);
    }

    // ------------------------------------------------------------------
    // sendItemMessage
    // ------------------------------------------------------------------
    long MacDialogBackend::SendItemMessage(int id, unsigned msg,
                                           std::uintptr_t wparam,
                                           std::uintptr_t lparam,
                                           const std::string *stringParam) {
        MacItem *item = Find(id);
        if(!item)
            return 0;
        NSView *v = ViewOf(*item);
        switch(msg) {
            case win32::BM_SETCHECK:
                ApplyCheck(id, wparam ? 1 : 0);
                return 0;
            case win32::BM_GETCHECK: {
                if([v isKindOfClass:[NSButton class]])
                    return [(NSButton *)v state] == NSControlStateValueOn
                        ? win32::BST_CHECKED
                        : win32::BST_UNCHECKED;
                return 0;
            }
            case win32::BM_GETSTATE: {
                if([v isKindOfClass:[NSButton class]])
                    return [(NSButton *)v state] == NSControlStateValueOn
                        ? win32::BST_CHECKED
                        : 0;
                return 0;
            }
            case win32::BM_CLICK:
                if([v isKindOfClass:[NSButton class]])
                    [(NSButton *)v performClick:nil];
                return 0;
            case win32::EM_SETSEL: {
                const int start = static_cast<int>(wparam);
                const int end = static_cast<int>(lparam);
                item->editSelStart = start;
                item->editSelEnd = end;
                if([v isKindOfClass:[NSScrollView class]]) {
                    NSView *doc = [(NSScrollView *)v documentView];
                    if([doc isKindOfClass:[NSTextView class]]) {
                        NSTextView *tv = (NSTextView *)doc;
                        const NSUInteger len = [[tv string] length];
                        const NSInteger s = start < 0 ? 0 : std::min<NSInteger>(start, len);
                        const NSInteger e = end < 0 ? len : std::min<NSInteger>(end, len);
                        [tv setSelectedRange:NSMakeRange(s, std::max<NSInteger>(0, e - s))];
                        [tv scrollRangeToVisible:NSMakeRange(s, 0)];
                    }
                } else if([v isKindOfClass:[NSTextField class]]) {
                    NSTextField *tf = (NSTextField *)v;
                    NSText *editor = [tf currentEditor];
                    if(editor) {
                        const NSUInteger len = [[tf stringValue] length];
                        const NSInteger s = start < 0 ? 0 : std::min<NSInteger>(start, len);
                        const NSInteger e = end < 0 ? len : std::min<NSInteger>(end, len);
                        [editor setSelectedRange:NSMakeRange(s, std::max<NSInteger>(0, e - s))];
                    }
                }
                return 0;
            }
            case win32::EM_LIMITTEXT:
                item->editLimit = static_cast<int>(wparam);
                return 0;
            case win32::EM_GETLIMITTEXT:
                return item->editLimit;
            case win32::EM_REPLACESEL: {
                if(!stringParam)
                    return 0;
                NSString *s = ToNSString(*stringParam);
                if([v isKindOfClass:[NSTextField class]]) {
                    NSTextField *tf = (NSTextField *)v;
                    NSText *editor = [tf currentEditor];
                    if(editor) {
                        [editor insertText:s];
                    } else {
                        [tf setStringValue:s];
                    }
                } else if([v isKindOfClass:[NSScrollView class]]) {
                    NSView *doc = [(NSScrollView *)v documentView];
                    if([doc isKindOfClass:[NSTextView class]]) {
                        NSTextView *tv = (NSTextView *)doc;
                        [tv insertText:s replacementRange:[tv selectedRange]];
                    }
                }
                return 0;
            }
            case win32::EM_SETREADONLY:
                if([v isKindOfClass:[NSTextField class]])
                    [(NSTextField *)v setEditable:wparam ? NO : YES];
                else if([v isKindOfClass:[NSScrollView class]]) {
                    NSView *doc = [(NSScrollView *)v documentView];
                    if([doc isKindOfClass:[NSTextView class]])
                        [(NSTextView *)doc setEditable:wparam ? NO : YES];
                }
                return 0;
            case win32::LB_ADDSTRING:
            case win32::CB_ADDSTRING: {
                NSString *s = stringParam ? ToNSString(*stringParam) : @"";
                if(item->type == ItemType::ComboBox &&
                   [v isKindOfClass:[NSComboBox class]]) {
                    [(NSComboBox *)v addItemWithObjectValue:s];
                    return static_cast<long>([(NSComboBox *)v numberOfItems] - 1);
                }
                item->list.push_back(ToStdString(s));
                ReloadTable(id);
                return static_cast<long>(item->list.size() - 1);
            }
            case win32::LB_INSERTSTRING:
            case win32::CB_INSERTSTRING: {
                NSString *s = stringParam ? ToNSString(*stringParam) : @"";
                const int at = static_cast<int>(wparam) < 0
                    ? static_cast<int>(item->list.size())
                    : std::min<int>(static_cast<int>(wparam),
                                    static_cast<int>(item->list.size()));
                if(item->type == ItemType::ComboBox &&
                   [v isKindOfClass:[NSComboBox class]]) {
                    [(NSComboBox *)v insertItemWithObjectValue:s atIndex:at];
                    return at;
                }
                item->list.insert(item->list.begin() + at, ToStdString(s));
                ReloadTable(id);
                return at;
            }
            case win32::LB_DELETESTRING:
            case win32::CB_DELETESTRING: {
                if(item->type == ItemType::ComboBox &&
                   [v isKindOfClass:[NSComboBox class]]) {
                    if(wparam < static_cast<std::uintptr_t>([(NSComboBox *)v numberOfItems]))
                        [(NSComboBox *)v removeItemAtIndex:static_cast<NSInteger>(wparam)];
                    return 0;
                }
                if(wparam < item->list.size()) {
                    item->list.erase(item->list.begin() + wparam);
                    if(item->sel >= static_cast<int>(wparam))
                        --item->sel;
                    ReloadTable(id);
                }
                return 0;
            }
            case win32::LB_RESETCONTENT:
            case win32::CB_RESETCONTENT:
                if(item->type == ItemType::ComboBox &&
                   [v isKindOfClass:[NSComboBox class]]) {
                    [(NSComboBox *)v removeAllItems];
                } else {
                    item->list.clear();
                    item->sel = -1;
                    ReloadTable(id);
                }
                return 0;
            case win32::LB_SETCURSEL:
            case win32::CB_SETCURSEL: {
                const int index = static_cast<int>(wparam);
                item->sel = index;
                if(item->type == ItemType::ComboBox &&
                   [v isKindOfClass:[NSComboBox class]]) {
                    if(index >= 0 && index < static_cast<int>([(NSComboBox *)v numberOfItems]))
                        [(NSComboBox *)v selectItemAtIndex:index];
                    return 0;
                }
                NSView *doc = [v isKindOfClass:[NSScrollView class]]
                    ? [(NSScrollView *)v documentView]
                    : nil;
                if([doc isKindOfClass:[NSTableView class]]) {
                    if(index >= 0 && index < static_cast<int>(item->list.size())) {
                        [(NSTableView *)doc selectRowIndexes:
                            [NSIndexSet indexSetWithIndex:static_cast<NSUInteger>(index)]
                            byExtendingSelection:NO];
                    } else {
                        [(NSTableView *)doc deselectAll:nil];
                    }
                }
                return 0;
            }
            case win32::LB_GETCURSEL:
            case win32::CB_GETCURSEL:
                if(item->type == ItemType::ComboBox &&
                   [v isKindOfClass:[NSComboBox class]])
                    return static_cast<long>([(NSComboBox *)v indexOfSelectedItem]);
                return item->sel;
            case win32::LB_GETCOUNT:
            case win32::CB_GETCOUNT:
                if(item->type == ItemType::ComboBox &&
                   [v isKindOfClass:[NSComboBox class]])
                    return static_cast<long>([(NSComboBox *)v numberOfItems]);
                return static_cast<long>(item->list.size());
            case win32::LB_GETSEL:
                return item->sel == static_cast<int>(wparam) ? 1 : 0;
            case win32::LB_SETSEL:
                if(wparam && lparam < item->list.size()) {
                    item->sel = static_cast<int>(lparam);
                    ReloadTable(id);
                }
                return 0;
            case win32::LB_GETTOPINDEX:
            case win32::CB_GETTOPINDEX:
                return 0;
            case win32::TBM_SETPOS:
                item->pos = static_cast<int>(lparam);
                if([v isKindOfClass:[NSSlider class]])
                    [(NSSlider *)v setDoubleValue:item->pos];
                return 0;
            case win32::TBM_GETPOS:
                if([v isKindOfClass:[NSSlider class]])
                    return static_cast<long>(std::lround([(NSSlider *)v doubleValue]));
                return item->pos;
            case win32::TBM_SETRANGEMIN:
                item->rangeMin = static_cast<int>(lparam);
                if([v isKindOfClass:[NSSlider class]]) {
                    [(NSSlider *)v setMinValue:item->rangeMin];
                    [(NSSlider *)v setMaxValue:item->rangeMax];
                }
                return 0;
            case win32::TBM_SETRANGEMAX:
                item->rangeMax = static_cast<int>(lparam);
                if([v isKindOfClass:[NSSlider class]]) {
                    [(NSSlider *)v setMinValue:item->rangeMin];
                    [(NSSlider *)v setMaxValue:item->rangeMax];
                }
                return 0;
            case win32::TBM_SETTICFREQ: {
                item->ticFreq = static_cast<int>(wparam);
                if([v isKindOfClass:[NSSlider class]] && item->ticFreq > 0) {
                    const int range = std::max(1, item->rangeMax - item->rangeMin);
                    const int ticks = std::max(2, range / item->ticFreq + 1);
                    [(NSSlider *)v setNumberOfTickMarks:ticks];
                }
                return 0;
            }
            case win32::LVM_DELETEALLITEMS:
                item->rows.clear();
                item->listViewSel = -1;
                ReloadTable(id);
                return 0;
            case win32::LVM_DELETECOLUMN: {
                NSView *doc = [v isKindOfClass:[NSScrollView class]]
                    ? [(NSScrollView *)v documentView]
                    : nil;
                if([doc isKindOfClass:[NSTableView class]]) {
                    NSTableView *table = (NSTableView *)doc;
                    const NSInteger idx = static_cast<NSInteger>(wparam);
                    if(idx >= 0 && idx < static_cast<NSInteger>([table tableColumns].count))
                        [table removeTableColumn:[[table tableColumns] objectAtIndex:idx]];
                }
                if(wparam < item->columns.size())
                    item->columns.erase(item->columns.begin() + wparam);
                return 0;
            }
            case win32::LVM_INSERTCOLUMNW: {
                struct LvColumn {
                    unsigned mask;
                    int fmt;
                    int cx;
                    const tjs_char *pszText;
                    int cchTextMax;
                    int iSubItem;
                    int iImage;
                    int iOrder;
                    int cxMin;
                    int cxDefault;
                    int cxIdeal;
                };
                std::string text;
                int width = 80;
                int fmt = 0;
                if(lparam) {
                    const auto *col = reinterpret_cast<const LvColumn *>(lparam);
                    if(col->pszText)
                        text = ToStdString(NSStringFromUTF16(col->pszText));
                    if(col->cx > 0)
                        width = col->cx;
                    fmt = col->fmt;
                }
                NSView *doc = [v isKindOfClass:[NSScrollView class]]
                    ? [(NSScrollView *)v documentView]
                    : nil;
                if([doc isKindOfClass:[NSTableView class]]) {
                    NSTableView *table = (NSTableView *)doc;
                    NSTableColumn *col = [[NSTableColumn alloc]
                        initWithIdentifier:[NSString stringWithFormat:@"c%ld",
                                            static_cast<long>(item->columns.size())]];
                    [col setTitle:ToNSString(text)];
                    [col setWidth:width];
                    if(fmt & win32::LVCFMT_CENTER)
                        [[col headerCell] setAlignment:NSTextAlignmentCenter];
                    else if(fmt & win32::LVCFMT_RIGHT)
                        [[col headerCell] setAlignment:NSTextAlignmentRight];
                    else
                        [[col headerCell] setAlignment:NSTextAlignmentLeft];
                    [table addTableColumn:col];
                    [table setHeaderView:[[NSTableHeaderView alloc] init]];
                }
                item->columns.push_back(text);
                ReloadTable(id);
                return static_cast<long>(item->columns.size() - 1);
            }
            case win32::LVM_INSERTITEMW:
            case win32::LVM_SETITEMTEXTW: {
                struct LvItem {
                    unsigned mask;
                    int iItem;
                    int iSubItem;
                    unsigned state;
                    unsigned stateMask;
                    const tjs_char *pszText;
                    int cchTextMax;
                    int iImage;
                    long lParam;
                    int iIndent;
                    int iGroupId;
                    unsigned cColumns;
                    void *puColumns;
                    int *piColFmt;
                    int iGroup;
                };
                if(!lparam)
                    return 0;
                const auto *lv = reinterpret_cast<const LvItem *>(lparam);
                const int row = std::max(0, lv->iItem);
                const int col = std::max(0, lv->iSubItem);
                if(row >= static_cast<int>(item->rows.size()))
                    item->rows.resize(static_cast<std::size_t>(row) + 1);
                auto &r = item->rows[static_cast<std::size_t>(row)];
                if(col >= static_cast<int>(r.size()))
                    r.resize(static_cast<std::size_t>(col) + 1);
                if(lv->pszText)
                    r[static_cast<std::size_t>(col)] =
                        ToStdString(NSStringFromUTF16(lv->pszText));
                ReloadTable(id);
                return 0;
            }
            case win32::LVM_GETITEMCOUNT:
                return static_cast<long>(item->rows.size());
            case win32::LVM_GETSELECTIONMARK:
                return item->listViewSel;
            case win32::LVM_SETSELECTIONMARK: {
                item->listViewSel = static_cast<int>(wparam);
                NSView *doc = [v isKindOfClass:[NSScrollView class]]
                    ? [(NSScrollView *)v documentView]
                    : nil;
                if([doc isKindOfClass:[NSTableView class]]) {
                    if(item->listViewSel >= 0 &&
                       item->listViewSel < static_cast<int>(item->rows.size()))
                        [(NSTableView *)doc selectRowIndexes:
                            [NSIndexSet indexSetWithIndex:static_cast<NSUInteger>(item->listViewSel)]
                            byExtendingSelection:NO];
                }
                return 0;
            }
            default:
                return 0;
        }
    }

    // ------------------------------------------------------------------
    // progress
    // ------------------------------------------------------------------
    bool MacDialogBackend::OpenProgress(const std::string &title, int prgid,
                                        bool appDisable, bool breathe,
                                        bool activate) {
        (void)appDisable;
        if(progressWindow_)
            CloseProgress();
        const NSRect frame = NSMakeRect(0, 0, 320, 110);
        NSWindow *win = [[NSWindow alloc]
            initWithContentRect:frame
                      styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable
                        backing:NSBackingStoreBuffered
                          defer:NO];
        if(!win)
            return false;
        [win setTitle:ToNSString(title.empty() ? "Progress" : title)];
        [win setReleasedWhenClosed:NO];
        NSView *content = [[NSView alloc] initWithFrame:frame];
        [win setContentView:content];
        NSProgressIndicator *indicator = [[NSProgressIndicator alloc]
            initWithFrame:NSMakeRect(20, 60, 280, 20)];
        [indicator setIndeterminate:breathe ? YES : NO];
        [indicator setMinValue:0];
        [indicator setMaxValue:100];
        [indicator setDoubleValue:0];
        [indicator setStyle:NSProgressIndicatorStyleBar];
        [content addSubview:indicator];
        if(breathe)
            [indicator startAnimation:nil];
        if(activate)
            [win makeKeyAndOrderFront:nil];
        progressWindow_ = (__bridge_retained void *)win;
        progressIndicator_ = (__bridge void *)indicator;
        progressValue_ = 0;
        progressCanceled_ = false;
        progressId_ = prgid;
        return true;
    }
    void MacDialogBackend::CloseProgress() {
        if(!progressWindow_)
            return;
        NSWindow *win = (__bridge_transfer NSWindow *)progressWindow_;
        progressWindow_ = nullptr;
        progressIndicator_ = nullptr;
        [win orderOut:nil];
        [win close];
    }
    void MacDialogBackend::SetProgressValue(double value) {
        progressValue_ = value;
        NSProgressIndicator *indicator =
            (__bridge NSProgressIndicator *)progressIndicator_;
        if(indicator)
            [indicator setDoubleValue:value * 100.0];
    }
    double MacDialogBackend::GetProgressValue() const {
        return progressValue_;
    }
    void MacDialogBackend::SetProgressCanceled(bool canceled) {
        progressCanceled_ = canceled;
    }
    bool MacDialogBackend::GetProgressCanceled() const {
        return progressCanceled_;
    }

    std::unique_ptr<DialogBackend> CreatePlatformDialogBackend() {
        return std::make_unique<MacDialogBackend>();
    }
    bool PlatformDialogBackendAvailable() { return true; }

} // namespace krkr::dialog
