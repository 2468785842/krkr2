#!/usr/bin/env python3
"""Model Context Protocol server for the krkr2 headless host.

Serves the optimizer-facing tools over stdio and translates them into the
engine's own stdio JSON-RPC channel. The engine runs as a child process, so
this file needs no engine headers and no extra packages.

    krkr2_mcp.py --engine <krkr2> [--game PATH] [--seed N]

Only local processes talk to it: the engine is spawned as a child and its
channel is a private pipe. `krkr2_eval` executes arbitrary TJS and is meant for
development and test harnesses.
"""

# Path bootstrap: this file lives in a subdirectory of tests/smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import argparse
import json
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from console_io import ensure_utf8_console  # noqa: E402
from private_copy import check_private_copy  # noqa: E402

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402

PROTOCOL_VERSION = "2024-11-05"

TOOLS = [
    {
        "name": "krkr2_start",
        "description": "Start the headless engine on a game directory or "
                       "archive. Returns window size and the first frame.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "game": {"type": "string",
                         "description": "Game directory or XP3 path"},
                "seed": {"type": "integer",
                         "description": "Deterministic seed (default 0)"},
                "frames": {"type": "integer",
                           "description": "Frames to run before reporting"},
            },
            "required": ["game"],
        },
    },
    {
        "name": "krkr2_step",
        "description": "Advance the game by N frames. Queued input takes effect "
                       "here. Returns the frame hash.",
        "inputSchema": {
            "type": "object",
            "properties": {"frames": {"type": "integer", "default": 1}},
        },
    },
    {
        "name": "krkr2_state",
        "description": "Window geometry, frame hash and optionally the layer "
                       "tree or the dialogue text. Ask for layers only when "
                       "the answer is not already in the frame hash.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "layers": {"type": "boolean", "default": False},
                "text": {"type": "boolean", "default": True},
            },
        },
    },
    {
        "name": "krkr2_layers",
        "description": "Layer names with absolute position and size, flat. "
                       "Cheaper than the full nested tree.",
        "inputSchema": {"type": "object", "properties": {}},
    },
    {
        "name": "krkr2_hit",
        "description": "Which layer would receive a click at this window "
                       "coordinate. Runs the game's onHitTest handlers.",
        "inputSchema": {
            "type": "object",
            "properties": {"x": {"type": "integer"}, "y": {"type": "integer"}},
            "required": ["x", "y"],
        },
    },
    {
        "name": "krkr2_click",
        "description": "Queue a click at a window coordinate, or at the centre "
                       "of a named layer. Follow with krkr2_step.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "x": {"type": "integer"},
                "y": {"type": "integer"},
                "layer": {"type": "string",
                          "description": "Layer name; overrides x/y"},
                "button": {"type": "string", "enum": ["left", "right", "middle"]},
                "double": {"type": "boolean", "default": False},
            },
        },
    },
    {
        "name": "krkr2_key",
        "description": "Queue a key down/up by virtual-key code.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "vk": {"type": "integer"},
                "down": {"type": "boolean", "default": True},
            },
            "required": ["vk"],
        },
    },
    {
        "name": "krkr2_wait_text",
        "description": "Advance until the dialogue text contains a substring.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "text": {"type": "string"},
                "frames": {"type": "integer", "default": 600},
            },
            "required": ["text"],
        },
    },
    {
        "name": "krkr2_wait_stable",
        "description": "Advance until the frame hash stops changing.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "stable": {"type": "integer", "default": 3},
                "frames": {"type": "integer", "default": 600},
            },
        },
    },
    {
        "name": "krkr2_screenshot",
        "description": "Write the current composite frame to a BMP file and "
                       "return its path. Use scale to shrink the file.",
        "inputSchema": {
            "type": "object",
            "properties": {
                "path": {"type": "string"},
                "scale": {"type": "integer", "default": 1},
            },
            "required": ["path"],
        },
    },
    {
        "name": "krkr2_eval",
        "description": "Evaluate a TJS expression in the running game. "
                       "Development and test only.",
        "inputSchema": {
            "type": "object",
            "properties": {"script": {"type": "string"}},
            "required": ["script"],
        },
    },
    {
        "name": "krkr2_quit",
        "description": "Stop the engine and report its exit code.",
        "inputSchema": {"type": "object", "properties": {}},
    },
]


