"""Exercise a real modal screenshot dialog through its Win32 window messages."""

import argparse
import ctypes
from ctypes import wintypes
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import time

HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(HERE.parent / "core"))
sys.path.insert(0, str(HERE.parent / "drivers/win32"))
from console_io import ensure_utf8_console
from win32_input import Desktop


def window_frame(hwnd, size, owned):
    # Vulkan presents to a swapchain that PrintWindow cannot read. Copy
    # only this foreground client's exact rectangle. Reject overlapping
    # windows before reading and recheck ownership before saving anything.
    import win32con
    import win32gui
    import win32ui
    from PIL import Image

    width, height = size
    origin = win32gui.ClientToScreen(hwnd, (0, 0))

    def unobscured():
        if not owned(hwnd) or win32gui.GetForegroundWindow() != hwnd:
            return False
        if win32gui.GetWindowLong(hwnd, win32con.GWL_EXSTYLE) & win32con.WS_EX_LAYERED:
            return False
        if win32gui.ClientToScreen(hwnd, (0, 0)) != origin:
            return False
        if win32gui.GetClientRect(hwnd) != (0, 0, width, height):
            return False
        x, y = origin
        for corner in [(x, y), (x + width - 1, y + height - 1)]:
            if win32gui.WindowFromPoint(corner) != hwnd:
                return False
        above = win32gui.GetWindow(hwnd, win32con.GW_HWNDPREV)
        while above:
            if win32gui.IsWindowVisible(above) and not win32gui.IsIconic(above):
                l, t, r, b = win32gui.GetWindowRect(above)
                if x < r and y < b and x + width > l and y + height > t:
                    return False
            above = win32gui.GetWindow(above, win32con.GW_HWNDPREV)
        return True

    if not unobscured():
        return None
    source = win32gui.GetDC(0)
    try:
        dc = win32ui.CreateDCFromHandle(source)
        target = dc.CreateCompatibleDC()
        bitmap = win32ui.CreateBitmap()
        bitmap.CreateCompatibleBitmap(dc, width, height)
        original = target.SelectObject(bitmap)
        try:
            target.BitBlt((0, 0), size, dc, origin, win32con.SRCCOPY)
            if unobscured():
                return Image.frombytes("RGB", size, bitmap.GetBitmapBits(True), "raw", "BGRX")
        finally:
            target.SelectObject(original)
            win32gui.DeleteObject(bitmap.GetHandle())
            target.DeleteDC()
    finally:
        win32gui.ReleaseDC(0, source)
    return None


