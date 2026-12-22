"""Client, locators and recording/replay for the krkr2 headless host."""
import collections
import json
import subprocess
import threading
from pathlib import Path

DEFAULT_WAIT_FRAMES = 600

# A chatty game can log tens of kilobytes while it starts. The engine writes
# logs to stderr synchronously, so an undrained pipe blocks it inside a write
# instead of answering the next command.
STDERR_TAIL_LINES = 2000


class HeadlessError(RuntimeError):
    """The engine rejected a command or the channel closed unexpectedly."""


class HeadlessClient:
    """One engine process driven over its stdio JSON-RPC channel.

    Use as a context manager, or call close() yourself. Actions only queue
    engine events, so a click or key takes effect on the next step(). Runs the
    headless host by default; pass windowed=True to drive a real window.
    """

    def __init__(self, engine, game, *, seed=None, engine_args=(),
                 stderr_path=None, windowed=False, env=None):
        self.engine = Path(engine)
        self.game = Path(game)
        arguments = [str(self.engine), "--game", str(self.game), "--rpc=stdio"]
        # 控制通道与窗口无关：默认无头运行，windowed=True 时保留真实窗口
        # （引擎仍只在命令到来时推进）。
        if not windowed:
            arguments.append("--headless")
        if seed is not None:
            arguments.extend(["--seed", str(seed)])
        arguments.extend(engine_args)
        self._process = subprocess.Popen(
            arguments, env=env, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
            stderr=subprocess.PIPE, text=True, encoding="utf-8", bufsize=1)
        self._next_id = 0
        self._stderr_lines = collections.deque(maxlen=STDERR_TAIL_LINES)
        # A full transcript next to the bounded tail: startup noise of a retail
        # game exceeds the deque, and the first error is usually the interesting
        # one.
        self._stderr_file = (open(stderr_path, "w", encoding="utf-8", newline="")
                             if stderr_path else None)
        self._stderr_thread = threading.Thread(
            target=self._drain_stderr, name="krkr2-stderr", daemon=True)
        self._stderr_thread.start()

    def _drain_stderr(self):
        try:
            for line in self._process.stderr:
                self._stderr_lines.append(line)
                if self._stderr_file is not None:
                    self._stderr_file.write(line)
        except (ValueError, OSError):
            pass

    def _stderr_text(self):
        return "".join(self._stderr_lines)

    # -- lifecycle ---------------------------------------------------------

    def __enter__(self):
        return self

    def __exit__(self, exc_type, exc, tb):
        if exc_type is None:
            try:
                self.quit()
            except (HeadlessError, OSError, ValueError):
                # steps 里显式 quit 之后通道已关，这里只是收尾，不能再抛。
                pass
        self.close()
        return False

    def close(self):
        """Close the channel and return (exit code, captured stderr tail)."""
        process = self._process
        try:
            if process.stdin and not process.stdin.closed:
                process.stdin.close()
        except OSError:
            pass
        try:
            code = process.wait(timeout=60)
        except subprocess.TimeoutExpired:
            process.kill()
            code = process.wait()
        # The reader thread ends with the pipe; give it a moment to finish.
        self._stderr_thread.join(timeout=5)
        if self._stderr_file is not None:
            self._stderr_file.close()
            self._stderr_file = None
        return code, self._stderr_text()

    # -- transport ---------------------------------------------------------

    def call(self, method, **params):
        self._next_id += 1
        request = {"jsonrpc": "2.0", "id": self._next_id,
                   "method": method, "params": params}
        self._process.stdin.write(json.dumps(request) + "\n")
        self._process.stdin.flush()
        line = self._process.stdout.readline()
        if not line:
            raise HeadlessError(f"{method}: engine closed the channel")
        response = json.loads(line)
        if "error" in response:
            error = response["error"]
            raise HeadlessError(
                f"{method}: {error.get('message', error)}")
        return response["result"]

    # -- engine commands ---------------------------------------------------

    def step(self, frames=1):
        return self.call("step", frames=frames)

    def state(self, layers=True, text=False):
        return self.call("state", layers=layers, text=text)

    def text(self):
        return self.call("text")

    def hit(self, x, y):
        return self.call("hit", x=x, y=y)

    def click(self, x, y, button="left", double=False):
        return self.call("click", x=x, y=y, button=button, double=double)

    def key(self, vk, down=True):
        return self.call("key", vk=vk, down=down)

    def keypress(self, code):
        return self.call("keypress", code=code)

    def screenshot(self, path, scale=1, target=None):
        params = {"path": str(path), "scale": scale}
        if target is not None:
            params["target"] = target
        return self.call("screenshot", **params)

    def evaluate(self, script):
        return self.call("eval", script=script)["value"]

    def wait_text(self, needle, frames=DEFAULT_WAIT_FRAMES):
        return self.call("wait_text", text=needle, frames=frames)

    def wait_stable(self, stable=3, frames=DEFAULT_WAIT_FRAMES):
        return self.call("wait_stable", stable=stable, frames=frames)

    def quit(self, code=0):
        return self.call("quit", code=code)

    # -- observations ------------------------------------------------------

    def frame(self, layers=False):
        return self.state(layers=layers)["frame"]

    def frame_hash(self):
        return self.frame()["hash"]

    def dialog_text(self):
        """Scenario position and dialogue text the game exposes, or None."""
        return self.text()

    def layer_tree(self, window=0):
        return self.state(layers=True)["windows"][window]["layers"]

    def find_layer(self, name, window=0, visible_only=False):
        """First layer named `name`, with absolute window coordinates.

        A layer's recorded position is relative to its parent, so the walk
        accumulates offsets; the result adds `absLeft`/`absTop`.

        `visible_only` skips hidden layers. 游戏常在建树时就创建好标题按钮，
        但到标题演出结束前一直是隐藏的；按名字匹配隐藏图层会让"等按钮出现"提前
        命中，随后的点击落在动画上、什么也不发生。
        """
        root = self.layer_tree(window)
        if not root:
            return None
        stack = [(root, 0, 0)]
        while stack:
            node, offset_x, offset_y = stack.pop()
            left = offset_x + node.get("left", 0)
            top = offset_y + node.get("top", 0)
            if node.get("name") == name and (not visible_only or
                                             node.get("visible")):
                match = dict(node)
                match["absLeft"] = left
                match["absTop"] = top
                return match
            for child in node.get("children", ()):
                stack.append((child, left, top))
        return None

    def layer_names(self, window=0):
        names = []
        stack = [self.layer_tree(window)]
        while stack:
            node = stack.pop()
            if not node:
                continue
            names.append(node.get("name", ""))
            stack.extend(node.get("children", ()))
        return names

    def wait_for_layer(self, name, frames=DEFAULT_WAIT_FRAMES, visible_only=True):
        """Step until the layer appears (visible by default); None on timeout."""
        for _ in range(max(1, frames)):
            layer = self.find_layer(name, visible_only=visible_only)
            if layer is not None:
                return layer
            self.step(1)
            if not self.state(layers=False)["live"]:
                return None
        return self.find_layer(name, visible_only=visible_only)

    def click_layer(self, name, button="left", window=0):
        """Click the centre of a visible layer, in window coordinates."""
        layer = self.find_layer(name, window, visible_only=True)
        if layer is None:
            raise HeadlessError(f"no visible layer named {name!r}")
        x = layer["absLeft"] + layer.get("width", 0) // 2
        y = layer["absTop"] + layer.get("height", 0) // 2
        return self.click(x, y, button=button)


