#include <catch2/catch_test_macros.hpp>

#include "Win32DialogMemory.h"
#include "Win32DialogDrawing.h"

namespace {
    using namespace krkr::dialog;
    using Action = MemoryDialogBackend::Action;

    struct ModelObserver final : DialogCallback {
        MemoryDialogBackend dialog;
        std::vector<int> notifications;
        std::vector<long> tabSelections;
        int source = 0;
        bool vetoTab = false;
        bool cancelHandled = false;
        bool destroyOnChange = false;
        int scrollCode = -1;
        std::vector<std::string> commandText;
        std::vector<long> commandSelection;
        std::vector<int> commands;
        std::vector<long> popupStates;
        std::vector<DialogDrawItem> drawings;
        bool closeOnDraw = false;
        bool OnOwnerItem(int msg, DialogDrawItem &item) override {
            if(msg == win32::WM_MEASUREITEM)
                item.height = 23 + item.index;
            else {
                drawings.push_back(item);
                item.text = "custom";
                item.background = 0x123456;
                if(closeOnDraw)
                    dialog.Destroy();
            }
            return true;
        }

        void Open(const DialogItemTemplate &item) {
            DialogTemplate t;
            t.items.push_back(item);
            REQUIRE(dialog.Create(t, this));
            dialog.Open(true);
        }
        bool OnInit(int, long, long) override { return true; }
        bool OnCommand(int, long wp, long) override {
            const int id = wp & 0xffff;
            commands.push_back((wp >> 16) & 0xffff);
            commandText.push_back(dialog.GetItemText(id));
            popupStates.push_back(
                dialog.SendItemMessage(id, win32::CB_GETDROPPEDSTATE, 0, 0));
            commandSelection.push_back(
                dialog.SendItemMessage(id, win32::CB_GETCURSEL, 0, 0));
            if(destroyOnChange)
                dialog.Destroy();
            return wp == win32::IDCANCEL && cancelHandled;
        }
        bool OnNotify(long, int from, int code, long) override {
            source = from;
            notifications.push_back(code);
            if(code == win32::TCN_SELCHANGING || code == win32::TCN_SELCHANGE)
                tabSelections.push_back(
                    dialog.SendItemMessage(from, win32::TCM_GETCURSEL, 0, 0));
            if(code == win32::TCN_SELCHANGING && destroyOnChange)
                dialog.Destroy();
            return code == win32::TCN_SELCHANGING && vetoTab;
        }
        bool OnSize(int, long, long) override { return false; }
        bool OnHScroll(int, long, long) override { return false; }
        bool OnVScroll(int, long wp, long lp) override {
            source = static_cast<int>(lp);
            scrollCode = wp & 0xffff;
            return true;
        }
    };
} // namespace

TEST_CASE("win32dialog scroll pages constrain thumb positions") {
    ModelObserver observer;
    observer.Open({ 41, "ScrollBar", ItemType::ScrollBar,
                    win32::WS_VISIBLE | win32::SBS_VERT });
    auto &dialog = observer.dialog;
    DialogScrollInfo info;
    CHECK_FALSE(dialog.GetScrollInfo(99, info));
    REQUIRE(dialog.SetScrollInfo(41, { 99, -10, 99, 10 }));
    REQUIRE(dialog.GetScrollInfo(41, info));
    CHECK(info.min == -10);
    CHECK(info.max == 99);
    CHECK(info.page == 10);
    CHECK(info.pos == 90);
    CHECK_FALSE(dialog.DispatchInput(Action::Scroll, 41, 91));
    REQUIRE(dialog.DispatchInput(Action::Scroll, 41, -4));
    CHECK(observer.source == 41);
    CHECK(observer.scrollCode == win32::SB_THUMBTRACK);
    REQUIRE(dialog.GetScrollInfo(41, info));
    CHECK(info.pos == -4);
    REQUIRE(dialog.SetScrollInfo(41, { 50, 0, 9, 20 }));
    REQUIRE(dialog.GetScrollInfo(41, info));
    CHECK(info.page == 10);
    CHECK(info.pos == 0);
}

