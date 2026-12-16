"""Unit tests for the headless client helpers. No engine process is needed."""

# Path bootstrap: imports from tests/smoke; this file lives in tests/python/smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import json
import sys
import tempfile
import unittest
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from krkr2_headless import Recording, RecordingStep, replay  # noqa: E402
from krkr2_headless.client import HeadlessClient  # noqa: E402


class FakeClient(HeadlessClient):
    """Stands in for HeadlessClient while exercising locators and replay.

    Inherits the locator helpers and replaces only the transport primitives, so
    the helpers under test are the real ones.
    """

    def __init__(self, tree=None, hashes=None, live=True):
        # Deliberately skips HeadlessClient.__init__: no process is spawned.
        self.tree = tree
        self.hashes = list(hashes or [])
        self.live = live
        self.calls = []

    def call(self, method, **params):
        self.calls.append((method, params))
        return {}

    def step(self, frames=1):
        self.calls.append(("step", {"frames": frames}))
        return {"frames": frames}

    def frame(self):
        hashed = self.hashes.pop(0) if self.hashes else 0
        return {"hash": hashed, "serial": len(self.calls), "valid": True,
                "width": 320, "height": 240}

    def state(self, layers=True, text=False):
        return {"windows": [{"layers": self.tree}], "live": self.live,
                "frame": self.frame()}

    def layer_tree(self, window=0):
        return self.tree

    def wait_stable(self, stable=3, frames=600):
        self.calls.append(("wait_stable", {"stable": stable, "frames": frames}))
        return {"stable": True, "frames": 1}

    def click(self, x, y, button="left", double=False):
        self.calls.append(("click", {"x": x, "y": y, "button": button}))
        return {"x": x, "y": y}


def layer(name, left, top, width=10, height=10, children=(), visible=True):
    return {"name": name, "left": left, "top": top, "width": width,
            "height": height, "visible": visible, "opacity": 255,
            "type": "ltAlpha", "children": list(children)}


class FindLayerTest(unittest.TestCase):
    def test_absolute_coordinates_accumulate_parent_offsets(self):
        tree = layer("root", 0, 0, 320, 240, [
            layer("panel", 40, 30, 160, 120, [layer("child", 5, 7, 20, 20)]),
        ])
        client = FakeClient(tree)
        found = client.find_layer("child")
        self.assertIsNotNone(found)
        self.assertEqual(found["absLeft"], 45)
        self.assertEqual(found["absTop"], 37)

    def test_missing_layer_returns_none(self):
        client = FakeClient(layer("root", 0, 0))
        self.assertIsNone(client.find_layer("nope"))

    def test_layer_names_flattens_the_tree(self):
        tree = layer("root", 0, 0, children=[layer("a", 0, 0),
                                             layer("b", 0, 0)])
        client = FakeClient(tree)
        self.assertEqual(client.layer_names(),
                         ["root", "b", "a"])

    def test_click_layer_targets_the_centre(self):
        tree = layer("root", 0, 0, 320, 240, [layer("panel", 40, 30, 100, 50)])
        client = FakeClient(tree)
        seen = {}
        client.click = lambda x, y, button="left", double=False: seen.update(
            x=x, y=y, button=button)

        client.click_layer("panel")
        self.assertEqual(seen, {"x": 90, "y": 55, "button": "left"})

    def test_click_layer_raises_for_unknown_name(self):
        client = FakeClient(layer("root", 0, 0))
        with self.assertRaises(Exception):
            client.click_layer("missing")


class RecordingTest(unittest.TestCase):
    def test_round_trip_through_json(self):
        recording = Recording(seed=7)
        recording.append(RecordingStep("step", {"frames": 3}, 12345, 9))
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "recording.json"
            recording.save(path)
            loaded = Recording.load(path)
        self.assertEqual(loaded.seed, 7)
        self.assertEqual(len(loaded.steps), 1)
        self.assertEqual(loaded.steps[0].method, "step")
        self.assertEqual(loaded.steps[0].params, {"frames": 3})
        self.assertEqual(loaded.steps[0].frame_hash, 12345)
        self.assertEqual(loaded.steps[0].serial, 9)

    def test_saved_file_is_readable_json(self):
        recording = Recording()
        recording.append(RecordingStep("step", {"frames": 1}, 1, 1))
        with tempfile.TemporaryDirectory() as directory:
            path = Path(directory) / "recording.json"
            recording.save(path)
            payload = json.loads(path.read_text(encoding="utf-8"))
        self.assertEqual(payload["version"], 1)
        self.assertEqual(payload["steps"][0]["frame_hash"], 1)


class ReplayTest(unittest.TestCase):
    def test_matching_hashes_report_no_divergence(self):
        recording = Recording()
        recording.append(RecordingStep("step", {"frames": 1}, 11, 1))
        recording.append(RecordingStep("step", {"frames": 1}, 22, 2))
        client = FakeClient(hashes=[11, 22])
        self.assertEqual(replay(client, recording), [])

    def test_first_mismatch_is_reported_with_its_step(self):
        recording = Recording()
        recording.append(RecordingStep("step", {"frames": 1}, 11, 1))
        recording.append(RecordingStep("step", {"frames": 2}, 22, 2))
        client = FakeClient(hashes=[11, 99])
        divergences = replay(client, recording)
        self.assertEqual(len(divergences), 1)
        self.assertIn("step 1", divergences[0])
        self.assertIn("99", divergences[0])

    def test_replay_stops_at_the_first_mismatch(self):
        recording = Recording()
        for index in range(3):
            recording.append(RecordingStep("step", {"frames": 1}, index, index))
        client = FakeClient(hashes=[0, 99, 2])
        replay(client, recording)
        steps = [call for call in client.calls if call[0] == "step"]
        self.assertEqual(len(steps), 2)


if __name__ == "__main__":
    unittest.main()
