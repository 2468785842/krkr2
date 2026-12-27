#!/usr/bin/env python3
"""Check that two headless runs of the same input produce the same frames.

The fixture at tests/smoke/headless/deterministic deliberately mixes the
three wall-clock sources: Math.random, Math.RandomGenerator and a TJS Timer.
Any one of them leaking real time shows up as a frame-hash difference here.

    headless_determinism.py --engine <krkr2> --output-dir out/determinism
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
import shutil
import wave
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))

from krkr2_headless import HeadlessClient  # noqa: E402

FIXTURE = (Path(__file__).resolve().parents[2] / "tests" / "smoke" / "core" / "fixtures" / "headless" / "deterministic" /
           "startup.tjs")

# Stepping in small increments with a 50 ms timer makes the timer fire on
# specific frames; a wall-clock-driven timer would land anywhere.
STEPS = [1, 2, 1, 3, 1, 5, 2, 1, 8, 1]
SEED = 0


def prepare(work, name, fixture=FIXTURE):
    scene = Path(work) / name
    if scene.exists():
        shutil.rmtree(scene)
    scene.mkdir(parents=True)
    shutil.copy(fixture, scene / "startup.tjs")
    return scene


def trace(engine, scene, seed):
    hashes = []
    with HeadlessClient(engine, scene, seed=seed) as client:
        for frames in STEPS:
            result = client.step(frames)
            hashes.append(result["frame"]["hash"])
        moves = client.evaluate("moves")
        text = client.state(layers=False).get("frames")
    return hashes, moves, text


def audio_trace(engine, scene, split):
    # Silence lasts 1312.5 ms, longer than the four primed 125 ms buffers.
    # The partial last block must drain without replaying stale samples.
    with wave.open(str(scene / "tone.wav"), "wb") as stream:
        stream.setparams((2, 2, 48000, 0, "NONE", "not compressed"))
        stream.writeframes(bytes(63000 * 4))
    with HeadlessClient(engine, scene, seed=SEED) as client:
        if split:
            for _ in range(10):
                client.step(8)
        else:
            client.step(80)
        playing = client.evaluate("sound.status")
        position = client.evaluate("sound.position")
        for frame in range(81, 97):
            client.step(1)
            if client.evaluate("sound.status") == "stop":
                return playing, position, frame
        return playing, position, None


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()

    failures = []

    def check(name, condition, detail=""):
        print(("PASS " if condition else "FAIL ") + name +
              (f" [{detail}]" if detail and not condition else ""))
        if not condition:
            failures.append(name)

    first = prepare(args.output_dir, "run-a")
    second = prepare(args.output_dir, "run-b")
    third = prepare(args.output_dir, "run-c")

    hashes_a, moves_a, _ = trace(args.engine, first, SEED)
    hashes_b, moves_b, _ = trace(args.engine, second, SEED)
    hashes_other, moves_other, _ = trace(args.engine, third, seed=12345)

    check("same seed reproduces every frame", hashes_a == hashes_b,
          f"{hashes_a} != {hashes_b}")
    check("same seed reproduces the timer count", moves_a == moves_b,
          f"{moves_a} != {moves_b}")
    check("the timer actually fired", moves_a > 0, f"moves={moves_a}")
    check("frames change over time", len(set(hashes_a)) > 1,
          f"{hashes_a}")
    check("a different seed changes the frames", hashes_a != hashes_other,
          "seed had no effect; deterministic mode may not be seeding Math")

    audio = FIXTURE.parent.parent / "audio" / "startup.tjs"
    a = audio_trace(args.engine, prepare(args.output_dir, "audio-a", audio), False)
    b = audio_trace(args.engine, prepare(args.output_dir, "audio-b", audio), True)
    check("silent playback follows virtual time beyond the initial queue",
          a[0] == "play" and abs(a[1] - 1280) <= 1, str(a))
    check("silent playback drains on the same frame across RPC step sizes",
          a == b and a[2] is not None and a[2] >= 83, f"{a}, {b}")

    print()
    if failures:
        print(f"{len(failures)} check(s) failed: {', '.join(failures)}")
        return 1
    print(f"all checks passed ({len(STEPS)} steps, {moves_a} timer fires)")
    return 0


if __name__ == "__main__":
    sys.exit(main())