TEST_CASE(
    "win32dialog progress messages report old values and clamp positions") {
    ModelObserver observer;
    observer.Open(
        { 42, "msctls_progress32", ItemType::Progress, win32::WS_VISIBLE });
    auto &dialog = observer.dialog;
    dialog.SendItemMessage(42, win32::PBM_SETRANGE32, 0, 200);
    CHECK(dialog.SendItemMessage(42, win32::PBM_SETPOS, 35, 0) == 0);
    CHECK(dialog.SendItemMessage(42, win32::PBM_DELTAPOS, 10, 0) == 35);
    CHECK(dialog.SendItemMessage(42, win32::PBM_SETSTEP, 5, 0) == 10);
    CHECK(dialog.SendItemMessage(42, win32::PBM_STEPIT, 0, 0) == 45);
    CHECK(dialog.SendItemMessage(42, win32::PBM_GETPOS, 0, 0) == 50);
    CHECK(dialog.SendItemMessage(42, win32::PBM_SETPOS, 600, 0) == 50);
    CHECK(dialog.SendItemMessage(42, win32::PBM_GETPOS, 0, 0) == 200);
    CHECK_FALSE(dialog.DispatchInput(Action::Scroll, 42, 42));
    DialogScrollInfo info;
    CHECK_FALSE(dialog.GetScrollInfo(42, info));
}

TEST_CASE("win32dialog tab notifications expose old and new selections") {
    ModelObserver observer;
    observer.Open({ 43, "SysTabControl32", ItemType::Tab, win32::WS_VISIBLE });
    auto &dialog = observer.dialog;
    const std::string first = "First", second = "Second";
    REQUIRE(dialog.SendItemMessage(43, win32::TCM_INSERTITEMW, 0, 0, &first) ==
            0);
    REQUIRE(dialog.SendItemMessage(43, win32::TCM_INSERTITEMW, 1, 0, &second) ==
            1);
    CHECK(dialog.SendItemMessage(43, win32::TCM_GETITEMCOUNT, 0, 0) == 2);
    CHECK(dialog.SendItemMessage(43, win32::TCM_GETCURSEL, 0, 0) == 0);
    CHECK(dialog.SendItemMessage(43, win32::TCM_SETCURSEL, 1, 0) == 0);
    CHECK(observer.notifications.empty());
    CHECK_FALSE(dialog.DispatchInput(Action::Select, 43, 2));
    observer.vetoTab = true;
    dialog.DispatchInput(Action::Select, 43, 0);
    CHECK(dialog.SendItemMessage(43, win32::TCM_GETCURSEL, 0, 0) == 1);
    CHECK(observer.source == 43);
    CHECK(observer.notifications == std::vector<int>{ win32::TCN_SELCHANGING });
    observer.vetoTab = false;
    REQUIRE(dialog.DispatchInput(Action::Select, 43, 0));
    CHECK(observer.notifications ==
          std::vector<int>{ win32::TCN_SELCHANGING, win32::TCN_SELCHANGING,
                            win32::TCN_SELCHANGE });
    CHECK(observer.tabSelections == std::vector<long>{ 1, 1, 0 });
    SECTION("deleting an item updates the count") {
        REQUIRE(dialog.SendItemMessage(43, win32::TCM_DELETEITEM, 1, 0));
        CHECK(dialog.SendItemMessage(43, win32::TCM_GETITEMCOUNT, 0, 0) == 1);
    }
    SECTION("destroying the dialog during validation stops notifications") {
        observer.destroyOnChange = true;
        dialog.DispatchInput(Action::Select, 43, 1);
        CHECK_FALSE(dialog.IsValid());
        CHECK(observer.notifications.back() == win32::TCN_SELCHANGING);
    }
}

