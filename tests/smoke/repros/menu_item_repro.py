"""Exercise Window.menu in TJS and through the desktop launcher's stdio channel."""
import argparse
import hashlib
import json
from pathlib import Path
import queue
import shutil
import subprocess
import sys
import tempfile
import threading
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "core"))
from krkr2_headless import HeadlessClient

SCRIPT = Path(__file__).resolve().parent / "fixtures" / "menu-item" / "startup.tjs"


def check(actual, expected, label):
    if actual != expected:
        raise AssertionError(f"{label}: {actual!r} != {expected!r}")


def test_script(engine, game):
    with HeadlessClient(engine, game, stderr_path=game / "script.log") as client:
        run = client.evaluate

        def expect(expression, expected=1):
            check(run(expression), expected, expression)

        expect("win.menu === win.menu && win.menu.window === win")
        expect("toggleItem.parent === actions && toggleItem.root === win.menu")
        expect("toggleItem.window === win && actions.children[0] === toggleItem")
        expect("win.menu.HMENU", 0)
        expect("toggleItem.shortcut", "Ctrl+S")
        expect("MenuItem.textToKeycode.f12", 123)
        expect("MenuItem.keycodeToText[83]", "S")
        expect("rejects(function(){toggleItem.add(actions);})")
        expect("rejects(function(){actions.add(win.menu);})")
        expect("rejects(function(){actions.insert(choiceA, -1);})")
        expect("rejects(function(){choiceA.index = 99;})")
        expect("rejects(function(){win.menu.remove(choiceA);})")
        run("choiceB.checked = true")
        expect("choiceB.checked && !choiceA.checked")
        run("choiceA.group = 9")
        run("choiceA.checked = true")
        expect("choiceA.checked && choiceB.checked")
        run("choiceA.group = 8")
        expect("choiceA.checked && !choiceB.checked")
        run("actions.remove(choiceB)")
        expect("choiceB.parent === null && choiceB.window === null && choiceB.root === choiceB")
        run("actions.add(choiceB)")
        run("actions.add(choiceB)")
        expect("actions.children.count", 6)
        run("choiceB.index = 0")
        expect("actions.children[0] === choiceB && toggleItem.index == 1")
        run("choiceB.index = 5")
        expect("actions.children[0] === toggleItem && choiceB.index == 5")
        run("global.second = new Window()")
        run("second.menu.add(choiceB)")
        expect("second.menu !== win.menu && choiceB.window === second")
        expect("actions.children.count", 5)
        run("invalidate second")
        expect("isvalid choiceB", 0)
        run("invalidate choiceA")
        expect("actions.children.count", 4)
        expect("rejects(function(){actions.add(choiceA);})")
        run("actions.enabled = false")
        run("toggleItem.fireClick()")
        expect("menuEvents.count", 0)
        run("actions.enabled = true")
        run("toggleItem.fireClick()")
        expect("menuEvents.join(',')", "toggle")
        expect("toggleItem.checked && toggleItem.index == 1")
        for shortcut in ("Shift+Esc", "Shift+Alt+E", "Alt+Enter", "Ctrl+F1", "T"):
            run(f'toggleItem.shortcut = "{shortcut}"')
            expect("toggleItem.shortcut", shortcut)
        for shortcut in ("Ctrl+NoSuchKey", "Ctrl+Ctrl+A", "Alt+", ""):
            run('toggleItem.shortcut = "Ctrl+S"')
            run(f'toggleItem.shortcut = "{shortcut}"')
            expect("toggleItem.shortcut", "")
        run('toggleItem.shortcut = "cTrL+s"')
        for name, shift in [("Down", 4), ("Down", 132), ("Up", 0)]:
            run(f'win.postInputEvent("onKey{name}", %["key" => 83, "shift" => {shift}])')
        client.step(2)
        expect("menuEvents.join(',')", "toggle,toggle")
        expect("rawKeys.count", 0)
        run('toggleItem.shortcut = "T"')
        run("actions.visible = false")
        client.key(84)
        client.key(84, down=False)
        client.step(2)
        expect("rawKeys.join(',')", "down:84,up:84")
        run("actions.visible = true")
        client.key(84)
        client.keypress(116)
        client.key(84, down=False)
        client.step(2)
        expect("rawKeys.join(',')", "down:84,up:84")
        expect("menuEvents.count", 3)
        run("invalidate win.menu")
        expect("isvalid toggleItem", 0)
        expect("win.menu.children.count", 0)


