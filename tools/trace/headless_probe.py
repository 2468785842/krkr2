"""Drive the krkr2 headless host over its stdio JSON-RPC channel.

Copies the self-authored fixture into a fresh work directory, runs the checks
below and prints one line per check. Exit code 0 only when every check passes.
"""

# Path bootstrap: imports from tests/smoke; this file lives in tools/trace.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[2] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import argparse
import json
import shutil
import subprocess
import sys
from pathlib import Path

FIXTURE = Path(__file__).resolve().parents[2] / "tests" / "smoke" / "core" / "fixtures" / "headless" / "startup.tjs"


class Client:
    def __init__(self, exe, scene):
        self.proc = subprocess.Popen(
            [str(exe), "--game", str(scene), "--headless", "--rpc=stdio"],
            stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True, encoding="utf-8", bufsize=1)
        self.counter = 0

    def request(self, method, **params):
        self.counter += 1
        request = {"jsonrpc": "2.0", "id": self.counter, "method": method,
                   "params": params}
        self.proc.stdin.write(json.dumps(request) + "\n")
        self.proc.stdin.flush()
        line = self.proc.stdout.readline()
        if not line:
            raise RuntimeError(
                f"no response to {method}: {self.proc.stderr.read()}")
        response = json.loads(line)
        if response.get("id") != self.counter or response.get("jsonrpc") != "2.0":
            raise RuntimeError(f"mismatched response to {method}")
        return response

    def call(self, method, **params):
        response = self.request(method, **params)
        if "error" in response:
            raise RuntimeError(f"{method}: {response['error']}")
        return response["result"]

    def close(self):
        try:
            if self.proc.stdin and not self.proc.stdin.closed:
                self.proc.stdin.close()
        except OSError:
            pass
        self.proc.wait(timeout=60)
        return self.proc.returncode, self.proc.stderr.read()


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()

    scene = args.output_dir / "scene"
    if scene.exists():
        shutil.rmtree(scene)
    scene.mkdir(parents=True)
    shutil.copy(FIXTURE, scene / "startup.tjs")

    checks = []

    def check(name, condition, detail=""):
        checks.append((name, bool(condition), detail))
        print(("PASS " if condition else "FAIL ") + name +
              (f" [{detail}]" if detail and not condition else ""))

    client = Client(args.engine, scene)
    exit_code = 1
    stderr = ""
    try:
        state = client.call("state", layers=True)
        check("window live", state["live"] is True)
        for params in ({}, {"protocolVersion": 2}, {"protocolVersion": "1"},
                       {"protocolVersion": True}, {"protocolVersion": 1.0},
                       {"protocolVersion": 1, "extra": 0}):
            reply = client.request("editor.hello", **params)
            check(f"reject invalid editor handshake {params}",
                  reply.get("error", {}).get("code") == -32000 and "result" not in reply,
                  reply)
        hello = client.call("editor.hello", protocolVersion=1)
        check("editor control contract",
              type(hello["protocolVersion"]) is int and hello["protocolVersion"] == 1 and
              isinstance(hello["methods"], list) and len(hello["methods"]) == 3 and
              set(hello["methods"]) == {"state", "step", "quit"} and
              hello["sharedTexture"] is False, hello)
        for method in ("editor.attach", "editor.frame"):
            reply = client.request(method)
            check(f"reject unnegotiated {method}",
                  reply.get("error", {}).get("code") == -32000 and "result" not in reply,
                  reply)
        check("handshake does not advance the scene",
              client.call("state", layers=False)["frames"] == state["frames"])
        window = state["windows"][0]
        check("paint box 320x240",
              window["width"] == 320 and window["height"] == 240,
              f"{window['width']}x{window['height']}")

        root = window["layers"]
        check("primary layer named root", root["name"] == "root", root["name"])
        names = [child["name"] for child in root["children"]]
        check("nested children listed", names == ["panel", "hidden"], names)
        hidden = next((c for c in root["children"] if c["name"] == "hidden"),
                      None)
        check("hidden layer reports visible=false",
              hidden is not None and hidden["visible"] is False)

        stepped = client.call("step", frames=3)
        check("frames presented", stepped["frame"]["serial"] >= 1,
              stepped["frame"])
        check("frame has pixels",
              stepped["frame"]["valid"] and stepped["frame"]["hash"] != 0)

        hit_panel = client.call("hit", x=60, y=50)
        check("hit lands on panel",
              hit_panel is not None and hit_panel["name"] == "panel", hit_panel)
        hit_root = client.call("hit", x=300, y=220)
        check("hit falls through to root",
              hit_root is not None and hit_root["name"] == "root", hit_root)

        before = client.call("state", layers=False)["frame"]["hash"]
        client.call("eval", script="hidden.visible = true")
        client.call("step", frames=2)
        after = client.call("state", layers=False)["frame"]["hash"]
        check("layer change alters the frame", before != after,
              f"{before} == {after}")

        shot = client.call("screenshot", path=str(scene / "frame.bmp"), scale=2)
        saved = Path(shot["path"])
        check("screenshot written",
              saved.is_file() and saved.stat().st_size > 1024,
              f"{saved.stat().st_size if saved.is_file() else 0} bytes")

        client.call("click", x=60, y=50)
        client.call("step", frames=2)
        clicks = (scene / "headless-clicks.txt")
        recorded = clicks.read_text("utf-16") if clicks.is_file() else ""
        check("click reached the script", "60:50" in recorded,
              recorded or "no file")

        stable = client.call("wait_stable", stable=2, frames=120)
        check("scene settles", stable["stable"] is True, stable)

        value = client.call("eval", script="1 + 2 * 3")
        check("eval evaluates", value["value"] == 7, value)

        text = client.call("text")
        check("text query answers without a scenario",
              "storage" in text and text["storage"] is None, text)

        client.call("quit", code=0)
    except Exception as error:  # noqa: BLE001 - report, do not hide
        check("protocol run", False, str(error))
    finally:
        exit_code, stderr = client.close()

    check("clean exit", exit_code == 0, f"exit {exit_code}")

    failed = [name for name, ok, _ in checks if not ok]
    print()
    if failed:
        print(f"{len(failed)} check(s) failed: {', '.join(failed)}")
        tail = "\n".join(stderr.strip().splitlines()[-8:])
        if tail:
            print("--- stderr (tail) ---")
            print(tail)
        return 1
    print(f"all {len(checks)} checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