TEST_CASE("win32dialog list view selection is reported by WM_NOTIFY") {
    ModelObserver observer;
    observer.Open({ 44, "SysListView32", ItemType::ListView,
                    win32::WS_VISIBLE | win32::LVS_REPORT });
    auto &dialog = observer.dialog;
    const std::string column = "Title", row = "Row";
    REQUIRE(dialog.SendItemMessage(44, win32::LVM_INSERTCOLUMNW, 0, 0,
                                   &column) == 0);
    REQUIRE(dialog.SendItemMessage(44, win32::LVM_INSERTITEMW, 0, 0, &row) ==
            0);
    CHECK(dialog.SendItemMessage(44, win32::LVM_GETITEMCOUNT, 0, 0) == 1);
    CHECK_FALSE(dialog.DispatchInput(Action::Select, 44, 1));
    CHECK(observer.notifications.empty());
    REQUIRE(dialog.DispatchInput(Action::Select, 44, 0));
    REQUIRE_FALSE(observer.notifications.empty());
    CHECK(observer.notifications.back() == win32::LVN_ITEMCHANGED);
    CHECK(observer.source == 44);
    CHECK(dialog.SendItemMessage(44, win32::LVM_GETSELECTEDCOUNT, 0, 0) == 1);
    REQUIRE(dialog.SendItemMessage(44, win32::LVM_DELETEALLITEMS, 0, 0));
    CHECK(dialog.SendItemMessage(44, win32::LVM_GETSELECTEDCOUNT, 0, 0) == 0);
}

TEST_CASE("win32dialog handled cancellation leaves a dialog open") {
    ModelObserver observer;
    observer.Open({ 45, "Button", ItemType::Button, win32::WS_VISIBLE });
    observer.cancelHandled = true;
    REQUIRE(observer.dialog.DispatchInput(Action::Cancel));
    CHECK(observer.dialog.IsValid());
    observer.cancelHandled = false;
    REQUIRE(observer.dialog.DispatchInput(Action::Cancel));
    CHECK_FALSE(observer.dialog.IsValid());
}

TEST_CASE(
    "win32dialog multiselect keeps the caret independent of selected indices") {
    using namespace win32;
    for(int flags : { LBS_MULTIPLESEL, LBS_EXTENDEDSEL }) {
        ModelObserver o;
        o.Open({ 51, "ListBox", ItemType::ListBox,
                 int(WS_VISIBLE | LBS_NOTIFY | flags) });
        auto &d = o.dialog;
        auto send = [&](unsigned msg, int wp = 0, int lp = 0) {
            return d.SendItemMessage(51, msg, wp, lp);
        };
        CHECK(send(LB_GETCURSEL) == 0);
        CHECK(send(LB_GETANCHORINDEX) == -1);
        for(int i = 0; i < 6; ++i) {
            const auto row = std::to_string(i);
            REQUIRE(d.SendItemMessage(51, LB_ADDSTRING, 0, 0, &row) == i);
        }
        CHECK(send(LB_SETSEL, 1, 1) == 0);
        CHECK(send(LB_SETSEL, 1, 4) == 0);
        CHECK(send(LB_SETSEL, 1, 6) == -1);
        CHECK(send(LB_GETCURSEL) == 4);
        CHECK(send(LB_GETSELCOUNT) == 2);
        CHECK(send(LB_GETSELITEMS, 1) == 1);
        CHECK(send(LB_GETSELITEMS, 6, 9) == -1);
        CHECK(send(LB_SETCURSEL, 0) == -1);
        CHECK(send(LB_GETSEL, 1) == 1);
        CHECK(send(LB_SETCARETINDEX, 3) == 0);
        CHECK(send(LB_GETANCHORINDEX) == 4);
        CHECK(send(LB_GETCURSEL) == 3);
        CHECK(send(LB_SELITEMRANGE, 1, 1 | (3 << 16)) == 0);
        CHECK(send(LB_SELITEMRANGEEX, 3, 2) == 0);
        CHECK(d.GetSelectedItems(51) == std::vector<int>{ 1, 4 });
        const std::string inserted = "start";
        CHECK(d.SendItemMessage(51, LB_INSERTSTRING, 0, 0, &inserted) == 0);
        CHECK(d.GetSelectedItems(51) == std::vector<int>{ 2, 5 });
        CHECK(send(LB_DELETESTRING, 0) == 6);
        CHECK(send(LB_GETANCHORINDEX) == -1);
        const std::vector<int> invalid{ 0, 6 }, repeated{ 2, 2 },
            clicked{ 5, 0 };
        CHECK_FALSE(
            d.DispatchInput(Action::Select, 51, 2, {}, -1, &invalid, 0));
        CHECK_FALSE(
            d.DispatchInput(Action::Select, 51, 2, {}, -1, &repeated, 0));
        CHECK_FALSE(
            d.DispatchInput(Action::Select, 51, 2, {}, -1, &clicked, 6));
        CHECK(d.GetSelectedItems(51) == std::vector<int>{ 1, 4 });
        CHECK(o.commands.empty());
        REQUIRE(d.DispatchInput(Action::Select, 51, 2, {}, -1, &clicked, 0));
        CHECK(o.commands == std::vector<int>{ LBN_SETFOCUS, LBN_SELCHANGE });
        CHECK(d.GetSelectedItems(51) == std::vector<int>{ 0, 5 });
        CHECK(send(LB_GETCURSEL) == 2);
        CHECK(send(LB_GETANCHORINDEX) == 0);
        CHECK(send(LB_RESETCONTENT) == 0);
        CHECK(send(LB_GETSELCOUNT) == 0);
        CHECK(send(LB_GETCURSEL) == 0);
    }
}