def test_launcher(engine, game):
    events = queue.Queue()
    with (game / "launcher.log").open("wb") as log:
        process = subprocess.Popen(
            [str(engine), "--game", str(game), "--launcher-events=stdio"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=log)

        def read_events():
            for line in process.stdout:
                events.put(line)
            events.put(None)

        def snapshot(*, allow_empty=False):
            deadline = time.monotonic() + 40
            while time.monotonic() < deadline:
                try:
                    line = events.get(timeout=max(0.01, deadline - time.monotonic()))
                except queue.Empty:
                    break
                if line is None:
                    raise RuntimeError(f"engine exited without a menu, see {game / 'launcher.log'}")
                event = json.loads(line)
                if event.get("event") == "menu" and (allow_empty or event["menu"]["items"]):
                    return event["menu"]
            raise TimeoutError(f"no current menu, see {game / 'launcher.log'}")

        def click(menu, item, *, flush=True, **overrides):
            command = {k: menu[k] for k in ("session", "window", "version")}
            command.update(v=1, command="menu_click", id=item["id"], **overrides)
            process.stdin.write((json.dumps(command) + "\n").encode())
            if flush:
                process.stdin.flush()

        threading.Thread(target=read_events, daemon=True).start()
        try:
            first = snapshot()
            group, locked, modal, finish, retire, pending, bar = first["items"]
            check([i["caption"] for i in group["children"]],
                  ["Toggle 0", "Disabled", "-", "One", "Two"], "visible items")
            toggle, disabled, divider, one, two = group["children"]
            check(toggle["shortcut"], "Ctrl+S", "shortcut")
            check((disabled["enabled"], divider["separator"], one["radio"],
                   one["checked"], two["checked"], two["group"]),
                  (False, True, True, True, False, 8), "states")
            check(locked["children"][0]["enabled"], False, "disabled ancestor")
            click(first, bar)
            hidden = snapshot(allow_empty=True)
            check([i["caption"] for i in hidden["items"]], [
                "Actions", "Locked", "Modal", "Finish", "Remove pair", "Discard", "Show bar"
            ], "host panel after hiding the menu bar")
            check(hidden["items"][0], group, "item visibility and ids while bar is hidden")
            click(hidden, locked["children"][0])
            click(hidden, bar)
            shown = snapshot()
            check(shown["items"], first["items"], "restored menu bar")
            first = shown
            click(first, disabled)
            click(first, locked["children"][0])
            click(first, divider)
            click(first, two, session=first["session"] + 1)
            click(first, two, window=first["window"] + 1)
            # Both selections can enter the same input queue. The first callback
            # reorders the tree, invalidating the second before delivery.
            click(first, toggle, flush=False)
            click(first, two)
            updated = snapshot()
            check(updated["version"] > first["version"], True, "monotonic revision")
            moved = updated["items"][0]["children"][1]
            check((moved["caption"], moved["id"], moved["checked"]),
                  ("Toggle 1", toggle["id"], True), "stable id after reordering")
            click(first, toggle)
            # One callback invalidates its own source and another queued target.
            click(updated, retire, flush=False)
            click(updated, pending)
            trimmed = snapshot()
            check([item["id"] for item in trimmed["items"]],
                  [item["id"] for item in (group, locked, modal, finish, bar)], "removed pair")
            click(trimmed, modal)
            dialog = snapshot()
            check(dialog["window"] != first["window"], True, "modal window")
            check(dialog["items"][0]["caption"], "Return", "modal action")
            click(trimmed, toggle)
            click(dialog, dialog["items"][0])
            restored = snapshot()
            check(restored["window"], first["window"], "restored window")
            check(restored["items"][2]["caption"], "Returned", "modal completed")
            click(dialog, dialog["items"][0])
            click(trimmed, toggle)
            click(restored, finish)
            check(process.wait(timeout=10), 0, "launcher exit")
        finally:
            if process.poll() is None:
                process.kill()
                process.wait()
            process.stdin.close()
            process.stdout.close()
    raw = (game / "menu-events.txt").read_bytes()
    encoding = "utf-16" if raw.startswith((b"\xff\xfe", b"\xfe\xff")) else "utf-8-sig"
    check(raw.decode(encoding).splitlines(), ["bar", "bar", "toggle", "retire", "modal", "return", "quit"],
          "exactly-once callbacks")


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    game = Path(tempfile.mkdtemp(prefix="run-", dir=args.output_dir.resolve()))
    shutil.copyfile(SCRIPT, game / "startup.tjs")
    engine = args.engine.resolve(strict=True)
    print(f"engine_sha256={hashlib.sha256(engine.read_bytes()).hexdigest()} game={game}")
    test_script(engine, game)
    test_launcher(engine, game)
    print("PASS Window.menu, shortcuts, modal snapshots and stale click rejection")


if __name__ == "__main__":
    main()