class Probe:
    def __init__(self, process, folder, backend):
        self.process = process
        self.folder = folder
        self.backend = backend
        self.desktop = Desktop()
        self.user = user = self.desktop.user
        hwnd = wintypes.HWND
        user.GetWindowTextW.argtypes = [hwnd, wintypes.LPWSTR, ctypes.c_int]
        user.GetClassNameW.argtypes = [hwnd, wintypes.LPWSTR, ctypes.c_int]
        user.GetClientRect.argtypes = [hwnd, ctypes.POINTER(wintypes.RECT)]
        user.GetWindow.argtypes = [hwnd, wintypes.UINT]
        user.GetWindow.restype = hwnd
        user.GetDlgItem.argtypes = [hwnd, ctypes.c_int]
        user.GetDlgItem.restype = hwnd
        user.GetDpiForWindow.argtypes = [hwnd]
        user.IsWindowEnabled.argtypes = [hwnd]
        user.SetForegroundWindow.argtypes = [hwnd]
        user.MapVirtualKeyW.argtypes = [wintypes.UINT, wintypes.UINT]

    def log(self):
        return (self.folder / "engine.log").read_text(encoding="utf-8", errors="replace")

    def wait(self, test, what, timeout=15):
        deadline = time.monotonic() + timeout
        while time.monotonic() < deadline:
            if self.process.poll() is not None:
                raise RuntimeError(f"engine exited while waiting for {what}")
            result = test()
            if result:
                return result
            time.sleep(0.04)
        raise TimeoutError(what)

    def owned(self, handle):
        pid = wintypes.DWORD()
        self.user.GetWindowThreadProcessId(handle, ctypes.byref(pid))
        return pid.value == self.process.pid

    def find(self, title):
        matches = []

        @self.desktop.enum_callback
        def visit(hwnd, unused):
            if self.owned(hwnd) and self.user.IsWindowVisible(hwnd):
                buf = ctypes.create_unicode_buffer(256)
                self.user.GetWindowTextW(hwnd, buf, len(buf))
                if buf.value == title:
                    matches.append(hwnd)
            return True

        self.user.EnumWindows(visit, 0)
        if len(matches) > 1:
            raise RuntimeError(f"multiple visible {title} windows")
        return matches[0] if matches else None

    def send(self, hwnd, message, wp, lp):
        # Never route keys through the global desktop or the current foreground
        # window. The user can switch apps without receiving our test input.
        if not hwnd or not self.owned(hwnd):
            raise RuntimeError("no owned target for native input")
        if not self.user.PostMessageW(hwnd, message, wp, lp):
            raise ctypes.WinError(ctypes.get_last_error())

    def tap(self, hwnd, vk):
        scan = self.user.MapVirtualKeyW(vk, 0)
        param = 1 | (scan << 16)
        self.send(hwnd, 0x100, vk, param)  # WM_KEYDOWN
        # Enter and Escape may destroy the native dialog during key-down.
        # In that case there is no key-up target. Never redirect to the
        # next dialog, which might already own focus.
        if self.owned(hwnd):
            if not self.user.PostMessageW(hwnd, 0x101, vk, param | 0xC0000000):
                if self.owned(hwnd):
                    raise ctypes.WinError(ctypes.get_last_error())

    def size(self, hwnd):
        rect = wintypes.RECT()
        if not self.user.GetClientRect(hwnd, ctypes.byref(rect)):
            raise ctypes.WinError(ctypes.get_last_error())
        return rect.right, rect.bottom

    def window_class(self, hwnd):
        buf = ctypes.create_unicode_buffer(128)
        if not self.user.GetClassNameW(hwnd, buf, len(buf)):
            raise ctypes.WinError(ctypes.get_last_error())
        return buf.value

    def control(self, dialog, cid):
        return self.user.GetDlgItem(dialog, cid) if self.backend == "native" else dialog

    def click(self, dialog, cid):
        target = self.control(dialog, cid)
        width, height = self.size(target)
        if target == dialog:
            x, y = {1: (95, 90), 2: (155, 90), 101: (95, 63)}[cid]
            x, y = round(x * width / 190), round(y * height / 110)
        else:
            x, y = width // 2, height // 2
        self.click_at(target, x, y)

    def click_at(self, target, x, y):
        if not target or not self.owned(target):
            raise RuntimeError("no owned target for mouse input")
        pos = x | y << 16
        # Post move, down and up together. An extra Win32 round trip
        # between messages can split this synthetic click across SDL pumps.
        post = self.user.PostMessageW
        for msg, buttons in ((0x200, 0), (0x201, 1), (0x202, 0)):
            if not post(target, msg, buttons, pos):
                raise ctypes.WinError(ctypes.get_last_error())

    def preview(self, hwnd):
        if not self.owned(hwnd):
            raise RuntimeError("dialog closed before preview")
        if self.desktop.foreground() != hwnd:
            return None
        width, height = self.size(hwnd)
        if width <= 0 or height <= 0:
            return None
        if self.backend == "native":
            from PIL import ImageGrab
            image = ImageGrab.grab(window=hwnd)
        else:
            image = window_frame(hwnd, (width, height), self.owned)
            if image is None:
                return None
            # The opaque client has a solid margin around all four edges.
            # Discard any DWM fade-in frames, including partly blended ones.
            color = image.getpixel((0, 0))
            for edge in [(0, 0, width, 3), (0, height - 3, width, height),
                         (0, 0, 3, height), (width - 3, 0, width, height)]:
                colors = image.crop(edge).getcolors(1)
                if not colors or colors[0][1] != color:
                    return None
        if image.size != (width, height):
            frame = self.desktop.rectangle(hwnd)
            origin = wintypes.POINT()
            self.user.ClientToScreen(hwnd, ctypes.byref(origin))
            left, top = origin.x - frame.left, origin.y - frame.top
            image = image.crop((left, top, left + width, top + height))
        left = image.getpixel((round(width * 72 / 190), round(height * 28 / 110)))
        right = image.getpixel((round(width * 117 / 190), round(height * 28 / 110)))
        if left[0] >= 240 and right[2] >= 240 and max(*left[1:], *right[:2]) <= 15:
            return image
        return None

    def type_text(self, edit, text):
        for character in text:
            self.send(edit, 0x102, ord(character), 1)  # WM_CHAR

    def check_dialog(self, parent, mode, action):
        from PIL import Image

        count = self.log().count("DIALOG_RESULT=")
        saves = self.log().count("DIALOG_SAVED=")
        self.tap(parent, 0x71)  # F2
        hwnd = self.wait(lambda: self.find("KrKr2 Save Preview"), "modal dialog")
        cls = self.window_class(hwnd)
        print(mode, action, cls, self.size(hwnd), "dpi", self.user.GetDpiForWindow(hwnd),
              "owner", self.user.GetWindow(hwnd, 4) == parent, flush=True)
        if cls != ("#32770" if self.backend == "native" else self.window_class(parent)):
            raise AssertionError(f"unexpected dialog class {cls}")
        if self.user.GetWindow(hwnd, 4) != parent:  # GW_OWNER
            raise AssertionError("incorrect modal owner")
        self.wait(lambda: not self.user.IsWindowEnabled(parent), "disabled parent")
        self.wait(lambda: self.desktop.foreground() == hwnd, "modal foreground")
        time.sleep(0.5)  # Let the OS finish the opening animation.
        image = self.wait(lambda: self.preview(hwnd), "unobscured red/blue preview")
        image.save(self.folder / f"{mode}-{action}.png")
        edit = self.control(hwnd, 101)
        self.click(hwnd, 101)
        self.tap(edit, 0x23)  # End
        before = self.log().count("DIALOG_EDIT=[]")
        for _ in "截图.png":
            self.tap(edit, 8)
        self.wait(lambda: self.log().count("DIALOG_EDIT=[]") > before, "clear edit")
        if self.backend != "native":
            self.click(hwnd, 1)  # must be disabled until we type a new name
            self.click(hwnd, 101)
        elif self.user.IsWindowEnabled(self.control(hwnd, 1)):
            raise AssertionError("Save enabled with an empty file name")
        name = f"截图-日本語-{mode}-{action}.png"
        if action == "enter":
            # Insert consecutive characters before the extension. EN_CHANGE
            # must leave the caret where the previous character was typed.
            self.type_text(edit, "截图.png")
            for _ in ".png":
                self.tap(edit, 0x25)  # Left
            self.type_text(edit, f"-日本語-{mode}-{action}")
        else:
            self.type_text(edit, name)
        self.wait(lambda: f"DIALOG_EDIT=[{name}]" in self.log(), "Unicode edit notification")
        if mode == "window" and action == "enter":
            # The script receives EN_CHANGE before the new text is presented.
            time.sleep(0.3)
            edited = self.wait(lambda: self.preview(hwnd), "unobscured Unicode edit")
            edited.save(self.folder / "window-enter-edited.png")
        if action in ("enter", "escape"):
            self.tap(edit, 13 if action == "enter" else 27)
        elif action == "close":
            self.send(hwnd, 0x10, 0, 0)  # WM_CLOSE
        else:
            self.click(hwnd, 1 if action == "save" else 2)
        self.wait(lambda: self.log().count("DIALOG_RESULT=") > count, "modal result")
        self.wait(lambda: not self.find("KrKr2 Save Preview") and
                  self.user.IsWindowEnabled(parent) and self.desktop.foreground() == parent,
                  "parent focus restored")
        result = self.log().rsplit("DIALOG_RESULT=", 1)[1].splitlines()[0]
        should_save = action in ("save", "enter")
        expected = 57 if should_save else 2
        if result != f"{expected} saved={saves + int(should_save)}":
            raise AssertionError(result)
        saved = self.folder / "game" / name
        if should_save:
            with Image.open(saved) as png:
                if png.format != "PNG" or png.size != (180, 80):
                    raise AssertionError("unexpected saved image")
                rgb = png.convert("RGB")
                for x, color in [(0, (255, 0, 0)), (90, (0, 0, 255))]:
                    if rgb.crop((x, 0, x + 90, 80)).getcolors() != [(7200, color)]:
                        raise AssertionError("wrong saved pixels")
        elif saved.exists():
            raise AssertionError("cancel wrote an image")
        print(f"PASS {mode} {action} {result}", flush=True)

    def run(self):
        import win32api

        self.wait(lambda: "DIALOG_PARENT_READY" in self.log(), "startup", timeout=45)
        parent = self.wait(lambda: self.find("KrKr2 Dialog Parent"), "parent window")
        if self.desktop.foreground() != parent:
            self.user.SetForegroundWindow(parent)
        self.wait(lambda: self.desktop.foreground() == parent, "initial parent focus")
        original = self.size(parent)
        for mode in ("window", "fullscreen"):
            if mode == "fullscreen":
                self.tap(parent, 0x72)  # F3
                rect = win32api.GetMonitorInfo(win32api.MonitorFromWindow(parent))["Monitor"]
                fullscreen = (rect[2] - rect[0], rect[3] - rect[1])
                self.wait(lambda: self.size(parent) == fullscreen, "enter fullscreen")
            for action in ("save", "enter", "cancel", "escape", "close"):
                self.check_dialog(parent, mode, action)
        self.tap(parent, 0x72)
        self.wait(lambda: self.size(parent) == original, "leave fullscreen")
        self.tap(parent, 0x73)  # F4
        if self.process.wait(timeout=15) != 0:
            raise RuntimeError("nonzero engine exit")
        log = self.log()
        if "UNEXPECTED_GAME_" in log or "DIALOG_INVALID_NAME" in log:
            raise AssertionError("modal input leaked or disabled button accepted")
        if log.count("DIALOG_SAVED=") != 4 or log.count("DIALOG_RESULT=") != 10:
            raise AssertionError("incorrect save or close count")
        self.verify_windows(10)

    def verify_windows(self, count):
        log = self.log()
        if self.backend != "native" and log.count("[dialog] TGUI SDL_GPU driver=") != count:
            raise AssertionError("missing TGUI SDL_GPU windows")
        if (log.count("shared SDL_GPUDevice created:") != 1 or
                "shared SDL_GPUDevice destroyed (created=1)" not in log):
            raise AssertionError("unexpected shared GPU device lifetime")