TEST_CASE("win32dialog combo callbacks expose user text and prior selection") {
    using namespace win32;
    for(int flags : { CBS_SIMPLE, CBS_DROPDOWN }) {
        ModelObserver o;
        o.Open({ 52, "ComboBox", ItemType::ComboBox, int(WS_VISIBLE | flags) });
        auto &d = o.dialog;
        auto send = [&](unsigned msg, int wp = 0, int lp = 0) {
            return d.SendItemMessage(52, msg, wp, lp);
        };
        d.SetItemFocus(52);
        const std::string a = "Alpha", b = "Beta", prefix = "b", input = "文😀";
        REQUIRE(d.SendItemMessage(52, CB_ADDSTRING, 0, 0, &a) == 0);
        REQUIRE(d.SendItemMessage(52, CB_ADDSTRING, 0, 0, &b) == 1);
        CHECK(d.SendItemMessage(52, CB_SELECTSTRING, -1, 0, &prefix) == 1);
        CHECK(d.GetItemText(52) == b);
        CHECK(send(CB_SETEDITSEL, 0, -65535) == 1);
        CHECK(send(CB_GETEDITSEL) == (1 | (4 << 16)));
        CHECK(send(CB_LIMITTEXT, 3) == 1);
        CHECK_FALSE(d.DispatchInput(Action::Edit, 52, 0, input + "x"));
        CHECK_FALSE(d.DispatchInput(Action::Edit, 52, 0, input, 4));
        CHECK(o.commands.empty());
        REQUIRE(d.DispatchInput(Action::Edit, 52, 0, input, 1));
        CHECK(o.commands == std::vector<int>{ CBN_EDITUPDATE, CBN_EDITCHANGE });
        CHECK(o.commandSelection == std::vector<long>{ 1, 1 });
        CHECK(o.commandText == std::vector<std::string>{ input, input });
        CHECK(send(CB_GETCURSEL) == -1);
        CHECK(send(CB_GETEDITSEL) == 0x10001);
        REQUIRE(d.DispatchInput(Action::Select, 52, 0));
        CHECK(o.commands ==
              std::vector<int>{ CBN_EDITUPDATE, CBN_EDITCHANGE, CBN_SELENDOK,
                                CBN_SELCHANGE });
        CHECK(o.commandText.back() == input);
        CHECK(o.commandSelection.back() == 0);
        CHECK(d.GetItemText(52) == a);
        o.destroyOnChange = true;
        REQUIRE(d.DispatchInput(Action::Edit, 52, 0, "z"));
        CHECK(o.commands.size() == 5);
        CHECK_FALSE(d.IsValid());
    }
}

