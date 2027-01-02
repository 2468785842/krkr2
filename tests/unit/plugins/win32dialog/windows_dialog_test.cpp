#include <catch2/catch_test_macros.hpp>

#include "Win32DialogBackend.h"

#include <windows.h>
#include <commctrl.h>
#include <cstdlib>

namespace {
    using namespace krkr::dialog;

    DialogTemplate ScreenshotTemplate() {
        DialogTemplate t;
        t.title = "win32dialog preview test";
        t.exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        t.items = { { 10, "Static", ItemType::Static, SS_BITMAP, 0, 2, 2, 20,
                      20, "" },
                    { 11, "Edit", ItemType::Edit, ES_AUTOHSCROLL, 0, 2, 26, 90,
                      14, "" },
                    { IDOK, "Button", ItemType::Button, BS_DEFPUSHBUTTON, 0, 2,
                      44, 40, 16, "Save" } };
        return t;
    }

    struct Probe : DialogCallback {
        std::shared_ptr<DialogBackend> dialog = CreatePlatformDialogBackend();
        bool save = false;
        bool veto = false;
        std::string path;
        bool canceled = false;

        // Keep Catch assertions outside the native callback stack. Always
        // end the modal loop, including when BM_CLICK fails to send a command.
        bool OnInit(int, long, long) override {
            if(save) {
                dialog->SetItemText(11, "截图.png");
                dialog->SendItemMessage(IDOK, BM_CLICK, 0, 0);
                if(dialog->IsValid())
                    dialog->Close(IDCANCEL);
            }
            return true;
        }
        bool OnCommand(int, long wp, long) override {
            if(wp == IDOK) {
                path = dialog->GetItemText(11);
                dialog->Close(42);
            } else if(wp == IDCANCEL) {
                if(veto)
                    return true;
                canceled = true;
                dialog->Close(IDCANCEL);
                dialog.reset(); // emulate finalize() inside onCommand
            }
            return true;
        }
        bool OnNotify(long, int, int, long) override { return false; }
        bool OnSize(int, long, long) override { return false; }
        bool OnHScroll(int, long, long) override { return false; }
        bool OnVScroll(int, long, long) override { return false; }
    };

    struct SelectionProbe final : Probe {
        std::vector<int> listChanges;
        std::vector<int> codes;
        std::vector<long> selections;
        std::vector<std::string> texts;

        bool OnCommand(int, long wp, long lp) override {
            if(lp == 20 && HIWORD(wp) == LBN_SELCHANGE)
                listChanges.push_back(static_cast<int>(
                    dialog->SendItemMessage(20, LB_GETCURSEL, 0, 0)));
            if(lp == 22 && HIWORD(wp) != CBN_SETFOCUS &&
               HIWORD(wp) != CBN_KILLFOCUS) {
                codes.push_back(HIWORD(wp));
                selections.push_back(
                    dialog->SendItemMessage(22, CB_GETCURSEL, 0, 0));
                texts.push_back(dialog->GetItemText(22));
            }
            return true;
        }
    };

    struct OwnerProbe final : Probe {
        std::vector<DialogDrawItem> measures;
        std::vector<DialogDrawItem> paints;
        std::vector<DialogDrawCommand> commands;
        std::size_t beforeInit = 0;
        int destroyOn = 0;
        bool initialized = false;

        bool OnInit(int, long, long) override {
            initialized = true;
            beforeInit = measures.size();
            return true;
        }

        bool OnOwnerItem(int msg, DialogDrawItem &draw) override {
            if(msg == WM_MEASUREITEM) {
                measures.push_back(draw);
                draw.height = draw.index < 0 ? 29 : 31 + draw.index;
            } else {
                paints.push_back(draw);
                draw.text = "X";
                draw.foreground = 0xff0000;
                draw.background = 0x1265ab;
                draw.commands = commands;
            }
            if(msg == destroyOn)
                dialog->Destroy();
            return true;
        }
    };

    DialogTemplate OwnerTemplate() {
        DialogTemplate t;
        t.title = "win32dialog owner-draw test";
        t.exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        t.cx = 200;
        t.cy = 180;
        t.items = { { 40, "Button", ItemType::Button, BS_OWNERDRAW, 0, 2, 2, 90,
                      20, "按钮" },
                    { 41, "Static", ItemType::Static, SS_OWNERDRAW, 0, 100, 2,
                      90, 20, "标签" },
                    { 42, "ListBox", ItemType::ListBox, LBS_OWNERDRAWFIXED, 0,
                      2, 24, 90, 38, "" },
                    { 43, "ComboBox", ItemType::ComboBox,
                      CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED, 0, 100, 24, 90, 38,
                      "" },
                    { 44, "SysListView32", ItemType::ListView,
                      LVS_REPORT | LVS_OWNERDRAWFIXED, 0, 2, 66, 90, 46, "" },
                    { 45, "SysTabControl32", ItemType::Tab, TCS_OWNERDRAWFIXED,
                      0, 100, 66, 90, 46, "" },
                    { 46, "ListBox", ItemType::ListBox, LBS_OWNERDRAWVARIABLE,
                      0, 2, 116, 90, 56, "" },
                    { 47, "ComboBox", ItemType::ComboBox,
                      CBS_DROPDOWNLIST | CBS_OWNERDRAWVARIABLE, 0, 100, 116, 90,
                      56, "" } };
        return t;
    }