def run_probe(probe, fixture, description, sdl_probe=None):
    parser = argparse.ArgumentParser(description=description)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--dialog", choices=["auto", "tgui", "native"])
    parser.add_argument("--output-dir", type=Path, default=Path("out") / fixture)
    if sdl_probe:
        parser.add_argument("--sdl-driver", action="store_true",
                            help="Use a KRKR2_ENABLE_UI_TEST_DRIVER build, without native input")
    args = parser.parse_args()
    use_sdl = sdl_probe and args.sdl_driver
    if use_sdl and args.dialog == "native":
        parser.error("--sdl-driver requires TGUI")
    if not use_sdl and sys.platform != "win32":
        parser.error("requires an interactive Windows desktop")
    args.output_dir.mkdir(exist_ok=True, parents=True)
    backend = args.dialog or "auto"
    folder = Path(tempfile.mkdtemp(prefix=backend + "-", dir=args.output_dir.resolve()))
    print(folder, flush=True)
    game = folder / "game"
    (game / "system").mkdir(parents=True)
    (game / "plugin").mkdir()
    shutil.copyfile(HERE / "fixtures" / fixture / "startup.tjs", game / "startup.tjs")
    command = [str(args.engine.resolve(strict=True))]
    if args.dialog:
        command.append(f"--dialog={args.dialog}")
    command.append(str(game))
    if use_sdl:
        probe = sdl_probe
        (game / "interaction-fixture.json").write_text("{}", encoding="utf-8")
        command.extend(["--", "-sdl-dialog-contract=yes"])
    with (folder / "engine.log").open("wb") as stream, subprocess.Popen(
            command, stdout=stream, stderr=subprocess.STDOUT) as process:
        try:
            probe(process, folder, backend).run()
        finally:
            if process.poll() is None:
                process.kill()


if __name__ == "__main__":
    ensure_utf8_console()
    run_probe(Probe, "dialog-tgui", __doc__)
