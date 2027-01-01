#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Cross-platform backend for the win32dialog plugin (WIN32Dialog template
// dialogs).  The TJS layer, template storage and Win32 message semantics live
// in cpp/plugins/win32dialog/main.cpp; this interface is the platform adapter.
//
// Only the macOS adapter is implemented for now.  Other platforms return a
// backend whose Create()/Open() throws a clear runtime error (the plugin still
// registers the class and constants so scripts can load).

namespace krkr::dialog {

    enum class ItemType {
        Button,
        CheckBox,
        Radio,
        GroupBox,
        Edit,
        Static,
        Bitmap,
        ListBox,
        ComboBox,
        ScrollBar,
        TrackBar,
        ListView,
        Unknown,
    };

    struct DialogItemTemplate {
        int id = 0;
        std::string windowClass;
        ItemType type = ItemType::Unknown;
        int style = 0;
        int exStyle = 0;
        int x = 0; // dialog units
        int y = 0;
        int cx = 0;
        int cy = 0;
        std::string text; // UTF-8
    };

    struct DialogTemplate {
        std::string title;
        int style = 0;
        int exStyle = 0;
        int x = 0; // dialog units
        int y = 0;
        int cx = 100;
        int cy = 100;
        int pointSize = 9;
        int weight = 400;
        bool italic = false;
        std::string typeFace;
        std::vector<DialogItemTemplate> items;
    };

    struct DialogRect {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
    };

    struct DialogImage {
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> rgba; // width * height * 4
    };

    class DialogCallback {
    public:
        virtual ~DialogCallback() = default;
        virtual bool OnInit(int msg, long wparam, long lparam) = 0;
        virtual bool OnCommand(int msg, long wparam, long lparam) = 0;
        // idFrom/code are the Win32 NMHDR fields; lparam is a backend-owned
        // pointer (currently unused by the plugin except for the Notify
        // object).
        virtual bool OnNotify(long wparam, int idFrom, int code,
                              long lparam) = 0;
        virtual bool OnSize(int msg, long wparam, long lparam) = 0;
        virtual bool OnHScroll(int msg, long wparam, long lparam) = 0;
        virtual bool OnVScroll(int msg, long wparam, long lparam) = 0;
    };

    class DialogBackend {
    public:
        virtual ~DialogBackend() = default;

        // Creates the native dialog and controls (not yet shown).  Returns
        // false when the platform cannot create the dialog.
        virtual bool Create(const DialogTemplate &templ,
                            DialogCallback *callback) = 0;

        // Modal: runs the platform dialog loop and returns the close result.
        // Modeless: shows the window and returns 0 immediately.
        virtual int Open(bool modeless) = 0;
        // Requests close with a Win32 dialog result id (IDOK/IDCANCEL/...).
        virtual void Close(int id) = 0;
        virtual void Show(int cmdShow) = 0;
        virtual void Destroy() = 0;
        virtual bool IsValid() const = 0;
        // Pumps pending events for modeless dialogs.  Called from the engine's
        // continuous event hook; modal dialogs run their own loop.
        virtual void Pump() {}

        // Window geometry (pixels).
        virtual void SetWindowPos(int x, int y) = 0;
        virtual void SetWindowSize(int w, int h) = 0;
        virtual void SetActive() = 0;
        virtual int GetLeft() const = 0;
        virtual int GetTop() const = 0;
        virtual int GetWidth() const = 0;
        virtual int GetHeight() const = 0;
        virtual DialogRect GetWindowRect() const = 0;
        virtual DialogRect GetClientRect() const = 0;
        virtual void SetIcon(const DialogImage &image) = 0;

        // Dialog-unit helpers.
        virtual void GetBaseUnits(int &h, int &v) const = 0;
        virtual DialogRect MapRect(const DialogRect &dlgRect) const = 0;

        // Item access.  Values are UTF-8 at this boundary; the plugin converts
        // to/from TJS strings.
        virtual std::string GetItemText(int id) const = 0;
        virtual void SetItemText(int id, const std::string &text) = 0;
        virtual int GetItemInt(int id) const = 0;
        virtual void SetItemInt(int id, int value) = 0;
        virtual bool GetItemEnabled(int id) const = 0;
        virtual void SetItemEnabled(int id, bool enabled) = 0;
        virtual void SetItemFocus(int id) = 0;
        virtual void SetItemPos(int id, int x, int y) = 0;
        virtual void SetItemSize(int id, int w, int h) = 0;
        virtual DialogRect GetItemRect(int id) const = 0;
        virtual void SetItemBitmap(int id, const DialogImage &image) = 0;
        virtual void SetItemLong(int id, int index, long value) = 0;
        virtual long GetItemLong(int id, int index) const = 0;
        virtual std::string GetItemClassName(int id) const = 0;
        virtual bool IsExistentItem(int id) const = 0;
        virtual void LockItemUpdate(int id) = 0;
        virtual void UnlockItemUpdate() = 0;
        virtual void InvalidateRect(const DialogRect &rect, bool erase) = 0;
        virtual void InvalidateAll(bool erase) = 0;

        // Raw Win32 control message (BM_*, EM_*, LB_*, CB_*, TBM_*, LVM_*,
        // ...). The plugin forwards sendItemMessage() here; the backend
        // interprets the messages that its controls implement.
        virtual long SendItemMessage(int id, unsigned msg,
                                     std::uintptr_t wparam,
                                     std::uintptr_t lparam) = 0;

        // Progress dialog (modeless/sheet).
        virtual bool OpenProgress(const std::string &title, int prgid,
                                  bool appDisable, bool breathe,
                                  bool activate) = 0;
        virtual void CloseProgress() = 0;
        virtual void SetProgressValue(double value) = 0;
        virtual double GetProgressValue() const = 0;
        virtual void SetProgressCanceled(bool canceled) = 0;
        virtual bool GetProgressCanceled() const = 0;
        virtual bool IsProgress() const = 0;
    };

    // Factory implemented by the platform source (Platform_macos.mm on macOS,
    // Win32DialogBackend_stub.cpp elsewhere).
    std::unique_ptr<DialogBackend> CreatePlatformDialogBackend();

    // Win32-style messageBox: returns IDOK/IDCANCEL/IDYES/IDNO/... .
    int ShowPlatformMessageBox(void *owner, const std::string &text,
                               const std::string &caption, unsigned type);

    // Win32 chooseColor: returns true and sets rgb (0xRRGGBB) when accepted.
    bool ShowPlatformColorDialog(unsigned &rgb, void *owner);

    // True when a real native backend exists for this platform.
    bool PlatformDialogBackendAvailable();

} // namespace krkr::dialog