    BOOL CALLBACK FindPreview(HWND window, LPARAM result) {
        wchar_t title[64]{};
        GetWindowTextW(window, title, 64);
        if(wcscmp(title, L"win32dialog preview test") != 0)
            return TRUE;
        *reinterpret_cast<HWND *>(result) = window;
        return FALSE;
    }
} // namespace

TEST_CASE(
    "win32dialog Windows saves a Unicode path and returns the script result") {
    Probe probe;
    probe.save = true;
    REQUIRE(probe.dialog->Create(ScreenshotTemplate(), &probe));
    CHECK(probe.dialog->Open(false) == 42);
    CHECK(probe.path == "截图.png");
    CHECK_FALSE(probe.dialog->IsValid());
}

TEST_CASE(
    "win32dialog Windows preserves preview colors and closes modelessly") {
    Probe probe;
    REQUIRE(probe.dialog->Create(ScreenshotTemplate(), &probe));
    REQUIRE(probe.dialog->Open(true) == 0);
    probe.dialog->Show(SW_HIDE);
    HWND window = nullptr;
    EnumThreadWindows(GetCurrentThreadId(), FindPreview,
                      reinterpret_cast<LPARAM>(&window));
    REQUIRE(window);

    const DialogImage image{ 2,
                             2,
                             { 255, 13, 8, 255, 4, 7, 230, 255, 126, 54, 22,
                               255, 17, 18, 19, 0 } };
    probe.dialog->SetItemBitmap(10, image);
    auto bitmap = reinterpret_cast<HBITMAP>(
        SendDlgItemMessageW(window, 10, STM_GETIMAGE, IMAGE_BITMAP, 0));
    REQUIRE(bitmap);
    auto dc = CreateCompatibleDC(nullptr);
    REQUIRE(dc);
    const auto old = SelectObject(dc, bitmap);
    const auto topLeft = GetPixel(dc, 0, 0);
    const auto topRight = GetPixel(dc, 1, 0);
    const auto bottomLeft = GetPixel(dc, 0, 1);
    const auto bottomRight = GetPixel(dc, 1, 1);
    SelectObject(dc, old);
    DeleteDC(dc);
    CHECK(topLeft == RGB(255, 13, 8));
    CHECK(topRight == RGB(4, 7, 230));
    CHECK(bottomLeft == RGB(126, 54, 22));
    CHECK(bottomRight == GetSysColor(COLOR_BTNFACE));

    SendMessageW(window, WM_CLOSE, 0, 0);
    CHECK(probe.canceled);
    CHECK_FALSE(probe.dialog);
    CHECK_FALSE(IsWindow(window));
}

