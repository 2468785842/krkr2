#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

// Core prompts and the WIN32Dialog plugin share this host interface. The
// plugin owns the TJS instances and translates templates and callbacks.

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
        Progress,
        Tab,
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
        bool activate = true;
    };

    struct DialogRect {
        int left = 0;
        int top = 0;
        int right = 0;
        int bottom = 0;
    };

    struct DialogScrollInfo {
        int pos = 0;
        int min = 0;
        int max = 100;
        int page = 0;
    };

    struct DialogImage {
        int width = 0;
        int height = 0;
        std::vector<std::uint8_t> rgba; // top-down, straight RGBA8
    };

    // Local logical pixels. Lines include both endpoints. Image and
    // rectangle bounds exclude the right and bottom edges.
    struct DialogDrawCommand {
        enum class Kind { Image, Line, Rect };
        Kind kind = Kind::Line;
        int x1 = 0, y1 = 0, x2 = 0, y2 = 0;
        int color = -1, fill = -1, stroke = 1;
        std::shared_ptr<const DialogImage> image;

        bool operator==(const DialogDrawCommand &other) const {
            return kind == other.kind && x1 == other.x1 && y1 == other.y1 &&
                x2 == other.x2 && y2 == other.y2 && color == other.color &&
                fill == other.fill && stroke == other.stroke &&
                (image == other.image ||
                 (image && other.image && image->width == other.image->width &&
                  image->height == other.image->height &&
                  image->rgba == other.image->rgba));
        }
    };

    // Value-only counterpart of MEASUREITEMSTRUCT and DRAWITEMSTRUCT.
    // Colors use 0xRRGGBB, or -1 for the platform default.
    struct DialogDrawItem {
        int id = 0, type = 0, index = -1;
        int action = 0, state = 0;
        long data = 0;
        DialogRect rect;
        std::string text;
        int foreground = -1, background = -1, height = 22;
        std::vector<DialogDrawCommand> commands;
    };

    class DialogCallback {
    public:
        virtual ~DialogCallback() = default;
        virtual bool OnOwnerItem(int, DialogDrawItem &) { return false; }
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

    class DialogBackend : public std::enable_shared_from_this<DialogBackend> {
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
        virtual std::uintptr_t GetWindowHandle() const { return 0; }
        // Pumps pending events for modeless dialogs.  Called from the engine's
        // continuous event hook; modal dialogs run their own loop.
        virtual void Pump() {}
        virtual bool AppendItems(const std::vector<DialogItemTemplate> &) {
            return false;
        }
        virtual bool GetScrollInfo(int, DialogScrollInfo &) const {
            return false;
        }
        virtual bool SetScrollInfo(int, const DialogScrollInfo &) {
            return false;
        }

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
        virtual std::vector<int> GetSelectedItems(int) const { return {}; }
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
        // interprets the messages that its controls implement. String data
        // is borrowed UTF-8 for this call only, separate from numeric lparam.
        virtual long SendItemMessage(int id, unsigned msg,
                                     std::uintptr_t wparam,
                                     std::uintptr_t lparam,
                                     const std::string *text = nullptr) = 0;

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

    // A logical dialog can be reopened. Remote events must address both the
    // original object and this particular open, never a native pointer.
    struct DialogIdentity {
        std::uint64_t id = 0;
        std::uint64_t generation = 0;
    };
    // Both core prompts and plugin templates use this engine-thread factory.
    // Null requests the caller's native implementation before any callbacks.
    std::shared_ptr<DialogBackend>
    CreateBuiltinDialogHost(DialogIdentity &identity,
                            const DialogTemplate &templ, bool modeless);
    std::shared_ptr<DialogBackend> CreateDialogHost(DialogIdentity &identity,
                                                    const DialogTemplate &templ,
                                                    bool modeless);
    std::shared_ptr<DialogBackend>
    CreateProtocolDialogHost(DialogIdentity identity);

    // Each supported platform supplies a factory.
    std::unique_ptr<DialogBackend> CreatePlatformDialogBackend();
    bool InitializeDialogControls(unsigned classes);

    // Win32-style messageBox: returns IDOK/IDCANCEL/IDYES/IDNO/... .
    int ShowPlatformMessageBox(void *owner, const std::string &text,
                               const std::string &caption, unsigned type);

    // Win32 chooseColor: returns true and sets rgb (0xRRGGBB) when accepted.
    bool ShowPlatformColorDialog(unsigned &rgb, void *owner);

    // True when a real native backend exists for this platform.
    bool PlatformDialogBackendAvailable();

} // namespace krkr::dialog