TEST_CASE("win32dialog owner drawing keeps row data outside display text") {
    using namespace win32;
    ModelObserver o;
    o.Open({ 53, "ListBox", ItemType::ListBox,
             WS_VISIBLE | LBS_MULTIPLESEL | LBS_OWNERDRAWVARIABLE });
    auto &d = o.dialog;
    const std::string text = "original";
    for(int i = 0; i < 2; ++i)
        REQUIRE(d.SendItemMessage(53, LB_ADDSTRING, 0, 0, &text) == i);
    REQUIRE(d.SendItemMessage(53, LB_SETSEL, 1, 1) == 0);
    REQUIRE(d.SendItemMessage(53, LB_SETITEMDATA, 1, 87) == 1);
    CHECK(d.SendItemMessage(53, LB_GETITEMHEIGHT, 1, 0) == 24);
    d.RefreshOwnerDraw();
    REQUIRE(o.drawings.size() == 2);
    CHECK(o.drawings[0].height == 23);
    CHECK(o.drawings[1].rect.top == 23);
    CHECK(o.drawings[1].state & ODS_SELECTED);
    CHECK(o.drawings[1].text == text);
    CHECK(o.drawings[1].data == 87);
    CHECK(d.SendItemMessage(53, LB_GETTEXTLEN, 1, 0) == 8);
    o.closeOnDraw = true;
    d.RefreshOwnerDraw();
    CHECK(o.drawings.size() == 3);
    CHECK_FALSE(d.IsValid());
}

TEST_CASE("win32dialog dropdown reports its previous state until CLOSEUP") {
    using namespace win32;
    ModelObserver o;
    o.Open({ 54, "ComboBox", ItemType::ComboBox, WS_VISIBLE | CBS_DROPDOWN });
    auto &d = o.dialog;
    d.SetItemFocus(54);
    const std::string first = "Alpha", second = "Beta";
    REQUIRE(d.SendItemMessage(54, CB_ADDSTRING, 0, 0, &first) == 0);
    REQUIRE(d.SendItemMessage(54, CB_ADDSTRING, 0, 0, &second) == 1);
    REQUIRE(d.SendItemMessage(54, CB_SETCURSEL, 0, 0) == 0);
    REQUIRE(d.SelectText(54, 2, 4));
    CHECK_FALSE(d.SelectText(54, 1, 6));
    CHECK(d.SendItemMessage(54, CB_GETEDITSEL, 0, 0) == 0x40002);
    CHECK(o.commands.empty());
    REQUIRE(d.SendItemMessage(54, CB_SHOWDROPDOWN, 1, 0) == 1);
    CHECK(d.SendItemMessage(54, CB_GETDROPPEDSTATE, 0, 0) == 1);
    REQUIRE(d.DispatchInput(Action::Select, 54, 1));
    CHECK(o.commands ==
          std::vector<int>{ CBN_DROPDOWN, CBN_SELENDOK, CBN_CLOSEUP,
                            CBN_SELCHANGE });
    CHECK(o.popupStates == std::vector<long>{ 0, 1, 0, 0 });
    CHECK(o.commandText ==
          std::vector<std::string>{ first, first, first, first });
    CHECK(d.GetItemText(54) == second);
    CHECK_FALSE(d.DispatchInput(Action::Browse, 54, 0));
    o.commands.clear();
    o.popupStates.clear();
    REQUIRE(d.SetPopup(54, true, true));
    REQUIRE(d.DispatchInput(Action::Browse, 54, 0));
    REQUIRE(d.SetPopup(54, false, true));
    CHECK(o.commands ==
          std::vector<int>{ CBN_DROPDOWN, CBN_SELCHANGE, CBN_SELENDCANCEL,
                            CBN_CLOSEUP });
    CHECK(o.popupStates == std::vector<long>{ 0, 1, 1, 0 });
    CHECK(d.GetItemText(54) == first);
}

TEST_CASE(
    "win32dialog transfers list and combo focus before user notifications") {
    using namespace win32;
    ModelObserver o;
    DialogTemplate t;
    t.items = { { 55, "ListBox", ItemType::ListBox,
                  WS_VISIBLE | LBS_NOTIFY | LBS_EXTENDEDSEL },
                { 56, "ComboBox", ItemType::ComboBox,
                  WS_VISIBLE | CBS_DROPDOWN },
                { 57, "ComboBox", ItemType::ComboBox, WS_VISIBLE | CBS_SIMPLE },
                { 58, "Button", ItemType::Button, WS_VISIBLE | BS_OWNERDRAW } };
    auto &d = o.dialog;
    REQUIRE(d.Create(t, &o));
    d.Open(true);
    REQUIRE(d.FocusInput(55));
    REQUIRE(d.DispatchInput(Action::Edit, 56, 0, "text"));
    REQUIRE(d.FocusInput(57));
    REQUIRE(d.DispatchInput(Action::Click, 58));
    CHECK(o.commands ==
          std::vector<int>{ LBN_SETFOCUS, LBN_KILLFOCUS, CBN_SETFOCUS,
                            CBN_EDITUPDATE, CBN_EDITCHANGE, CBN_SELENDCANCEL,
                            CBN_KILLFOCUS, CBN_SETFOCUS, CBN_KILLFOCUS,
                            BN_CLICKED });
    o.destroyOnChange = true;
    REQUIRE(d.DispatchInput(Action::Edit, 56, 0, "more"));
    CHECK_FALSE(d.IsValid());
    CHECK(o.commands.back() == CBN_SETFOCUS);
}