TEST_CASE("win32dialog Windows handles typed tabs, rows and scroll info") {
    Probe probe;
    auto &dialog = *probe.dialog;
    DialogTemplate t;
    t.title = "win32dialog controls test";
    t.exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    t.items = { { 10, "", ItemType::Tab, 0, 0, 2, 2, 90, 16, "" },
                { 11, "", ItemType::ListView, LVS_REPORT, 0, 2, 20, 90, 48,
                  "" },
                { 12, "", ItemType::ScrollBar, 0, 0, 2, 72, 90, 12, "" } };
    REQUIRE(dialog.Create(t, &probe));
    CHECK(dialog.GetWindowHandle() == 0);
    REQUIRE(dialog.Open(true) == 0);
    dialog.Show(SW_HIDE);
    auto window = reinterpret_cast<HWND>(dialog.GetWindowHandle());
    REQUIRE(IsWindow(window));

    const std::string first = "第一页";
    const std::string second = "二頁";
    CHECK(dialog.SendItemMessage(10, TCM_INSERTITEMW, 0, 1) == -1);
    CHECK(dialog.SendItemMessage(10, TCM_INSERTITEMW, 0, 0, &first) == 0);
    CHECK(dialog.SendItemMessage(10, TCM_INSERTITEMW, 1, 0, &second) == 1);
    CHECK(dialog.SendItemMessage(10, TCM_GETITEMCOUNT, 0, 0) == 2);
    CHECK(dialog.SendItemMessage(10, TCM_SETCURSEL, 1, 0) == 0);
    CHECK(dialog.SendItemMessage(10, TCM_GETCURSEL, 0, 0) == 1);
    CHECK(dialog.SendItemMessage(10, TCM_DELETEITEM, 1, 0) == TRUE);
    CHECK(dialog.SendItemMessage(10, TCM_DELETEALLITEMS, 0, 0) == TRUE);
    CHECK(dialog.SendItemMessage(10, TCM_GETITEMCOUNT, 0, 0) == 0);

    CHECK(dialog.SendItemMessage(10, LVM_INSERTITEMW, 0, 0, &first) == -1);
    CHECK(dialog.SendItemMessage(11, TCM_INSERTITEMW, 0, 0, &first) == -1);
    CHECK(dialog.SendItemMessage(11, LVM_INSERTITEMW, 0, 1) == -1);
    CHECK(dialog.SendItemMessage(11, LVM_INSERTCOLUMNW, 0, 1) == -1);
    CHECK(dialog.SendItemMessage(11, LVM_INSERTCOLUMNW, 0, 0, &first) == 0);
    CHECK(dialog.SendItemMessage(11, LVM_INSERTITEMW, 0, 0, &first) == 0);
    CHECK(dialog.SendItemMessage(11, LVM_INSERTITEMW, 1, 0, &second) == 1);
    CHECK(dialog.SendItemMessage(11, LVM_GETITEMCOUNT, 0, 0) == 2);
    wchar_t text[32]{};
    LVITEMW row{};
    row.pszText = text;
    row.cchTextMax = 32;
    CHECK(SendDlgItemMessageW(window, 11, LVM_GETITEMTEXTW, 1,
                              reinterpret_cast<LPARAM>(&row)) == 2);
    CHECK(std::wstring(text) == L"二頁");

    DialogScrollInfo info{};
    CHECK_FALSE(dialog.GetScrollInfo(11, info));
    CHECK_FALSE(dialog.SetScrollInfo(11, info));
    CHECK(dialog.SetScrollInfo(12, { 0, -5, 50, 5 }));
    REQUIRE(dialog.GetScrollInfo(12, info));
    CHECK(info.pos == 0);
    CHECK(info.min == -5);
    CHECK(info.max == 50);
    CHECK(info.page == 5);
    CHECK(dialog.SetScrollInfo(12, { 90, -5, 50, 5 }));
    REQUIRE(dialog.GetScrollInfo(12, info));
    CHECK(info.pos == 46);
    dialog.Close(IDOK);
    CHECK(dialog.GetWindowHandle() == 0);
}

TEST_CASE("win32dialog Windows progress cancellation keeps the dialog open") {
    Probe probe;
    const auto dialog = probe.dialog;
    DialogTemplate t;
    t.title = "win32dialog progress test";
    t.exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    t.items = { { 10, "", ItemType::Progress, 0, 0, 2, 2, 90, 12, "" },
                { IDCANCEL, "", ItemType::Button, 0, 0, 2, 18, 45, 16,
                  "Cancel" } };
    REQUIRE(dialog->Create(t, &probe));
    REQUIRE(dialog->Open(true) == 0);
    dialog->Show(SW_HIDE);
    REQUIRE(dialog->OpenProgress("", 10, false, false, false));
    dialog->SetProgressValue(42.0);
    CHECK(dialog->GetProgressValue() == 42.0);
    CHECK(dialog->SendItemMessage(10, PBM_GETPOS, 0, 0) == 42);
    CHECK_FALSE(dialog->GetProgressCanceled());
    dialog->SendItemMessage(IDCANCEL, BM_CLICK, 0, 0);
    CHECK(dialog->GetProgressCanceled());
    REQUIRE(dialog->IsValid());
    CHECK_FALSE(probe.canceled);
    dialog->SetProgressCanceled(false);
    SendMessageW(reinterpret_cast<HWND>(dialog->GetWindowHandle()), WM_CLOSE, 0,
                 0);
    CHECK(dialog->GetProgressCanceled());
    CHECK(dialog->IsValid());
    CHECK_FALSE(probe.canceled);
    dialog->CloseProgress();
    dialog->Close(IDOK);
}

