"""Verify concurrent modeless dialogs with Win32 input or the opt-in SDL driver."""

import re
import time
from ctypes import wintypes

from dialog_tgui import Probe, ensure_utf8_console, run_probe


class ControlsProbe(Probe):
    def expect(self, message, count=1):
        self.wait(lambda: self.log().count(message) >= count, f"{message} ({count})")

    def dialog(self, parent, tag, generation=1):
        window = self.wait(lambda: self.find(f"KrKr2 Controls {tag}"), f"dialog {tag}")
        expected = "#32770" if self.backend == "native" else self.window_class(parent)
        if self.window_class(window) != expected or not self.user.IsWindowEnabled(parent):
            raise AssertionError(f"wrong host or parent disabled for {tag}")
        if self.backend != "native":
            self.wait(lambda: self.desktop.foreground() == window, f"dialog {tag} focus")
            time.sleep(0.4)  # Wait for the Windows opening animation.
            # SDL reconciles WM_MOUSEMOVE with the real cursor when entering
            # or leaving a window. Keep it inside this fixture's client area
            # without moving the system cursor or sending desktop input.
            import win32gui
            x, y = win32gui.GetCursorPos()
            w, h = self.size(window)
            if self.owned(window):
                self.user.SetWindowPos(window, 0, x - w // 2, y - h // 2, 0, 0,
                                       0x0015)  # NOSIZE | NOZORDER | NOACTIVATE
            self.wait(lambda: win32gui.WindowFromPoint((x, y)) == window, "fixture mouse focus")
            time.sleep(0.25)  # Drain the move and mouse-enter events.
        self.expect(f"{tag}_INIT={generation} msg=272 radio=1 list=2/1 combo=2/1 "
                    "slider=20 progress=42 enabled=0")
        return window

    def press(self, window, item, x, y):
        # TGUI maps the 210x180 template to the whole client area. USER32
        # delivers input in coordinates relative to the actual child HWND.
        target = self.control(window, item)
        if not target or not self.owned(target):
            raise AssertionError(f"missing control {item}")
        w, h = self.size(target)
        if target == window:
            self.click_at(target, round(w * x / 210), round(h * y / 180))
            # Separate posted clicks across SDL event pumps, including the
            # transition from pressing the checkbox to selecting a radio.
            time.sleep(0.1)
        elif item == 106:
            self.click_at(target, w // 3, 5)  # first list entry
        elif item == 108:
            self.click_at(target, w * 4 // 5, h // 2)
        else:
            self.click_at(target, min(10, w // 2), h // 2)

    def toggle(self, window, tag, generation=1):
        self.press(window, 101, 19, 22)
        self.expect(f"{tag}_CMD=273/101/0/101 checked=1 enabled=1", generation)

    def check_controls(self, window):
        self.toggle(window, "A")
        self.press(window, 103, 146, 22)
        self.expect("A_CMD=273/103/0/103 radio=0/1")
        for item, x, text in [(104, 35, "文件"), (105, 132, "日本語")]:
            self.press(window, item, x, 51)
            if self.backend != "native":
                # SDL enables text input as it dispatches the click. Posting
                # WM_CHAR in that same Windows message batch can drop it.
                time.sleep(0.15)
            self.type_text(self.control(window, item), text)
            self.expect(f"A_CMD=273/{item}/768/{item} text=[{text}]")
        self.press(window, 106, 20, 73)
        self.expect("A_CMD=273/106/1/106 list=0")
        if self.backend == "native":
            self.tap(self.control(window, 107), 0x26)  # Up
        else:
            self.press(window, 107, 120, 96)
            self.press(window, 107, 120, 110)  # first dropdown entry
        self.expect("A_CMD=273/107/1/107 combo=0")
        self.press(window, 108, 82, 129)
        # USER32 advances by a page, TGUI jumps to the pointer position.
        # Both must notify WM_HSCROLL with a readable updated TBM_GETPOS.
        self.wait(lambda: any(20 < int(n) <= 100 for n in re.findall(
            r"A_SLIDER=276/108 pos=(\d+)", self.log())), "horizontal trackbar")
        print("PASS checkbox, radio, single/multiline edits, list, combo, slider, progress", flush=True)

    def parent_window(self):
        self.user.IsWindow.argtypes = [wintypes.HWND]
        return self.wait(lambda: self.find("KrKr2 Controls Parent"), "parent window")

    def restore(self, parent, second):
        self.wait(lambda: self.user.IsWindow(second) and not self.user.IsWindowVisible(second),
                  "second window hidden")
        if self.desktop.foreground() != parent:
            self.user.SetForegroundWindow(parent)
        self.wait(lambda: self.desktop.foreground() == parent, "game input focus")
        self.tap(parent, 0x72)  # F3
        self.wait(lambda: self.user.IsWindowVisible(second), "second window visible")

    def destroyed(self, window):
        self.wait(lambda: not self.user.IsWindow(window), "window destroyed")

    def request_close(self, window):
        self.send(window, 0x10, 0, 0)  # WM_CLOSE

    def run(self):
        self.wait(lambda: "MODELESS_RETURN=0 valid=1" in self.log(), "startup", timeout=45)
        parent = self.parent_window()
        first = self.dialog(parent, "A")
        self.check_controls(first)
        self.press(first, 110, 55, 159)
        second = self.dialog(parent, "B")
        self.expect("A_CMD=273/110/0/110 opened=0 both=1")
        self.toggle(second, "B")
        self.press(second, 110, 55, 159)
        self.expect("B_CMD=273/110/0/110 hidden=1")
        self.restore(parent, second)
        self.expect("GAME_RESTORED=1 first=[文件]")
        print("PASS simultaneous windows, hide/show, independent state and game input", flush=True)

        self.request_close(second)
        self.expect("B_CMD=273/2/0/0 closed=1")
        self.destroyed(second)
        self.press(first, 110, 55, 159)
        reopened = self.dialog(parent, "B", 2)
        self.expect("A_CMD=273/110/0/110 opened=0 both=1", 2)
        self.toggle(reopened, "B", 2)
        self.press(reopened, 111, 154, 159)
        self.expect("B_CMD=273/111/0/111 finalized=1")
        self.destroyed(reopened)
        self.request_close(first)
        if self.process.wait(timeout=15) != 0:
            raise RuntimeError("nonzero engine exit")
        log = self.log()
        if ("GAME_UNEXPECTED=" in log or "win32dialog: callback" in log or
                "An exception occurred" in log or log.count("A_INIT=") != 1 or
                log.count("B_INIT=") != 2 or log.count("CONTROLS_DONE") != 1 or
                log.count("A_CMD=273/2/0/0 closed=1") != 1 or
                log.count("B_CMD=273/2/0/0 closed=1") != 1):
            raise AssertionError("unexpected callback, game input or lifetime")
        self.verify_windows(3)
        print("PASS close, reopen, finalize from callback and shared GPU shutdown")


class SdlControlsProbe(ControlsProbe):
    def __init__(self, process, folder, backend):
        self.process, self.folder, self.backend = process, folder, backend

    def submit(self, window, command):
        path = self.folder / "game" / "sdl-dialog-input.txt"
        temp = path.with_suffix(".tmp")
        temp.write_text(f'"KrKr2 Controls {window}" {command}\n', encoding="utf-8")
        temp.replace(path)
        self.wait(lambda: not path.exists(), f"{window} {command} (requires UI test driver)")

    def parent_window(self):
        self.submit("Parent", "visible")
        return "Parent"

    def dialog(self, parent, tag, generation=1):
        self.submit(tag, "visible")
        self.expect(f"{tag}_INIT={generation} msg=272 radio=1 list=2/1 combo=2/1 "
                    "slider=20 progress=42 enabled=0")
        return tag

    def press(self, window, item, x, y):
        self.submit(window, f"click {x / 210} {y / 180}")

    def type_text(self, edit, text):
        self.submit(edit, f'text "{text}"')

    def restore(self, parent, second):
        self.submit(second, "hidden")
        self.submit(parent, "restore")
        self.submit(second, "visible")

    def destroyed(self, window):
        self.submit(window, "absent")

    def request_close(self, window):
        self.submit(window, "close")


if __name__ == "__main__":
    ensure_utf8_console()
    run_probe(ControlsProbe, "dialog-controls", __doc__, sdl_probe=SdlControlsProbe)
