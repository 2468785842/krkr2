"""Exercise the MCP server end to end over stdio."""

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

FIXTURE = Path(__file__).resolve().parents[2] / 'tests' / 'smoke' / 'core' / 'fixtures' / 'headless' / 'startup.tjs'
MCP = Path(__file__).resolve().parents[2] / 'tests' / 'smoke' / 'core' / 'krkr2_mcp.py'


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--engine', type=Path, required=True)
    parser.add_argument('--output-dir', type=Path, required=True)
    args = parser.parse_args()
    exe = args.engine.resolve()
    scene_root = args.output_dir.resolve()
    global SCENE
    SCENE = scene_root / 'scene'
    if SCENE.exists():
        shutil.rmtree(SCENE)
    SCENE.mkdir(parents=True)
    shutil.copy(FIXTURE, SCENE / "startup.tjs")

    server = subprocess.Popen(
        [sys.executable, str(MCP), "--engine", str(exe)],
        stdin=subprocess.PIPE, stdout=subprocess.PIPE, stderr=subprocess.PIPE,
        text=True, encoding="utf-8", bufsize=1)
    failures = []

    def check(name, condition, detail=""):
        print(("PASS " if condition else "FAIL ") + name +
              (f" [{detail}]" if detail and not condition else ""))
        if not condition:
            failures.append(name)

    counter = 0

    def send(method, params=None, notify=False):
        nonlocal counter
        counter += 1
        message = {"jsonrpc": "2.0", "method": method}
        if not notify:
            message["id"] = counter
        if params is not None:
            message["params"] = params
        server.stdin.write(json.dumps(message) + "\n")
        server.stdin.flush()
        if notify:
            return None
        line = server.stdout.readline()
        if not line:
            raise SystemExit(f"no reply to {method}: {server.stderr.read()}")
        return json.loads(line)

    def tool(name, **arguments):
        reply = send("tools/call", {"name": name, "arguments": arguments})
        result = reply["result"]
        text = result["content"][0]["text"]
        return result["isError"], json.loads(text) if not result["isError"] else text

    try:
        init = send("initialize", {"protocolVersion": "2024-11-05",
                                   "capabilities": {},
                                   "clientInfo": {"name": "probe", "version": "1"}})
        check("initialize answers", init["result"]["serverInfo"]["name"] ==
              "krkr2-headless", init)
        check("tools capability", "tools" in init["result"]["capabilities"])
        send("notifications/initialized", notify=True)

        listed = send("tools/list")["result"]["tools"]
        names = {entry["name"] for entry in listed}
        expected = {"krkr2_start", "krkr2_step", "krkr2_state", "krkr2_layers",
                    "krkr2_hit", "krkr2_click", "krkr2_key", "krkr2_wait_text",
                    "krkr2_wait_stable", "krkr2_screenshot", "krkr2_eval",
                    "krkr2_quit"}
        check("all tools listed", expected <= names, sorted(expected - names))

        error, started = tool("krkr2_start", game=str(SCENE), frames=3)
        check("start succeeds", not error, started)
        check("start reports geometry",
              started["windows"][0]["width"] == 320, started)

        error, stepped = tool("krkr2_step", frames=5)
        check("step returns a frame hash", not error and
              stepped["frame"]["hash"] != 0, stepped)

        error, layers = tool("krkr2_layers")
        names_seen = [layer["name"] for layer in layers["layers"]]
        check("layers include the fixture root", "root" in names_seen,
              names_seen)

        error, hit = tool("krkr2_hit", x=60, y=50)
        check("hit answers", not error and hit and hit["name"] == "panel", hit)

        error, clicked = tool("krkr2_click", layer="panel")
        check("click by layer name works", not error, clicked)
        tool("krkr2_step", frames=2)
        clicks = SCENE / "headless-clicks.txt"
        check("click reached the script",
              clicks.is_file() and "120:90" in clicks.read_text("utf-16"),
              clicks.read_text("utf-16") if clicks.is_file() else "no file")

        error, state = tool("krkr2_state", text=True)
        check("state answers without layers", not error and
              "layers" not in state["windows"][0], state)

        error, value = tool("krkr2_eval", script="2 + 40")
        check("eval answers", not error and value["value"] == 42, value)

        error, shot = tool("krkr2_screenshot",
                           path=str(SCENE / "mcp.bmp"), scale=2)
        check("screenshot written", not error and
              Path(shot["path"]).is_file(), shot)

        error, quit_result = tool("krkr2_quit")
        check("quit reports a clean exit", not error and
              quit_result["exitCode"] == 0, quit_result)
    finally:
        server.stdin.close()
        server.wait(timeout=60)

    print()
    if failures:
        print(f"{len(failures)} check(s) failed: {', '.join(failures)}")
        return 1
    print("all MCP checks passed")
    return 0


if __name__ == "__main__":
    sys.exit(main())