TEST_CASE("win32dialog Windows appends hidden page controls and honors a close "
          "veto") {
    Probe probe;
    const auto dialog = probe.dialog;
    REQUIRE(dialog->Create(ScreenshotTemplate(), &probe));
    REQUIRE(dialog->Open(true) == 0);
    dialog->Show(SW_HIDE);
    auto window = reinterpret_cast<HWND>(dialog->GetWindowHandle());
    const DialogItemTemplate edit{ 21,
                                   "Edit",
                                   ItemType::Edit,
                                   WS_TABSTOP | WS_BORDER | ES_AUTOHSCROLL,
                                   0,
                                   3,
                                   5,
                                   65,
                                   16,
                                   "文本" };
    const DialogItemTemplate unsupported{ 22, "Unsupported",
                                          ItemType::Unknown };
    CHECK_FALSE(dialog->AppendItems({ edit, unsupported }));
    CHECK_FALSE(dialog->AppendItems({ edit, edit }));
    CHECK_FALSE(dialog->IsExistentItem(21));
    REQUIRE(dialog->AppendItems({ edit }));
    CHECK_FALSE(dialog->AppendItems({ edit }));
    auto child = GetDlgItem(window, 21);
    REQUIRE(child);
    CHECK(GetParent(child) == window);
    CHECK(dialog->GetItemText(21) == "文本");
    const auto mapped = dialog->MapRect({ 3, 5, 65, 16 });
    const auto bounds = dialog->GetItemRect(21);
    CHECK(bounds.left == mapped.left);
    CHECK(bounds.top == mapped.top);
    CHECK(bounds.right - bounds.left == mapped.right);
    CHECK(bounds.bottom - bounds.top == mapped.bottom);
    CHECK(SendMessageW(child, WM_GETFONT, 0, 0) ==
          SendMessageW(window, WM_GETFONT, 0, 0));
    CHECK_FALSE(dialog->GetItemLong(21, GWL_STYLE) & WS_VISIBLE);
    dialog->SetItemLong(21, GWL_STYLE, edit.style | WS_VISIBLE);
    auto style = dialog->GetItemLong(21, GWL_STYLE);
    CHECK((style & (WS_CHILD | WS_VISIBLE)) == (WS_CHILD | WS_VISIBLE));
    CHECK(GetParent(child) == window);
    dialog->SetItemLong(21, GWL_STYLE, edit.style);
    CHECK_FALSE(dialog->GetItemLong(21, GWL_STYLE) & WS_VISIBLE);

    probe.veto = true;
    SendMessageW(window, WM_CLOSE, 0, 0);
    CHECK(dialog->IsValid());
    probe.veto = false;
    SendMessageW(window, WM_CLOSE, 0, 0);
    CHECK(probe.canceled);
    CHECK_FALSE(dialog->IsValid());
}

TEST_CASE(
    "win32dialog Windows keeps list selection, caret and anchor separate") {
    for(int flags : { LBS_MULTIPLESEL, LBS_EXTENDEDSEL }) {
        CAPTURE(flags);
        SelectionProbe probe;
        auto &dialog = *probe.dialog;
        DialogTemplate t;
        t.title = "win32dialog list selection test";
        t.exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        t.items = { { 20, "ListBox", ItemType::ListBox, flags | LBS_NOTIFY, 0,
                      2, 2, 80, 90, "" },
                    { 21, "ListBox", ItemType::ListBox, LBS_NOTIFY, 0, 86, 2,
                      80, 90, "" } };
        REQUIRE(dialog.Create(t, &probe));
        REQUIRE(dialog.Open(true) == 0);
        dialog.Show(SW_HIDE);
        auto send = [&](unsigned msg, int w = 0, int l = 0) {
            return dialog.SendItemMessage(20, msg, w, l);
        };
        CHECK(send(LB_GETCURSEL) == 0);
        CHECK(send(LB_GETCARETINDEX) == 0);
        CHECK(send(LB_GETANCHORINDEX) == -1);
        for(int i = 0; i < 6; ++i) {
            const auto text = std::to_string(i);
            REQUIRE(dialog.SendItemMessage(20, LB_ADDSTRING, 0, 0, &text) == i);
        }
        CHECK(send(LB_SETSEL, 1, 4) == 0);
        CHECK(send(LB_SETSEL, 1, 1) == 0);
        CHECK(send(LB_GETSELCOUNT) == 2);
        CHECK(send(LB_GETSELITEMS, 0) == 0);
        CHECK(send(LB_GETSELITEMS, 1) == 1);
        CHECK(send(LB_GETSELITEMS, 10) == 2);
        CHECK(send(LB_GETSELITEMS, 1, 1) == LB_ERR);
        CHECK(send(LB_SETITEMDATA, 4, 702) == TRUE);
        CHECK(send(LB_GETITEMDATA, 4) == 702);
        CHECK(send(LB_SETITEMDATA, 6, 702) == LB_ERR);
        CHECK(send(LB_GETCURSEL) == 1);
        CHECK(send(LB_GETANCHORINDEX) == 1);
        CHECK(send(LB_GETSEL, 4) == 1);
        CHECK(send(LB_GETSEL, 6) == LB_ERR);
        CHECK(dialog.GetSelectedItems(20) == std::vector<int>{ 1, 4 });
        CHECK(send(LB_SETCURSEL, 2) == LB_ERR);
        CHECK(send(LB_SETSEL, 1, 6) == LB_ERR);
        CHECK(send(LB_SETCARETINDEX, 3) == 0);
        CHECK(send(LB_GETCURSEL) == 3);
        CHECK(send(LB_GETCARETINDEX) == 3);
        CHECK(send(LB_GETANCHORINDEX) == 1);
        CHECK(send(LB_SETANCHORINDEX, 2) == 0);
        CHECK(send(LB_SETSEL, 0, -1) == 0);
        CHECK(dialog.GetSelectedItems(20).empty());
        CHECK(send(LB_SELITEMRANGE, 1, MAKELONG(4, 1)) == 0);
        CHECK(dialog.GetSelectedItems(20) == std::vector<int>{ 1, 2, 3, 4 });
        CHECK(send(LB_SELITEMRANGEEX, 3, 2) == 0);
        CHECK(send(LB_SELITEMRANGEEX, 1, 1) == 0);
        CHECK(dialog.GetSelectedItems(20) == std::vector<int>{ 4 });
        CHECK(send(LB_GETCARETINDEX) == 3);
        CHECK(send(LB_GETANCHORINDEX) == 2);
        CHECK(dialog.SendItemMessage(21, LB_GETSELCOUNT, 0, 0) == LB_ERR);
        CHECK(dialog.GetSelectedItems(21).empty());
        CHECK(dialog.GetSelectedItems(99).empty());
        CHECK(probe.listChanges.empty());

        const auto window = reinterpret_cast<HWND>(dialog.GetWindowHandle());
        const int rowHeight = static_cast<int>(send(LB_GETITEMHEIGHT));
        REQUIRE(rowHeight > 0);
        const auto point = MAKELPARAM(4, 2 * rowHeight + 2);
        // USER32 also queries the thread's Ctrl and Shift state for extended
        // selection, even when the synthetic click has no modifier flags.
        BYTE previousKeys[256]{}, plainClick[256]{};
        REQUIRE(GetKeyboardState(previousKeys));
        REQUIRE(SetKeyboardState(plainClick));
        SendDlgItemMessageW(window, 20, WM_LBUTTONDOWN, MK_LBUTTON, point);
        SendDlgItemMessageW(window, 20, WM_LBUTTONUP, 0, point);
        REQUIRE(SetKeyboardState(previousKeys));
        CHECK(probe.listChanges == std::vector<int>{ 2 });
        if(flags == LBS_MULTIPLESEL)
            CHECK(dialog.GetSelectedItems(20) == std::vector<int>{ 2, 4 });
        else
            CHECK(dialog.GetSelectedItems(20) == std::vector<int>{ 2 });
        dialog.Close(IDOK);
    }
}