TEST_CASE(
    "win32dialog owner operations use local pixels and source-over RGBA") {
    using Kind = DialogDrawCommand::Kind;
    DialogDrawItem d;
    REQUIRE(RasterizeDrawing(d, 4, 4).rgba.empty());
    const auto pixel = [](const DialogImage &image, int x, int y) {
        const auto i = (y * image.width + x) * 4;
        return std::uint32_t(image.rgba.at(i)) << 24 |
            std::uint32_t(image.rgba.at(i + 1)) << 16 |
            std::uint32_t(image.rgba.at(i + 2)) << 8 | image.rgba.at(i + 3);
    };
    SECTION("clipping preserves source origin, draw order and alpha") {
        auto sprite = std::make_shared<DialogImage>(
            DialogImage{ 2, 1, { 255, 0, 0, 128, 0, 0, 255, 0 } });
        d.commands = { { Kind::Rect, -2, 1, 5, 4, 0xff8000, 0x0000ff, 1 },
                       { Kind::Image, -1, 0, 5, 3, -1, -1, 1, sprite } };
        const auto image = RasterizeDrawing(d, 5, 5);
        CHECK(pixel(image, 0, 0) == 0xff000080u);
        CHECK(pixel(image, 1, 0) == 0xff000080u);
        CHECK(pixel(image, 2, 0) == 0x00000000u);
        CHECK(pixel(image, 0, 2) == 0x80007fffu);
        CHECK(pixel(image, 2, 2) == 0x0000ffffu);
        CHECK(pixel(image, 4, 2) == 0xff8000ffu);
        CHECK(pixel(image, 2, 3) == 0xff8000ffu);
        CHECK(pixel(image, 1, 4) == 0u);
        d.commands.push_back({ Kind::Image, 0, 0, 2, 1, -1, -1, 1, sprite });
        CHECK(pixel(RasterizeDrawing(d, 5, 5), 0, 0) == 0xff0000c0u);
    }
    SECTION("reversed steep lines include endpoints and even strokes") {
        d.commands = { { Kind::Line, 2, 3, 1, 0, 0x00ff00 },
                       { Kind::Line, 4, 2, 4, 2, 0x0080ff, -1, 2 } };
        const auto image = RasterizeDrawing(d, 6, 5);
        CHECK(pixel(image, 1, 0) == 0x00ff00ffu);
        CHECK(pixel(image, 2, 3) == 0x00ff00ffu);
        CHECK(pixel(image, 2, 2) == 0x00ff00ffu);
        CHECK(pixel(image, 3, 1) == 0x0080ffffu);
        CHECK(pixel(image, 4, 2) == 0x0080ffffu);
        CHECK(pixel(image, 5, 2) == 0u);
        CHECK(pixel(image, 4, 3) == 0u);
    }
    SECTION("malformed image, empty bounds and oversized targets are safe") {
        auto bad = std::make_shared<DialogImage>(DialogImage{ 2, 2, { 1, 2 } });
        d.commands = { { Kind::Rect, 5, 2, 1, 3, 0 },
                       { Kind::Image, 0, 0, 2, 2, -1, -1, 1, bad } };
        CHECK(RasterizeDrawing(d, 0, 4).rgba.empty());
        CHECK(RasterizeDrawing(d, INT32_MAX, INT32_MAX).rgba.empty());
        CHECK(RasterizeDrawing(d, 2, 2).rgba ==
              std::vector<std::uint8_t>(16, 0));
    }
}
