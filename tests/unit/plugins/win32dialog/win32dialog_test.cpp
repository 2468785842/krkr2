#include <catch2/catch_test_macros.hpp>

#include "Win32DialogImage.h"
#include "Win32DialogMemory.h"

namespace {
    using namespace krkr::dialog;

    struct Bitmap {
        unsigned bpp;
        int pitch;
        const std::uint8_t *top;

        unsigned GetWidth() const { return 2; }
        unsigned GetHeight() const { return 2; }
        unsigned GetBPP() const { return bpp; }
        int GetPitchBytes() const { return pitch; }
        const void *GetScanLine(unsigned y) const {
            return top + static_cast<int>(y) * pitch;
        }
    };

    struct Callback : DialogCallback {
        MemoryDialogBackend dialog;
        bool cancelDuringInit = false;
        int command = -1;

        bool OnInit(int, long, long) override {
            if(cancelDuringInit)
                dialog.Close(0);
            return true;
        }
        bool OnCommand(int, long wp, long) override {
            command = static_cast<int>(wp);
            dialog.Close(57);
            return true;
        }
        bool OnNotify(long, int, int, long) override { return false; }
        bool OnSize(int, long, long) override { return false; }
        bool OnHScroll(int, long, long) override { return false; }
        bool OnVScroll(int, long, long) override { return false; }
    };
} // namespace

TEST_CASE("win32dialog preview preserves RGBA, alpha and scanline order") {
    const std::uint8_t pixels[] = { 225, 82, 19, 128, 19, 82, 225, 255, 7, 7,
                                    1,   2,  3,  0,   4,  5,  6,   255, 8, 8 };
    DialogImage image;
    REQUIRE(CopyDialogImage(Bitmap{ 32, 10, pixels }, false, image));
    CHECK(image.width == 2);
    CHECK(image.height == 2);
    CHECK(image.rgba ==
          std::vector<std::uint8_t>{ 225, 82, 19, 128, 19, 82, 225, 255, 1, 2,
                                     3, 0, 4, 5, 6, 255 });

    REQUIRE(CopyDialogImage(Bitmap{ 32, -10, pixels + 10 }, true, image));
    CHECK(image.rgba ==
          std::vector<std::uint8_t>{ 1, 2, 3, 255, 4, 5, 6, 255, 225, 82, 19,
                                     255, 19, 82, 225, 255 });
    CHECK(pixels[3] == 128);
}

TEST_CASE("win32dialog expands gray previews and rejects truncated rows") {
    const std::uint8_t pixels[] = { 7, 128, 0, 191, 255, 0 };
    DialogImage image;
    REQUIRE(CopyDialogImage(Bitmap{ 8, 3, pixels }, false, image));
    CHECK(image.rgba ==
          std::vector<std::uint8_t>{ 7, 7, 7, 255, 128, 128, 128, 255, 191, 191,
                                     191, 255, 255, 255, 255, 255 });
    CHECK_FALSE(CopyDialogImage(Bitmap{ 32, 3, pixels }, false, image));
    CHECK_FALSE(CopyDialogImage(Bitmap{ 8, 1, pixels }, false, image));
}

TEST_CASE("win32dialog headless respects close results and modeless lifetime") {
    Callback callback;
    auto &dialog = callback.dialog;
    REQUIRE(dialog.Create({}, &callback));
    CHECK(dialog.Open(false) == 57);
    CHECK(callback.command == win32::IDOK);
    CHECK_FALSE(dialog.IsValid());
    dialog.Destroy();
    callback.cancelDuringInit = true;
    callback.command = -1;
    REQUIRE(dialog.Create({}, &callback));
    CHECK(dialog.Open(false) == 0);
    CHECK(callback.command == -1);
    dialog.Destroy();
    callback.cancelDuringInit = false;
    REQUIRE(dialog.Create({}, &callback));
    CHECK(dialog.Open(true) == 0);
    CHECK(dialog.IsValid());
    CHECK(callback.command == -1);
    dialog.Close(win32::IDCANCEL);
    CHECK_FALSE(dialog.IsValid());
}

TEST_CASE(
    "win32dialog keeps radio groups, UTF-8 lists and slider ranges separate") {
    DialogTemplate t;
    t.items = { { 1, "Button", ItemType::Radio, win32::WS_GROUP },
                { 2, "Button", ItemType::Radio },
                { 3, "Button", ItemType::Radio, win32::WS_GROUP },
                { 4, "Edit", ItemType::Edit, win32::WS_DISABLED },
                { 5, "ComboBox", ItemType::ComboBox },
                { 6, "msctls_trackbar32", ItemType::TrackBar } };
    MemoryDialogBackend dialog;
    REQUIRE(dialog.Create(t, nullptr));
    CHECK_FALSE(dialog.GetItemEnabled(4));
    dialog.SendItemMessage(2, win32::BM_SETCHECK, 1, 0);
    dialog.SendItemMessage(1, win32::BM_SETCHECK, 0, 0);
    CHECK(dialog.SendItemMessage(1, win32::BM_GETCHECK, 0, 0) == 0);
    CHECK(dialog.SendItemMessage(2, win32::BM_GETCHECK, 0, 0) == 1);
    CHECK(dialog.SendItemMessage(3, win32::BM_GETCHECK, 0, 0) == 1);
    const std::string text = "截图";
    dialog.SendItemMessage(4, win32::EM_REPLACESEL, 0, 0, &text);
    CHECK(dialog.GetItemText(4) == text);
    CHECK(dialog.SendItemMessage(5, win32::CB_INSERTSTRING, -1, 0, &text) == 0);
    CHECK(dialog.SendItemMessage(5, win32::CB_GETCOUNT, 0, 0) == 1);
    dialog.SendItemMessage(6, win32::TBM_SETRANGEMIN, 1, 5);
    dialog.SendItemMessage(6, win32::TBM_SETRANGEMAX, 1, 75);
    CHECK(dialog.SendItemMessage(6, win32::TBM_GETRANGEMIN, 0, 0) == 5);
    CHECK(dialog.SendItemMessage(6, win32::TBM_GETRANGEMAX, 0, 0) == 75);
}