TEST_CASE(
    "win32dialog Windows editable combos expose text during input callbacks") {
    for(int flags : { CBS_DROPDOWN, CBS_SIMPLE }) {
        CAPTURE(flags);
        SelectionProbe probe;
        auto &dialog = *probe.dialog;
        DialogTemplate t;
        t.title = "win32dialog combo edit test";
        t.exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
        t.items = { { 22, "ComboBox", ItemType::ComboBox, flags, 0, 2, 2, 90,
                      50, "" },
                    { 23, "ComboBox", ItemType::ComboBox, CBS_DROPDOWNLIST, 0,
                      2, 54, 90, 44, "" } };
        REQUIRE(dialog.Create(t, &probe));
        REQUIRE(dialog.Open(true) == 0);
        dialog.Show(SW_HIDE);
        auto send = [&](unsigned msg, int w = 0, int l = 0,
                        const std::string *text = nullptr) {
            return dialog.SendItemMessage(22, msg, w, l, text);
        };
        const std::string first = "青色", second = "绿色", prefix = "绿";
        CHECK(send(CB_ADDSTRING, 0, 0, &first) == 0);
        CHECK(send(CB_ADDSTRING, 0, 0, &second) == 1);
        CHECK(send(CB_FINDSTRING, -1, 0, &prefix) == 1);
        CHECK(send(CB_SELECTSTRING, -1, 0, &prefix) == 1);
        CHECK(send(CB_SETITEMDATA, 1, 219) == TRUE);
        CHECK(send(CB_GETITEMDATA, 1) == 219);
        CHECK(send(CB_SETITEMDATA, 2, 219) == CB_ERR);
        CHECK(dialog.GetItemText(22) == second);
        CHECK(send(CB_LIMITTEXT, 1) == TRUE);
        dialog.SetItemText(22, "未选择");
        CHECK(send(CB_GETCURSEL) == 1);
        CHECK(dialog.GetItemText(22) == "未选择");
        CHECK(send(CB_SETEDITSEL, 0, MAKELONG(2, 1)) == TRUE);
        // Both pointer arguments must be ignored, including nonzero numbers.
        CHECK(send(CB_GETEDITSEL, 1, 1) == MAKELONG(1, 2));
        CHECK(send(CB_SETEDITSEL, 0, MAKELONG(0, -1)) == TRUE);
        CHECK(send(CB_GETEDITSEL) == MAKELONG(0, 3));
        CHECK(dialog.SendItemMessage(23, CB_GETEDITSEL, 0, 0) == CB_ERR);
        CHECK(dialog.SendItemMessage(23, CB_SETEDITSEL, 0, 0) == CB_ERR);
        CHECK(dialog.SendItemMessage(23, CB_LIMITTEXT, 1, 0) == CB_ERR);
        CHECK(probe.codes.empty());

        const auto window = reinterpret_cast<HWND>(dialog.GetWindowHandle());
        SendDlgItemMessageW(window, 22, WM_CHAR, L'文', 1);
        SendDlgItemMessageW(window, 22, WM_CHAR, L'字', 1);
        CHECK(probe.codes ==
              std::vector<int>{ CBN_EDITUPDATE, CBN_EDITCHANGE });
        CHECK(probe.texts == std::vector<std::string>{ "文", "文" });
        CHECK(probe.selections == std::vector<long>{ 1, 1 });
        CHECK(dialog.GetItemText(22) == "文");
        CHECK(send(CB_GETCURSEL) == -1);
        CHECK(send(CB_GETEDITSEL) == MAKELONG(1, 1));
        CHECK(send(CB_SETCURSEL, 0) == 0);
        SendDlgItemMessageW(window, 22, WM_KEYDOWN, VK_DOWN, 1);
        CHECK(probe.codes ==
              std::vector<int>{ CBN_EDITUPDATE, CBN_EDITCHANGE, CBN_SELENDOK,
                                CBN_SELCHANGE });
        CHECK(probe.texts ==
              std::vector<std::string>{ "文", "文", first, first });
        CHECK(probe.selections == std::vector<long>{ 1, 1, 1, 1 });
        CHECK(dialog.GetItemText(22) == second);
        CHECK(send(CB_SETCURSEL, -1) == CB_ERR);
        CHECK(dialog.GetItemText(22).empty());
        dialog.Close(IDOK);
    }
}

