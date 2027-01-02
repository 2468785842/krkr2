"""Verify owner drawing, multiple selections and editable combos via stdio, SDL or Win32."""

import argparse
import base64
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading

from dialog_controls import ControlsProbe, SdlControlsProbe, ensure_utf8_console

ROOT = Path(__file__).resolve().parents[3]
FIXTURE = Path(__file__).resolve().parent / "fixtures/dialog-advanced"
LABELS = ["赤", "緑", "蓝", "白"]
EDITS = {103: "入力", 104: "中文"}


def verify_log(log, mode):
    markers = [
        "ADV_MEASURE=22", "ADV_INIT=101/2/2/[0,2]/2/0", "ADV_INIT=102/2/2/[0,1]/1/0",
        "ADV_DATA=701/22", "ADV_DRAW_DATA=701", "ADV_OPEN=0/1",
        "ADV_SEL=101/3/3/[0,1,2]/1/", "ADV_SEL=102/1/1/[0]/0/",
        "ADV_PICK=103/0", "ADV_PICK=104/0", "ADV_OK=赤/赤/raw label/raw button", "ADV_DONE",
    ]
    for cid, text in EDITS.items():
        markers.append(f"ADV_EDIT={cid}/[{text}]")
    # CBN_DROPDOWN, SELENDCANCEL, CLOSEUP, reopen, confirm,
    # then SELENDCANCEL when the editable combo loses focus to CBS_SIMPLE.
    trace = [line.split("ADV_")[-1] for line in log.splitlines()
             if "ADV_POPUP=103/" in line or "ADV_PICK=103/" in line]
    expected = ["POPUP=103/7", "POPUP=103/10", "POPUP=103/8",
                "POPUP=103/7", "POPUP=103/8", "PICK=103/0"]
    if mode == "sdl":
        expected.extend(["POPUP=103/7", "PICK=103/1", "PICK=103/0", "POPUP=103/8"])
    if trace != expected + ["POPUP=103/10"]:
        raise AssertionError(f"unexpected combo notification order {trace}")
    if mode == "stdio":
        markers.extend(["ADV_SEL=101/0/0/[]/1/0", "ADV_SEL=101/3/3/[0,1,2]/1/2",
                        f"ADV_RANGE=a😀b/{(3 << 16) | 1}", "ADV_POPUP=103/10"])
        if log.count("ADV_EDIT=") != 2 or log.count("ADV_SEL=") != 3:
            raise AssertionError("unexpected stdio edit or selection notification")
    elif mode == "native":
        markers.extend([f"ADV_RANGE=a😀b/{(3 << 16) | 1}", "ADV_POPUP=103/7", "ADV_POPUP=103/8"])
    for marker in markers:
        if marker not in log:
            raise AssertionError(f"missing script result {marker}")
    if ("ADV_UNEXPECTED_EDIT" in log or "win32dialog: callback" in log or
            "An exception occurred" in log or
            log.count("ADV_OK=") != 1 or log.count("ADV_DONE") != 1):
        raise AssertionError("unexpected script error or duplicate close")


def check_template(items):
    multi, extended = items[101], items[102]
    assert multi["multiple"] and not multi["extended"] and extended["extended"]
    assert multi["selected"] == [0, 2] and extended["selected"] == [0, 1]
    assert (multi["caret"], multi["anchor"]) == (2, 0)
    for cid in range(101, 105):
        assert items[cid]["list"] == LABELS
    for cid in EDITS:
        assert items[cid]["editable"] and items[cid]["limit"] == 4
    assert [i for i in sorted(items) if items[i]["ownerDraw"]] == [101, 104, 105, 106, 107, 108]
    rows = multi["draw"]
    assert [r["height"] for r in rows] == [20, 22, 24, 26]
    assert [r["state"] & 1 for r in rows] == [1, 0, 1, 0]
    assert rows[0]["background"] == 0x1D4ED8 and rows[1]["foreground"] == 0x102030
    for cid, index in [(101, 1), (104, 0), (108, 0)]:
        assert items[cid]["draw"][index]["text"] == f"绘制{cid}.{index}"
    assert [row["text"] for row in items[107]["draw"]] == ["甲", "乙"]
    assert items[104]["itemHeight"] == 24
    assert items[105]["text"] == "raw label" and items[105]["draw"][0]["text"] == "说明"
    assert items[106]["text"] == "raw button" and items[106]["draw"][0]["text"] == "完成"
    assert items[107]["list"] == ["首页", "次页"] and items[108]["rows"][0][0] == "原文"


