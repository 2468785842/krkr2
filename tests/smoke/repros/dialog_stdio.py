"""Exercise the actual WIN32Dialog pipe protocol with a synthetic game."""

import argparse
import base64
import json
import shutil
import subprocess
import tempfile
import threading
import time
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[3]
sys.path.insert(0, str(ROOT / "tests/smoke/core"))
from console_io import ensure_utf8_console

FIXTURE = ROOT / "tests/unit/data/dialog_host"


def exercise_controls(send, receive):
    """Run the same TJS controls as the interactive Windows probe over pipes."""
    def key(panel):
        return {k: panel[k] for k in ("dialog", "generation")}

    def items(panel):
        return {i["id"]: i for i in panel["items"]}

    def change(panel, command, **fields):
        number = send(command, **key(panel), **fields)
        assert receive("ack")["request"] == number
        state = receive("update")
        assert key(state) == key(panel)
        return items(state)

    def reject(panel, command, **fields):
        number = send(command, **key(panel), **fields)
        assert receive("error")["request"] == number

    def close(panel, command="cancel", **fields):
        number = send(command, **key(panel), **fields)
        result = receive("close")
        assert key(result) == key(panel) and result["result"] == 2
        assert receive("ack")["request"] == number

    first = receive("create")
    assert first["modeless"] and first["visible"] and first["focus"] == 104
    initial = items(first)
    assert [initial[n]["type"] for n in range(100, 112)] == [
        "group", "check", "radio", "radio", "edit", "edit", "list",
        "combo", "slider", "progress", "button", "button",
    ]
    assert initial[109]["pos"] == 42 and not initial[110]["enabled"]
    assert initial[106]["list"] == ["第一行", "第二行"]
    assert initial[107]["list"] == ["白", "黑"]
    assert initial[106]["sel"] == initial[107]["sel"] == 1
    reject(first, "click", id=110)
    reject(first, "select", id=106, value=2)
    reject(first, "scroll", id=108, value=101)
    reject(first, "edit", id=109, text="ignored")
    state = change(first, "check", id=101, value=1)
    assert state[101]["check"] == 1 and state[110]["enabled"]
    state = change(first, "check", id=103, value=1)
    assert state[102]["check"] == 0 and state[103]["check"] == 1
    for item, text in [(104, "文件"), (105, "日本語")]:
        assert change(first, "edit", id=item, text=text)[item]["text"] == text
    for item in (106, 107):
        assert change(first, "select", id=item, value=0)[item]["sel"] == 0
    assert change(first, "scroll", id=108, value=75)[108]["pos"] == 75

    def open_second():
        number = send("click", **key(first), id=110)
        # The button callback opens B before the command to A is acknowledged.
        second = receive("create")
        assert second["modeless"] and second["dialog"] != first["dialog"]
        assert items(second)[104]["text"] == ""
        assert receive("ack")["request"] == number
        parent = receive("update")
        assert key(parent) == key(first) and items(parent)[104]["text"] == "文件"
        return second

    second = open_second()
    close(second)
    reopened = open_second()
    assert reopened["dialog"] == second["dialog"]
    assert reopened["generation"] > second["generation"]
    reject(second, "click", id=111)
    close(reopened, "click", id=111)  # finalize from inside onCommand
    close(first)
    receive("exiting")


def exercise_pages(send, receive):
    # Page 1 selects page 2 during initialization, then vetoes the same
    # change on the next open. A third sheet cancels before publication.
    for selected, label, result in ((1, "Second", 1), (0, "First", 1), (0, "Second", 57)):
        state = receive("create")
        assert not state["modeless"]
        tabs = next(item for item in state["items"] if item["type"] == "tab")
        assert tabs["sel"] == selected
        assert tabs["list"] == (["Child"] if result == 57 else ["First", "Second"])
        visible = [item["text"] for item in state["items"]
                   if item["type"] == "edit" and item["visible"]]
        assert visible == [label], visible
        req = send("click", dialog=state["dialog"], generation=state["generation"], id=1)
        assert receive("close")["result"] == result
        assert receive("ack")["request"] == req
    receive("exiting")