TEST_CASE("win32dialog Windows owner-drawn lists keep strings and numeric data "
          "separate") {
    Probe probe;
    auto &dialog = *probe.dialog;
    DialogTemplate t;
    t.title = "win32dialog item data test";
    t.exStyle = WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE;
    t.items = { { 30, "ListBox", ItemType::ListBox, LBS_OWNERDRAWFIXED, 0, 2, 2,
                  88, 36, "" } };
    REQUIRE(dialog.Create(t, &probe));
    REQUIRE(dialog.Open(true) == 0);
    dialog.Show(SW_HIDE);
    const auto window = reinterpret_cast<HWND>(dialog.GetWindowHandle());
    const DialogItemTemplate combo{ 31,
                                    "ComboBox",
                                    ItemType::ComboBox,
                                    CBS_DROPDOWNLIST | CBS_OWNERDRAWFIXED,
                                    0,
                                    2,
                                    46,
                                    88,
                                    50,
                                    "" };
    REQUIRE(dialog.AppendItems({ combo }));
    dialog.SetItemLong(31, GWL_STYLE, combo.style);
    CHECK((dialog.GetItemLong(30, GWL_STYLE) & LBS_HASSTRINGS) != 0);
    CHECK((dialog.GetItemLong(31, GWL_STYLE) & CBS_HASSTRINGS) != 0);
    const std::string text = "项目";
    REQUIRE(dialog.SendItemMessage(30, LB_ADDSTRING, 0, 0, &text) == 0);
    REQUIRE(dialog.SendItemMessage(31, CB_ADDSTRING, 0, 0, &text) == 0);
    CHECK(dialog.SendItemMessage(30, LB_SETITEMDATA, 0, 77) == TRUE);
    CHECK(dialog.SendItemMessage(31, CB_SETITEMDATA, 0, 88) == TRUE);
    CHECK(dialog.SendItemMessage(30, LB_GETITEMDATA, 0, 0) == 77);
    CHECK(dialog.SendItemMessage(31, CB_GETITEMDATA, 0, 0) == 88);
    wchar_t entry[8]{};
    CHECK(SendDlgItemMessageW(window, 30, LB_GETTEXT, 0,
                              reinterpret_cast<LPARAM>(entry)) == 2);
    CHECK(std::wstring(entry) == L"项目");
    entry[0] = 0;
    CHECK(SendDlgItemMessageW(window, 31, CB_GETLBTEXT, 0,
                              reinterpret_cast<LPARAM>(entry)) == 2);
    CHECK(std::wstring(entry) == L"项目");
    dialog.Close(IDOK);
}