def exercise_stdio(process):
    request = sequence = 0
    session = None

    def receive(kind):
        nonlocal session, sequence
        line = process.stdout.readline()
        if not line:
            raise RuntimeError(f"EOF while waiting for {kind}")
        event = json.loads(line)
        if session is None:
            session = event["session"]
        sequence += 1
        assert (event["v"], event["seq"], event["session"]) == (1, sequence, session)
        assert event["event"] == kind, (kind, event)
        return event

    def send(command, **fields):
        nonlocal request
        request += 1
        msg = dict(v=1, session=session, request=request, command=command, **fields)
        process.stdin.write((json.dumps(msg, ensure_ascii=False) + "\n").encode())
        process.stdin.flush()
        return request

    def change(command, cid, **fields):
        number = send(command, **key, id=cid, **fields)
        assert receive("ack")["request"] == number
        state = receive("update")
        assert all(state[k] == key[k] for k in key)
        return {i["id"]: i for i in state["items"]}

    def reject(command, cid, **fields):
        number = send(command, **key, id=cid, **fields)
        assert receive("error")["request"] == number

    hello = receive("hello")
    send("hello", capabilities=hello["capabilities"])
    receive("ready")
    state = receive("create")
    assert state["title"] == "KrKr2 Controls Advanced" and state["modeless"]
    key = {k: state[k] for k in ("dialog", "generation")}
    def check_drawing(items, left_pixel):
        resource = items[101]["draw"][0]["commands"][1]["resource"]
        assert isinstance(resource, int) and resource > 0
        for cid in (101, 104, 105, 106, 107, 108):
            x = 60 if cid == 105 else 3 if cid in (106, 107) else 116
            for row in items[cid]["draw"]:
                assert row["commands"] == [
                    dict(op="rect", x=x, y=1, width=22, height=17,
                         fill=0xFF9F00, color=0x00CF60, stroke=2),
                    dict(op="image", x=x + 3, y=4, width=16, height=9, resource=resource),
                    dict(op="line", x1=x + 1, y1=15, x2=x + 20, y2=15,
                         color=0xFF00CC, stroke=2),
                ]
        # All six controls share one stream, including when its content changes.
        pixels = bytearray()
        for size in (48 * 1024, 12 * 1024):
            chunk = receive("image")
            assert all(chunk[k] == key[k] for k in key)
            assert chunk["resource"] == resource and chunk["id"] == 101
            assert (chunk["width"], chunk["height"], chunk["offset"]) == (160, 96, len(pixels))
            block = base64.b64decode(chunk["data"], validate=True)
            assert len(block) == size
            pixels.extend(block)
        assert pixels == (left_pixel * 40 + bytes((0, 255, 255, 128)) * 40 +
                          bytes((0, 0, 255, 255)) * 80) * 96
        return resource

    initial = {i["id"]: i for i in state["items"]}
    check_template(initial)
    original = check_drawing(initial, bytes((255, 0, 0, 255)))
    reject("select", 101, selected=[1, 4], value=1)
    reject("select", 101, selected=[0, 0], value=0)
    reject("select", 102, selected=[1], value=1, anchor=4)
    reject("edit", 101, text="ignored")
    reject("edit", 103, text="空😀白青")  # Five UTF-16 units.
    reject("selectText", 101, start=0, end=0)
    reject("selectText", 109, start=2, end=1)
    reject("selectText", 109, start=0, end=5)
    field = change("selectText", 109, start=1, end=3)[109]
    assert field["text"] == "a😀b" and field["editSelection"] == [1, 3]
    reject("focus", 9999)
    reject("popup", 104, value=1)  # CBS_SIMPLE always displays its list.
    reject("select", 103, value=1, keepOpen=True)
    focused = change("focus", 101)[101]
    assert focused["draw"][2]["state"] & 16  # ODS_FOCUS on the caret row.
    empty = change("select", 101, selected=[], value=1, anchor=0)[101]
    assert empty["selected"] == [] and (empty["caret"], empty["anchor"]) == (1, 0)
    changed = change("select", 101, selected=[0, 1, 2], value=1, anchor=2)
    assert check_drawing(changed, bytes((0, 128, 255, 255))) != original
    multi = changed[101]
    assert multi["selected"] == [0, 1, 2] and multi["anchor"] == 2
    assert multi["draw"][1]["state"] & 1 and multi["draw"][1]["background"] == 0x1D4ED8
    extended = change("select", 102, selected=[0], value=0)[102]
    assert extended["selected"] == [0] and extended["anchor"] == 0
    for cid, text in EDITS.items():
        edited = change("edit", cid, text=text, caret=1)[cid]
        assert edited["text"] == text and edited["sel"] == -1
        assert edited["editSelection"] == [1, 1]
        field = change("selectText", cid, start=0, end=2)[cid]
        assert field["editSelection"] == [0, 2] and field["text"] == text
        if cid == 103:
            opened = change("popup", cid, value=1)[cid]
            assert opened["dropped"]
            closed = change("popup", cid, value=0)[cid]
            assert not closed["dropped"] and closed["text"] == text and closed["sel"] == -1
            reopened = change("popup", cid, value=1)[cid]
            assert reopened["dropped"]
        selected = change("select", cid, value=0)[cid]
        assert selected["text"] == LABELS[0] and selected["sel"] == 0
        if cid == 103:
            assert not selected["dropped"]
    tabs = change("select", 107, value=1)[107]
    view = change("select", 108, value=0)[108]
    assert tabs["draw"][1]["state"] & 1 and view["draw"][0]["state"] & 1
    number = send("click", **key, id=106)
    close = receive("close")
    assert close["result"] == 42 and all(close[k] == key[k] for k in key)
    assert receive("ack")["request"] == number
    receive("exiting")