def exercise(engine, game, case):
    source = FIXTURE / ("modeless.tjs" if case == "modeless" else "startup.tjs")
    if case == "controls":
        source = Path(__file__).parent / "fixtures/dialog-controls/startup.tjs"
    elif case == "pages":
        source = FIXTURE.parent / "dialog_property_sheet/startup.tjs"
    shutil.copyfile(source, game / "startup.tjs")
    options = [] if case in ("modeless", "controls") else ["--frames=10"]
    if case == "launcher":
        options = ["--launcher-events=dialog"]
    log_path = game.parent / f"{case}.log"
    with log_path.open("w+b") as logs, subprocess.Popen(
        [str(engine), "--dialog=stdio", *options, "--game", str(game)],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=logs,
    ) as process:
        timer = threading.Timer(25, process.kill)
        timer.start()
        request = seq = 0
        session = None
        launcher = []

        def packet():
            nonlocal session, seq
            raw = process.stdout.readline()
            assert raw, f"EOF after sequence {seq}"
            message = json.loads(raw)
            seq += 1
            if session is None:
                session = message["session"]
            assert (message["v"], message["seq"], message["session"]) == (1, seq, session)
            return message

        def receive(*kinds):
            message = packet()
            while message["event"] == "launcher":
                assert case == "launcher"
                event = message["data"]
                assert "seq" not in event and event["event"] != "exiting"
                launcher.append(event["event"])
                message = packet()
            assert message["event"] in kinds, (kinds, message)
            return message

        def send(command, **fields):
            nonlocal request
            request += 1
            data = dict(command=command, v=1, session=session, request=request)
            data.update(fields)
            line = json.dumps(data, ensure_ascii=False).encode("utf-8") + b"\n"
            # Deliver a split frame, including a split multi-byte UTF-8 character.
            cut = next((i + 1 for i, b in enumerate(line) if b >= 128), 7)
            process.stdin.write(line[:cut])
            process.stdin.flush()
            time.sleep(0.01)
            process.stdin.write(line[cut:])
            process.stdin.flush()
            return request

        try:
            hello = receive("hello")
            if case == "slow-hello":
                time.sleep(5.5)
            if case == "timeout":
                assert process.wait(timeout=22) == 2
            elif case == "oversized":
                process.stdin.write(b" " * 65537 + b"\n")
                process.stdin.flush()
                assert process.wait(timeout=8) == 2
            elif case == "version":
                send("hello", v=2, capabilities=hello["capabilities"])
                assert process.wait(timeout=8) == 2
            elif case in ("controls", "pages"):
                send("hello", capabilities=hello["capabilities"])
                assert receive("ready")["request"] == request
                if case == "pages":
                    exercise_pages(send, receive)
                else:
                    exercise_controls(send, receive)
                assert process.wait(timeout=8) == 0
            elif case == "modeless":
                send("hello", capabilities=hello["capabilities"])
                receive("ready")
                old = receive("create")
                assert old["modeless"] and receive("close")["result"] == 0
                a, b = receive("create"), receive("create")
                assert a["dialog"] == old["dialog"] != b["dialog"]
                assert a["generation"] > old["generation"]
                send("click", dialog=old["dialog"], generation=old["generation"], id=1)
                assert receive("error")["request"] == request
                for panel, command, expected in ((b, "cancel", 2), (a, "click", 57)):
                    send(command, dialog=panel["dialog"], generation=panel["generation"], id=1)
                    close = receive("close")
                    assert close["dialog"] == panel["dialog"] and close["result"] == expected
                    assert receive("ack")["request"] == request
                receive("exiting")
                assert process.wait(timeout=8) == 0
            else:
                send("hello", capabilities=hello["capabilities"])
                assert receive("ready")["request"] == request
                dialog = receive("create")
                key = {name: dialog[name] for name in ("dialog", "generation")}
                assert not dialog["modeless"]
                assert next(i for i in dialog["items"] if i["id"] == 101)["text"] == "截图.png"
                if case == "slow-disconnect":
                    time.sleep(2.5)
                if case in ("disconnect", "slow-disconnect"):
                    process.stdin.close()
                    process.stdout.read()
                elif case in ("close-backlog", "half-close"):
                    # The first chunk has started. Its remaining bytes must
                    # precede close, ack and exiting even after the modal returns.
                    assert process.stdout.peek(1)
                    send("click", **key, id=1)
                    if case == "half-close":
                        process.stdin.close()
                    else:
                        time.sleep(5.5)
                        # The engine handled the click while stdout was full.
                        assert b"DIALOG_RESULT=57 saved=1" in log_path.read_bytes()
                    image = receive("image")
                    assert image["offset"] == 0
                    assert len(base64.b64decode(image["data"], validate=True)) == 48 * 1024
                    event = receive("image", "close")
                    if event["event"] == "image":
                        assert event["offset"] == 48 * 1024
                        event = receive("close")
                    assert event["result"] == 57
                    assert receive("ack")["request"] == request
                    receive("exiting")
                    assert not process.stdout.read()
                else:
                    if case == "slow-reader":
                        time.sleep(5.5)
                    pixels = bytearray()
                    while len(pixels) < 180 * 80 * 4:
                        image = receive("image")
                        assert (image["id"], image["width"], image["height"]) == (100, 180, 80)
                        assert image["offset"] == len(pixels)
                        pixels.extend(base64.b64decode(image["data"], validate=True))
                    assert pixels == (b"\xff\0\0\xff" * 90 + b"\0\0\xff\xff" * 90) * 80

                    if case == "launcher":
                        assert launcher[0] == "started" and "storage_ready" in launcher
                        assert "script_started" in launcher
                        send("menu_click", menu=dict(session=1, window=1, version=1, id=1))
                        assert receive("error")["request"] == request
                        send("ping")
                        assert receive("ack")["request"] == request

                    send("click", dialog=key["dialog"], generation=key["generation"] + 1, id=1)
                    assert receive("error")["request"] == request
                    send("edit", **key, id=101, text="")
                    assert receive("ack")["request"] == request
                    state = receive("update")
                    assert not next(i for i in state["items"] if i["id"] == 1)["enabled"]
                    send("click", **key, id=1)
                    assert receive("error")["request"] == request
                    send("edit", **key, id=101, text="保存・截图.png")
                    assert receive("ack")["request"] == request
                    assert next(i for i in receive("update")["items"] if i["id"] == 1)["enabled"]
                    send("click", **key, id=1)
                    assert receive("close")["result"] == 57
                    assert receive("ack")["request"] == request
                    receive("exiting")
                    assert not process.stdout.read()
                assert process.wait(timeout=8) == 0
            logs.seek(0)
            output = logs.read().decode("utf-8", "replace")
            if case == "controls":
                for message in (
                    "A_CMD=273/101/0/101 checked=1 enabled=1",
                    "A_CMD=273/103/0/103 radio=0/1",
                    "A_CMD=273/104/768/104 text=[文件]",
                    "A_CMD=273/105/768/105 text=[日本語]",
                    "A_CMD=273/106/1/106 list=0",
                    "A_CMD=273/107/1/107 combo=0",
                    "A_SLIDER=276/108 pos=75",
                    "B_CMD=273/111/0/111 finalized=1",
                    "CONTROLS_DONE",
                ):
                    assert output.count(message) == 1, message
                assert "win32dialog: callback" not in output
            elif case == "pages":
                assert output.count("DIALOG_PROPERTY_SHEET_PASS") == 1
            elif case == "modeless":
                assert output.count("PANEL A=1") == output.count("PANEL B=2") == 1
                assert "PANELS_DONE" in output
            elif case in ("save", "slow-hello", "slow-reader", "launcher"):
                assert output.count("DIALOG_RESULT=57 saved=1 text=保存・截图.png") == 1
            elif case in ("close-backlog", "half-close"):
                assert output.count("DIALOG_RESULT=57 saved=1 text=截图.png") == 1
            elif case in ("disconnect", "slow-disconnect"):
                assert output.count("DIALOG_RESULT=2 saved=0") == 1
            else:
                assert "handshake failed" in output and "DIALOG_RESULT=" not in output
            print(f"PASS {case}")
        except Exception:
            logs.seek(0)
            print(logs.read().decode("utf-8", "replace")[-2000:])
            raise
        finally:
            timer.cancel()
            if process.poll() is None:
                process.kill()


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--handshake-only", action="store_true")
    args = parser.parse_args()
    cases = ["version", "oversized", "timeout"]
    if not args.handshake_only:
        cases += ["save", "launcher", "modeless", "controls", "pages", "disconnect",
                  "slow-disconnect", "slow-hello", "slow-reader", "close-backlog",
                  "half-close"]
    (ROOT / "out").mkdir(exist_ok=True)
    with tempfile.TemporaryDirectory(prefix="dialog-stdio-", dir=ROOT / "out") as tmp:
        game = Path(tmp) / "game"
        shutil.copytree(FIXTURE, game)
        for case in cases:
            exercise(args.engine.resolve(strict=True), game, case)


if __name__ == "__main__":
    ensure_utf8_console()
    main()