TEST_CASE("win32dialog Windows measures fixed and variable owner-drawn rows") {
    OwnerProbe probe;
    auto &dialog = *probe.dialog;
    REQUIRE(dialog.Create(OwnerTemplate(), &probe));
    REQUIRE(dialog.Open(true) == 0);
    dialog.Show(SW_HIDE);
    const auto window = reinterpret_cast<HWND>(dialog.GetWindowHandle());
    CHECK(probe.initialized);
    REQUIRE(probe.beforeInit == 3);
    for(size_t i = 0; i < probe.beforeInit; ++i) {
        const auto &m = probe.measures[i];
        CHECK(m.index == -1);
        CHECK(m.height == 22);
        CHECK(m.data == 0);
    }
    CHECK(dialog.SendItemMessage(42, LB_GETITEMHEIGHT, 0, 0) == 29);
    CHECK(dialog.SendItemMessage(43, CB_GETITEMHEIGHT, 0, 0) == 29);
    const std::string first = "第一行", second = "第二行";
    REQUIRE(dialog.SendItemMessage(44, LVM_INSERTCOLUMNW, 0, 0, &first) == 0);
    REQUIRE(dialog.SendItemMessage(44, LVM_INSERTITEMW, 0, 0, &second) == 0);
    RECT rect{};
    REQUIRE(SendDlgItemMessageW(window, 44, LVM_GETITEMRECT, 0,
                                reinterpret_cast<LPARAM>(&rect)));
    CHECK(rect.bottom - rect.top == 29);
    for(int id : { 46, 47 }) {
        CAPTURE(id);
        const int add = id == 46 ? LB_ADDSTRING : CB_ADDSTRING;
        const int height = id == 46 ? LB_GETITEMHEIGHT : CB_GETITEMHEIGHT;
        probe.measures.clear();
        REQUIRE(dialog.SendItemMessage(id, add, 0, 0, &first) == 0);
        REQUIRE(dialog.SendItemMessage(id, add, 0, 0, &second) == 1);
        REQUIRE(probe.measures.size() == 2);
        CHECK(probe.measures[0].text == first);
        CHECK(probe.measures[1].text == second);
        CHECK(probe.measures[1].index == 1);
        CHECK(probe.measures[1].data == 0);
        CHECK(dialog.SendItemMessage(id, height, 0, 0) == 31);
        CHECK(dialog.SendItemMessage(id, height, 1, 0) == 32);
    }
    dialog.Close(IDOK);
}

