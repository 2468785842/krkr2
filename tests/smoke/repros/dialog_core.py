"""Verify the Core prompt contract through the engine, without external games."""

import argparse
import base64
import json
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import threading
import time

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests/smoke/core"))
from console_io import ensure_utf8_console

FIXTURE = Path(__file__).resolve().parent / "fixtures/dialog-core"


def check(log, expected):
    results = [line.split("CORE_DIALOG=", 1)[1] for line in log.splitlines()
               if "CORE_DIALOG=" in line]
    if results != [expected]:
        raise AssertionError((expected, results, log[-2000:]))


def memory(engine, game):
    for opts, expected in [
        ([], f"0|原始値|不应提交|7|11|{0x123456}|{0x112233}"),
        (["--dialog=headless", "--dialog-result=2"], "2|<void>|<void>|2|2|<void>|<void>"),
    ]:
        p = subprocess.run([engine, "--headless", "--frames=4", *opts, game],
                           capture_output=True, timeout=30, check=True)
        check((p.stdout + p.stderr).decode("utf-8", "replace"), expected)
    print("PASS Core default and simulated cancellation in headless mode")


def pipes(engine, game, folder):
    with (folder / "stdio.log").open("wb") as stream, subprocess.Popen(
            [engine, "--dialog=stdio", game], stdin=subprocess.PIPE,
            stdout=subprocess.PIPE, stderr=stream) as p:
        watchdog = threading.Timer(30, p.kill)
        watchdog.start()
        request = 0
        identities = set()

        def receive(kind):
            line = p.stdout.readline()
            if not line:
                raise RuntimeError(f"EOF while waiting for {kind}")
            event = json.loads(line)
            assert event["event"] == kind, (kind, event)
            return event

        def send(command, **fields):
            nonlocal request
            request += 1
            packet = dict(v=1, session=hello["session"], command=command,
                          request=request, **fields)
            p.stdin.write((json.dumps(packet, ensure_ascii=False) + "\n").encode())
            p.stdin.flush()

        def swatch(rgb):
            image = receive("image")
            assert image["offset"] == 0
            rgba = rgb.to_bytes(3, "big") + b"\xff"
            assert base64.b64decode(image["data"]) == rgba * image["width"] * image["height"]

        try:
            hello = receive("hello")
            send("hello", capabilities=hello["capabilities"])
            receive("ready")
            for title, action, result in [
                ("Core message", "click", 3), ("Core input", "click", 1),
                ("Core cancel", "cancel", 2), ("Plugin message", "click", 2),
                ("Plugin cancel", "cancel", 2),
            ]:
                dialog = receive("create")
                assert dialog["title"] == title and not dialog["modeless"]
                key = {k: dialog[k] for k in ("dialog", "generation")}
                identities.add(tuple(key.values()))
                buttons = [i for i in dialog["items"] if i["type"] == "button"]
                if title == "Core message":
                    assert [(b["id"], b["text"]) for b in buttons] == [
                        (1, "第一"), (3, "第二"), (2, "第三")]
                    assert dialog["items"][0]["text"] == "选择一项"
                elif title == "Plugin message":
                    assert [b["text"] for b in buttons] == ["Yes", "No"]
                    assert dialog["focus"] == 2 and buttons[1]["style"] & 1
                elif title == "Plugin cancel":
                    assert [b["text"] for b in buttons] == ["Cancel", "Try Again", "Continue"]
                    assert buttons[0]["id"] == 2
                    assert dialog["focus"] == buttons[2]["id"] and buttons[2]["style"] & 1
                else:
                    edit = next(i for i in dialog["items"] if i["type"] == "edit")
                    assert dialog["focus"] == edit["id"]
                    assert edit["text"] == ("原始値" if result == 1 else "不应提交")
                    send("edit", **key, id=edit["id"], text="输入-日本語")
                    assert receive("ack")["request"] == request
                    update = receive("update")
                    assert next(i for i in update["items"]
                                if i["id"] == edit["id"])["text"] == "输入-日本語"
                send(action, **key, id=result)
                close = receive("close")
                assert close["result"] == result and close["dialog"] == key["dialog"]
                assert receive("ack")["request"] == request
            for commit, rgb in [(True, 0x123456), (False, 0x112233)]:
                dialog = receive("create")
                assert dialog["title"] == "RGB"
                key = {k: dialog[k] for k in ("dialog", "generation")}
                identities.add(tuple(key.values()))
                swatch(rgb)
                if commit:
                    send("edit", **key, id=101, text="256")
                    receive("ack")
                    state = receive("update")
                    assert not next(i for i in state["items"] if i["id"] == 1)["enabled"]
                    send("click", **key, id=1)
                    receive("error")
                    send("edit", **key, id=101, text="255")
                    receive("ack")
                    state = receive("update")
                    assert next(i for i in state["items"] if i["id"] == 201)["pos"] == 255
                    swatch(0xff3456)
                    send("scroll", **key, id=202, value=128)
                    receive("ack")
                    state = receive("update")
                    assert next(i for i in state["items"] if i["id"] == 102)["text"] == "128"
                    swatch(0xff8056)
                    send("click", **key, id=1)
                else:
                    send("cancel", **key)
                assert receive("close")["result"] == (1 if commit else 2)
                assert receive("ack")["request"] == request
            assert len(identities) == 7
            receive("exiting")
            assert p.wait(timeout=10) == 0
        finally:
            watchdog.cancel()
            if p.poll() is None:
                p.kill()
    check((folder / "stdio.log").read_text(encoding="utf-8", errors="replace"),
          f"1|输入-日本語|<void>|7|2|{0xff8056}|<void>")
    print("PASS Core and plugin prompts on the same stdio session")