class NativeAdvancedProbe(ControlsProbe):
    def combo_parts(self, combo):
        import ctypes
        from ctypes import wintypes

        class ComboInfo(ctypes.Structure):
            _fields_ = [("size", wintypes.DWORD), ("edit_rect", wintypes.RECT),
                        ("button_rect", wintypes.RECT), ("button_state", wintypes.DWORD),
                        ("combo", wintypes.HWND), ("edit", wintypes.HWND), ("list", wintypes.HWND)]

        info = ComboInfo()
        info.size = ctypes.sizeof(info)
        self.user.GetComboBoxInfo.argtypes = [wintypes.HWND, ctypes.POINTER(ComboInfo)]
        if not self.user.GetComboBoxInfo(combo, ctypes.byref(info)):
            raise ctypes.WinError(ctypes.get_last_error())
        if info.combo != combo or not self.owned(info.edit) or not self.owned(info.list):
            raise AssertionError("missing or foreign combo child")
        return info

    def run(self):
        self.wait(lambda: "ADV_OPEN=0/1" in self.log(), "advanced modeless dialog", timeout=45)
        parent = self.parent_window()
        panel = self.wait(lambda: self.find("KrKr2 Controls Advanced"), "native dialog")
        if self.window_class(panel) != "#32770" or not self.user.IsWindowEnabled(parent):
            raise AssertionError("expected native modeless dialog")
        self.expect("ADV_DRAW_DATA=701")
        children = {cid: self.control(panel, cid) for cid in range(101, 110)}
        if not all(hwnd and self.owned(hwnd) for hwnd in children.values()):
            raise AssertionError("missing or foreign native control")
        # The script requests row heights of 20 and 22 pixels. All input is
        # posted to this process's HWNDs in client coordinates.
        self.click_at(children[101], 10, 20 + 11)
        self.expect("ADV_SEL=101/3/3/[0,1,2]/1/")
        self.click_at(children[102], 10, 5)
        self.expect("ADV_SEL=102/1/1/[0]/0/")
        for cid, text in EDITS.items():
            native = self.combo_parts(children[cid])
            self.click_at(native.edit, 5, 5)
            self.type_text(native.edit, text)
            self.expect(f"ADV_EDIT={cid}/[{text}]")
            if cid == 103:
                button = native.button_rect
                x, y = (button.left + button.right) // 2, (button.top + button.bottom) // 2
                self.click_at(native.combo, x, y)
                self.expect("ADV_POPUP=103/7")
                self.tap(native.combo, 0x1B)  # Escape dismisses the dropdown only.
                self.expect("ADV_POPUP=103/10")
                self.expect("ADV_POPUP=103/8")
                self.click_at(native.combo, x, y)
                self.expect("ADV_POPUP=103/7", 2)
            self.wait(lambda: self.user.IsWindowVisible(native.list), f"{cid} list visible")
            self.click_at(native.list, 10, 5)
            self.expect(f"ADV_PICK={cid}/0")
        self.send(children[109], 0xB1, 1, 3)  # EM_SETSEL, select the UTF-16 surrogate pair
        width, height = self.size(children[106])
        self.click_at(children[106], width // 2, height // 2)


class AdvancedProbe(SdlControlsProbe):
    pixels = None

    def check_pixels(self, replaced=False):
        if not self.pixels:
            return
        from dialog_tgui import window_frame

        # Only inspect the unobscured client of this test process. Dialog
        # units scale with the SDL client, including on high DPI monitors.
        window = self.pixels.wait(lambda: self.pixels.find("KrKr2 Controls Advanced"),
                                  "advanced client")
        bounds = {101: (8, 6, 92, 52), 104: (110, 64, 92, 50), 105: (8, 121, 42, 16),
                  106: (110, 148, 92, 22), 107: (8, 142, 92, 29), 108: (110, 115, 92, 29)}
        colors = {"border": (0, 207, 96), "line": (255, 0, 204), "right": (0, 0, 255),
                  "blended": (127, 207, 128), "left": (0, 128, 255) if replaced else (255, 0, 0)}
        missing = []

        def capture():
            width, height = self.pixels.size(window)
            frame = window_frame(window, (width, height), self.pixels.owned)
            if frame is None:
                return False
            missing.clear()
            for cid, (x, y, w, h) in bounds.items():
                box = (round(width * x / 210), round(height * y / 180),
                       round(width * (x + w) / 210), round(height * (y + h) / 180))
                samples = frame.crop(box).getcolors(width * height)
                for name, rgb in colors.items():
                    if not any(all(abs(a - b) <= 16 for a, b in zip(color, rgb))
                               for count, color in samples if count >= 2):
                        missing.append((cid, name))
            frame.save(self.folder / ("updated.png" if replaced else "initial.png"))
            return not missing

        try:
            self.wait(capture, "rendered owner-draw pixels", timeout=8)
        except TimeoutError as error:
            raise AssertionError(f"missing colors {missing} or client obscured") from error

    def run(self):
        self.wait(lambda: "ADV_OPEN=0/1" in self.log(), "advanced modeless dialog", timeout=45)
        name = "Advanced"
        self.submit(name, "visible")
        self.expect("ADV_DRAW_DATA=701")
        self.check_pixels()
        # Coordinates are in the fixture's 210 by 180 dialog units.
        self.press(name, 101, 25, 22)
        self.expect("ADV_SEL=101/3/3/[0,1,2]/1/")
        self.check_pixels(replaced=True)
        self.press(name, 102, 125, 11)
        self.expect("ADV_SEL=102/1/1/[0]/0/")
        self.submit(name, "key Down shift")
        self.expect("ADV_SEL=102/2/2/[0,1]/1/0")
        self.submit(name, "key Down ctrl")
        self.expect("ADV_SEL=102/2/2/[0,1]/2/0")
        self.submit(name, "key Space ctrl")
        self.expect("ADV_SEL=102/3/3/[0,1,2]/2/")
        for cid, text in EDITS.items():
            x = 25 if cid == 103 else 125
            self.press(name, cid, x, 69)
            self.type_text(name, text)
            self.expect(f"ADV_EDIT={cid}/[{text}]")
            if cid == 103:
                self.press(name, cid, 95, 69)
                self.expect("ADV_POPUP=103/7")
                self.submit(name, "key Escape none")
                self.expect("ADV_POPUP=103/10")
                self.expect("ADV_POPUP=103/8")
                self.press(name, cid, 95, 69)
                self.expect("ADV_POPUP=103/7", 2)
            self.press(name, cid, x, 82)
            self.expect(f"ADV_PICK={cid}/0")
            if cid == 103:
                self.press(name, cid, 95, 69)
                self.expect("ADV_POPUP=103/7", 3)
                self.submit(name, "key Down none")
                self.expect("ADV_PICK=103/1")
                self.submit(name, "key Home none")
                self.expect("ADV_PICK=103/0", 2)
                self.submit(name, "key Return none")
                self.expect("ADV_POPUP=103/8", 3)
                if self.log().count("ADV_PICK=103/") != 3:
                    raise AssertionError("Enter repeated CBN_SELCHANGE")
        self.press(name, 106, 135, 158)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    modes = parser.add_mutually_exclusive_group()
    modes.add_argument("--sdl-driver", action="store_true", help="use a UI contract build")
    modes.add_argument("--native", action="store_true", help="drive this fixture's Win32 controls")
    parser.add_argument("--check-pixels", action="store_true",
                        help="inspect the visible SDL client on Windows")
    args = parser.parse_args()
    if args.check_pixels and (not args.sdl_driver or sys.platform != "win32"):
        parser.error("--check-pixels requires --sdl-driver on Windows")
    if args.native and sys.platform != "win32":
        parser.error("--native requires Windows")
    engine = args.engine.resolve(strict=True)
    output = ROOT / "out/dialog-advanced"
    output.mkdir(parents=True, exist_ok=True)
    mode = "sdl" if args.sdl_driver else "native" if args.native else "stdio"
    folder = Path(tempfile.mkdtemp(prefix=mode + "-", dir=output))
    print(folder, flush=True)
    game = folder / "game"
    shutil.copytree(FIXTURE, game, ignore=shutil.ignore_patterns("savedata"))
    (game / "system").mkdir()
    (game / "plugin").mkdir()
    command = [engine, "--dialog=stdio", game]
    if args.sdl_driver:
        (game / "interaction-fixture.json").write_text("{}", encoding="utf-8")
        command = [engine, game, "--", "-sdl-dialog-contract=yes"]
    elif args.native:
        command = [engine, "--dialog=native", game]
    log = folder / "engine.log"
    with log.open("wb") as stream, subprocess.Popen(
            command, stdin=subprocess.PIPE, stderr=stream,
            stdout=subprocess.PIPE if mode == "stdio" else stream) as process:
        watchdog = threading.Timer(90, process.kill)
        watchdog.start()
        try:
            if mode == "stdio":
                exercise_stdio(process)
            else:
                probe = (NativeAdvancedProbe(process, folder, "native") if args.native
                         else AdvancedProbe(process, folder, "auto"))
                if args.check_pixels:
                    probe.pixels = ControlsProbe(process, folder, "auto")
                probe.run()
            if process.wait(timeout=15):
                raise RuntimeError(f"engine exited with {process.returncode}")
            if mode != "stdio":
                probe.verify_windows(1)
        finally:
            watchdog.cancel()
            if process.poll() is None:
                process.kill()
    verify_log(log.read_text(encoding="utf-8", errors="replace"), mode)
    print(f"PASS {mode} owner drawing, multi-selection and editable combos")


if __name__ == "__main__":
    ensure_utf8_console()
    main()