TEST_CASE("win32dialog Windows paints owner-drawn values and restores the DC") {
    OwnerProbe probe;
    auto &dialog = *probe.dialog;
    REQUIRE(dialog.Create(OwnerTemplate(), &probe));
    REQUIRE(dialog.Open(true) == 0);
    dialog.Show(SW_HIDE);
    const auto window = reinterpret_cast<HWND>(dialog.GetWindowHandle());
    const std::string text = "行";
    REQUIRE(dialog.SendItemMessage(42, LB_ADDSTRING, 0, 0, &text) == 0);
    REQUIRE(dialog.SendItemMessage(43, CB_ADDSTRING, 0, 0, &text) == 0);
    REQUIRE(dialog.SendItemMessage(44, LVM_INSERTCOLUMNW, 0, 0, &text) == 0);
    REQUIRE(dialog.SendItemMessage(44, LVM_INSERTITEMW, 0, 0, &text) == 0);
    REQUIRE(dialog.SendItemMessage(45, TCM_INSERTITEMW, 0, 0, &text) == 0);
    dialog.SendItemMessage(42, LB_SETITEMDATA, 0, 42);
    dialog.SendItemMessage(43, CB_SETITEMDATA, 0, 43);

    auto dc = CreateCompatibleDC(nullptr);
    REQUIRE(dc);
    auto bitmap = CreateBitmap(128, 40, 1, 32, nullptr);
    REQUIRE(bitmap);
    const auto old = SelectObject(dc, bitmap);
    const auto original = GetTextColor(dc);
    DRAWITEMSTRUCT native{};
    native.itemAction = ODA_DRAWENTIRE;
    native.itemState = ODS_SELECTED;
    native.hDC = dc;
    native.rcItem = { 1, 2, 120, 35 };
    using Kind = DialogDrawCommand::Kind;
    const auto pixels = std::make_shared<DialogImage>(
        DialogImage{ 2,
                     2,
                     { 250, 10, 90, 255, 55, 255, 35, 0, 14, 34, 56, 128, 22,
                       185, 240, 255 } });
    probe.commands = {
        // Cover the entire text area. Red text must be painted last.
        { Kind::Rect, 0, 6, 119, 27, 0x00a045, 0x00a045 },
        { Kind::Line, 79, 3, 93, 3, 0x19ccaf },
        { Kind::Rect, 65, 2, 75, 6, 0x1525cc, 0xb4d4f1 },
        { Kind::Image, 98, 3, 100, 5, -1, -1, 1, pixels },
        // Deliberately extend beyond the left, right and bottom edges.
        { Kind::Rect, -5, 27, 125, 40, 0x4365ce, 0x4365ce },
    };
    const UINT types[] = { ODT_BUTTON,   ODT_STATIC,   ODT_LISTBOX,
                           ODT_COMBOBOX, ODT_LISTVIEW, ODT_TAB };
    for(int id = 40; id <= 45; ++id) {
        CAPTURE(id);
        native.CtlType = types[id - 40];
        native.CtlID = id;
        native.hwndItem = GetDlgItem(window, id);
        probe.paints.clear();
        PatBlt(dc, 0, 0, 128, 40, BLACKNESS);
        SendMessageW(window, WM_DRAWITEM, id,
                     reinterpret_cast<LPARAM>(&native));
        CHECK(probe.paints.size() == 1);
        if(!probe.paints.empty()) {
            const auto &draw = probe.paints.front();
            CHECK(draw.id == id);
            CHECK(draw.type == int(native.CtlType));
            CHECK(draw.index == 0);
            CHECK(draw.action == ODA_DRAWENTIRE);
            CHECK(draw.state == ODS_SELECTED);
            CHECK(draw.data == ((id == 42 || id == 43) ? id : 0));
            CHECK(draw.height == 33);
            CHECK(draw.rect.left == 1);
            CHECK(draw.rect.right == 120);
            CHECK(draw.text == (id == 40 ? "按钮" : id == 41 ? "标签" : text));
        }
        const auto background = RGB(0x12, 0x65, 0xab);
        CHECK(GetPixel(dc, 8, 6) == background);
        CHECK(GetPixel(dc, 97, 15) == RGB(0, 0xa0, 0x45));
        CHECK(GetPixel(dc, 80, 5) == RGB(0x19, 0xcc, 0xaf));
        CHECK(GetPixel(dc, 94, 5) == RGB(0x19, 0xcc, 0xaf));
        CHECK(GetPixel(dc, 95, 5) == background);
        CHECK(GetPixel(dc, 66, 4) == RGB(0x15, 0x25, 0xcc));
        CHECK(GetPixel(dc, 69, 5) == RGB(0xb4, 0xd4, 0xf1));
        CHECK(GetPixel(dc, 75, 7) == RGB(0x15, 0x25, 0xcc));
        CHECK(GetPixel(dc, 76, 7) == background);
        CHECK(GetPixel(dc, 99, 5) == RGB(250, 10, 90));
        CHECK(GetPixel(dc, 100, 5) == background);
        CHECK(GetPixel(dc, 100, 6) == RGB(22, 185, 240));
        CHECK(GetPixel(dc, 101, 6) == background);
        CHECK(GetPixel(dc, 100, 7) == background);
        // The source is straight RGBA, while GDI rounds premultiplied
        // channels before compositing them onto the custom background.
        const auto mixed = GetPixel(dc, 99, 6);
        CHECK(std::abs(int(GetRValue(mixed)) - 16) <= 1);
        CHECK(std::abs(int(GetGValue(mixed)) - 67) <= 1);
        CHECK(std::abs(int(GetBValue(mixed)) - 113) <= 1);
        CHECK(GetPixel(dc, 1, 34) == RGB(0x43, 0x65, 0xce));
        CHECK(GetPixel(dc, 119, 34) == RGB(0x43, 0x65, 0xce));
        CHECK(GetPixel(dc, 0, 34) == RGB(0, 0, 0));
        CHECK(GetPixel(dc, 120, 34) == RGB(0, 0, 0));
        CHECK(GetPixel(dc, 119, 35) == RGB(0, 0, 0));
        CHECK(GetPixel(dc, 0, 0) == RGB(0, 0, 0));
        bool hasRedText = false;
        for(int y = 8; y < 28 && !hasRedText; ++y) {
            for(int x = 4; x < 110; ++x) {
                const auto color = GetPixel(dc, x, y);
                if(GetRValue(color) > GetBValue(color) + 80) {
                    hasRedText = true;
                    break;
                }
            }
        }
        CHECK(hasRedText);
        CHECK(GetTextColor(dc) == original);
    }
    PatBlt(dc, 0, 0, 128, 40, BLACKNESS);
    const int saved = SaveDC(dc);
    IntersectClipRect(dc, 84, 3, 88, 10);
    SendMessageW(window, WM_DRAWITEM, native.CtlID,
                 reinterpret_cast<LPARAM>(&native));
    RestoreDC(dc, saved);
    CHECK(GetPixel(dc, 83, 5) == RGB(0, 0, 0));
    CHECK(GetPixel(dc, 84, 5) == RGB(0x19, 0xcc, 0xaf));
    CHECK(GetPixel(dc, 88, 5) == RGB(0, 0, 0));

    probe.commands.clear();
    SendMessageW(window, WM_DRAWITEM, native.CtlID,
                 reinterpret_cast<LPARAM>(&native));
    CHECK(GetPixel(dc, 84, 5) == RGB(0x12, 0x65, 0xab));
    probe.destroyOn = WM_DRAWITEM;
    PatBlt(dc, 0, 0, 128, 40, BLACKNESS);
    SendMessageW(window, WM_DRAWITEM, native.CtlID,
                 reinterpret_cast<LPARAM>(&native));
    CHECK_FALSE(dialog.IsValid());
    CHECK(GetPixel(dc, 8, 6) == RGB(0, 0, 0));
    SelectObject(dc, old);
    DeleteObject(bitmap);
    DeleteDC(dc);
}

TEST_CASE("win32dialog Windows may be destroyed from a measure callback") {
    OwnerProbe probe;
    probe.destroyOn = WM_MEASUREITEM;
    REQUIRE(probe.dialog->Create(OwnerTemplate(), &probe));
    CHECK(probe.dialog->Open(true) == 0);
    CHECK_FALSE(probe.dialog->IsValid());
    CHECK_FALSE(probe.initialized);
    CHECK(probe.measures.size() == 1);
}