class Server:
    def __init__(self, engine, game=None, seed=0):
        self.engine = engine
        self.game = game
        self.seed = seed
        self.client = None

    def ensure_client(self, game=None):
        if self.client is not None:
            return self.client
        target = game or self.game
        if not target:
            raise HeadlessError("no game selected; call krkr2_start first")
        self.client = HeadlessClient(self.engine, target, seed=self.seed)
        return self.client

    def stop_client(self):
        if self.client is None:
            return None
        code, stderr = self.client.close()
        self.client = None
        return code, stderr

    def call_tool(self, name, arguments):
        client = self.ensure_client(arguments.get("game"))
        if name == "krkr2_start":
            frames = int(arguments.get("frames", 1))
            if int(arguments.get("seed", self.seed)) != self.seed:
                # A different seed needs a fresh process; restart with it.
                self.stop_client()
                self.seed = int(arguments["seed"])
                client = self.ensure_client(arguments.get("game"))
            result = client.step(frames)
            state = client.state(layers=False, text=True)
            return {"frames": state["frames"], "frame": state["frame"],
                    "windows": [{"width": w.get("width"), "height": w.get("height")}
                                for w in state["windows"]],
                    "text": state.get("text")}
        if name == "krkr2_step":
            return client.step(int(arguments.get("frames", 1)))
        if name == "krkr2_state":
            state = client.state(layers=arguments.get("layers", False),
                                 text=arguments.get("text", True))
            return state
        if name == "krkr2_layers":
            names = []
            for window in client.state(layers=True)["windows"]:
                stack = [(window.get("layers"), 0, 0)]
                while stack:
                    node, ox, oy = stack.pop()
                    if not node:
                        continue
                    left = ox + node.get("left", 0)
                    top = oy + node.get("top", 0)
                    names.append({
                        "name": node.get("name", ""),
                        "x": left, "y": top,
                        "w": node.get("width"), "h": node.get("height"),
                        "visible": node.get("visible"),
                        "opacity": node.get("opacity"),
                        "type": node.get("type"),
                    })
                    for child in node.get("children", ()):
                        stack.append((child, left, top))
            return {"layers": names, "frame": client.frame()}
        if name == "krkr2_hit":
            return client.hit(int(arguments["x"]), int(arguments["y"]))
        if name == "krkr2_click":
            if "layer" in arguments:
                return client.click_layer(arguments["layer"],
                                          arguments.get("button", "left"))
            return client.click(int(arguments.get("x", 0)),
                                int(arguments.get("y", 0)),
                                arguments.get("button", "left"),
                                bool(arguments.get("double", False)))
        if name == "krkr2_key":
            return client.key(int(arguments["vk"]),
                              bool(arguments.get("down", True)))
        if name == "krkr2_wait_text":
            return client.wait_text(arguments["text"],
                                    int(arguments.get("frames", 600)))
        if name == "krkr2_wait_stable":
            return client.wait_stable(int(arguments.get("stable", 3)),
                                      int(arguments.get("frames", 600)))
        if name == "krkr2_screenshot":
            return client.screenshot(arguments["path"],
                                     int(arguments.get("scale", 1)))
        if name == "krkr2_eval":
            return {"value": client.evaluate(arguments["script"])}
        if name == "krkr2_quit":
            result = client.quit()
            code, stderr = self.stop_client()
            tail = [line for line in stderr.strip().splitlines()[-3:] if line]
            return {"frames": result.get("frames"), "exitCode": code,
                    "stderr": tail}
        raise HeadlessError(f"unknown tool: {name}")


def reply(message):
    sys.stdout.write(json.dumps(message, ensure_ascii=False) + "\n")
    sys.stdout.flush()


def result_text(value):
    return json.dumps(value, ensure_ascii=False)


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser()
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--game", type=Path)
    parser.add_argument("--allow-original-game", action="store_true",
                        help="允许对原始安装运行（会写入 savedata）")
    parser.add_argument("--seed", type=int, default=0)
    args = parser.parse_args()

    if args.game is not None:
        problem = check_private_copy(args.game, args.allow_original_game)
        if problem:
            print(f"refused: {problem}", file=sys.stderr)
            return 2
    server = Server(args.engine, args.game, args.seed)

    for line in sys.stdin:
        line = line.strip()
        if not line:
            continue
        try:
            request = json.loads(line)
        except json.JSONDecodeError:
            reply({"jsonrpc": "2.0", "id": None,
                   "error": {"code": -32700, "message": "parse error"}})
            continue

        method = request.get("method")
        request_id = request.get("id")
        params = request.get("params") or {}

        if method == "initialize":
            reply({"jsonrpc": "2.0", "id": request_id, "result": {
                "protocolVersion": params.get("protocolVersion",
                                              PROTOCOL_VERSION),
                "capabilities": {"tools": {}},
                "serverInfo": {"name": "krkr2-headless", "version": "1.0.0"},
            }})
        elif method in ("notifications/initialized", "initialized"):
            continue
        elif method == "tools/list":
            reply({"jsonrpc": "2.0", "id": request_id,
                   "result": {"tools": TOOLS}})
        elif method == "tools/call":
            name = params.get("name", "")
            arguments = params.get("arguments") or {}
            try:
                value = server.call_tool(name, arguments)
                reply({"jsonrpc": "2.0", "id": request_id, "result": {
                    "content": [{"type": "text", "text": result_text(value)}],
                    "isError": False,
                }})
            except (HeadlessError, KeyError, ValueError) as error:
                reply({"jsonrpc": "2.0", "id": request_id, "result": {
                    "content": [{"type": "text", "text": str(error)}],
                    "isError": True,
                }})
        elif method == "shutdown":
            server.stop_client()
            reply({"jsonrpc": "2.0", "id": request_id, "result": {}})
        else:
            if request_id is not None:
                reply({"jsonrpc": "2.0", "id": request_id,
                       "error": {"code": -32601,
                                 "message": f"unknown method: {method}"}})

    server.stop_client()
    return 0


if __name__ == "__main__":
    sys.exit(main())