def windows(engine, game, folder, backend):
    from dialog_tgui import Probe

    native = backend == "native"
    command = [engine, "--dialog=native", game] if native else [engine, game]
    with (folder / "engine.log").open("wb") as stream, subprocess.Popen(
            command, stdout=stream, stderr=subprocess.STDOUT) as p:
        try:
            probe = Probe(p, folder, backend)
            parent = probe.wait(lambda: probe.find("Core dialog parent"), "parent")
            expected_class = "#32770" if native else probe.window_class(parent)
            prompts = [("Core message", 13), ("Core input", 13),
                       ("Core cancel", 27), ("Plugin message", 13),
                       ("Plugin cancel", 27), ("RGB", 13), ("RGB", 27)]
            for index, (title, key) in enumerate(prompts, 1):
                # SDL creates and shows the HWND before TGUI has established
                # widget focus. Wait for the correct dialog, including repeat
                # titles, before posting keyboard messages.
                if not native:
                    probe.wait(lambda: probe.log().count("[dialog] TGUI SDL_GPU driver=") >= index,
                               f"{title} initialization")
                dialog = probe.wait(lambda: probe.find(title), title)
                assert probe.window_class(dialog) == expected_class
                assert probe.user.GetWindow(dialog, 4) == parent
                if probe.desktop.foreground() != dialog:
                    probe.user.SetForegroundWindow(dialog)
                probe.wait(lambda: probe.desktop.foreground() == dialog, f"{title} focus")
                time.sleep(0.4)  # Let Windows finish the opening animation.
                target = dialog
                if title == "Core input":
                    target = probe.control(dialog, 0x7fff)
                    probe.type_text(target, "输入-日本語")
                elif title == "RGB" and key == 13:
                    target = probe.control(dialog, 101)
                    probe.type_text(target, "255")
                probe.tap(target, key)
                if native and title == "RGB" and key == 13:
                    probe.wait(lambda: probe.find("RGB") != dialog, "color confirmation")
            assert p.wait(timeout=12) == 0
        finally:
            if p.poll() is None:
                p.kill()
    check(probe.log(), f"0|输入-日本語|<void>|7|2|{0xff3456}|<void>")
    print(f"PASS Core {backend}, Unicode replacement, default buttons and Escape")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    group = parser.add_mutually_exclusive_group()
    group.add_argument("--headless-only", action="store_true")
    group.add_argument("--windows", action="store_true", help="drive TGUI and native dialogs")
    args = parser.parse_args()
    if args.windows and sys.platform != "win32":
        parser.error("--windows requires an interactive Windows desktop")
    engine = args.engine.resolve(strict=True)
    (ROOT / "out").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="dialog-core-", dir=ROOT / "out") as tmp:
        folder = Path(tmp)
        game = folder / "game"
        shutil.copytree(FIXTURE, game)
        (game / "system").mkdir(exist_ok=True)
        (game / "plugin").mkdir(exist_ok=True)
        memory(engine, game)
        if not args.headless_only:
            pipes(engine, game, folder)
        if args.windows:
            windows(engine, game, folder, "auto")
            windows(engine, game, folder, "native")


if __name__ == "__main__":
    ensure_utf8_console()
    main()
