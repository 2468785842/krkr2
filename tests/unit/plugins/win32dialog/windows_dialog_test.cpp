#include <catch2/catch_test_macros.hpp>

#include "Win32DialogBackend.h"

#include <windows.h>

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

    struct Probe final : DialogCallback {
        std::shared_ptr<DialogBackend> dialog = CreatePlatformDialogBackend();
        bool save = false;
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