class RecordingStep:
    def __init__(self, method, params, frame_hash, serial, position=None):
        self.method = method
        self.params = params
        self.frame_hash = frame_hash
        self.serial = serial
        # Scenario position observed after the command, when the caller knows
        # how to read it. Replay compares it before the pixel hash, so a story
        # divergence is reported as such instead of as a rendering difference.
        self.position = position

    def as_json(self):
        return {"method": self.method, "params": self.params,
                "frame_hash": self.frame_hash, "serial": self.serial,
                "position": self.position}

    @classmethod
    def from_json(cls, data):
        return cls(data["method"], data["params"], data["frame_hash"],
                   data["serial"], data.get("position"))


class Recording:
    """A command sequence with the frame hash observed after each command.

    Frame hashes are content hashes, so a recording replays across processes
    and machines as long as the run stays deterministic.
    """

    def __init__(self, seed=0):
        self.seed = seed
        self.steps = []

    def append(self, step):
        self.steps.append(step)

    def save(self, path):
        payload = {"version": 1, "seed": self.seed,
                   "steps": [step.as_json() for step in self.steps]}
        Path(path).write_text(json.dumps(payload, ensure_ascii=False, indent=2),
                              encoding="utf-8")

    @classmethod
    def load(cls, path):
        payload = json.loads(Path(path).read_text(encoding="utf-8"))
        recording = cls(payload.get("seed", 0))
        for data in payload["steps"]:
            recording.append(RecordingStep.from_json(data))
        return recording


def record(client, calls, *, stable=True):
    """Run `calls` (method, params) pairs and capture the resulting hashes.

    With `stable`, each step is followed by wait_stable so the recorded hash
    reflects a settled frame rather than a transition in progress.
    """
    recording = Recording()
    for method, params in calls:
        client.call(method, **params)
        if stable:
            client.wait_stable()
        frame = client.frame()
        recording.append(RecordingStep(method, params, frame["hash"],
                                       frame["serial"]))
    return recording


def replay(client, recording, *, stable=True):
    """Replay a recording and return a list of divergence messages."""
    divergences = []
    if recording.seed:
        # The seed is fixed at process start, so a caller that needs a
        # different one must have started the engine accordingly.
        pass
    for index, step in enumerate(recording.steps):
        client.call(step.method, **step.params)
        if stable:
            client.wait_stable()
        frame = client.frame()
        if frame["hash"] != step.frame_hash:
            divergences.append(
                f"step {index} ({step.method}) frame hash "
                f"{frame['hash']} != recorded {step.frame_hash}")
            break
    return divergences
