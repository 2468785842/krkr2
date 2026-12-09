#!/usr/bin/env python3
"""Engine-level probe for the SD cross-fade family (`ConstAlphaBlend_SD*`).

`blend-matrix` cannot carry these: the transition handler only advances when the
transitioning layer is completed again, and the TJS per-frame hooks (`Timer`,
`onPaint`) do not fire under the virtual clock that the headless and capture
hosts run with. This probe steps frames over the RPC channel and calls
`<layer>.update()` on every frame, which is what advances the cross-fade
deterministically.

It then answers the two questions the unit tests cannot:

  * pixels: the software and hardware backends must produce the same frame at
    the same phase (`max_delta<=1`, no pixel over that threshold), and
  * coverage: the hardware run must log `[gpu] 接管 ConstAlphaBlend_SD`,
    `..._SD_a` and `..._SD_d`, i.e. the engine really dispatches those methods
    and the GPU path really takes them over.

    python3 tools/game-smoke/repros/sd_transition_probe.py \
        --engine <krkr2> --output-dir out/sd-transition

Exit codes: 0 pixels within tolerance and every method taken over, 1 either
check failed, 2 usage error or a side could not start.
"""
import argparse
import json
import os
import re
import sys
from pathlib import Path

# Path bootstrap: this file lives in a subdirectory of tools.
_ROOT = Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402
import pixel_diff  # noqa: E402

SCENE = Path(__file__).resolve().parent / "fixtures" / "sd-transition"
EXPECTED = ("ConstAlphaBlend_SD", "ConstAlphaBlend_SD_a", "ConstAlphaBlend_SD_d")


def takeover_names(log_text):
    """Method names the GPU announced as taken over, from the engine log."""
    return set(re.findall(r"\[gpu\] 接管 (\S+)", log_text))


def advance(client, frames, count):
    """Step one frame at a time and re-update every transition layer.

    This is the only thing that moves a cross-fade forward here: the handler
    steps when the transitioning layer is completed again.
    """
    for _ in range(frames):
        client.step(1)
        for index in range(count):
            client.evaluate(f"transitions[{index}].update()")


def run(engine, output_dir, tag, renderer, frames, seed):
    """Run the scene on one backend and return its captures plus log."""
    output_dir.mkdir(parents=True, exist_ok=True)
    log = output_dir / f"{tag}.log"
    shot = output_dir / f"{tag}.bmp"
    with HeadlessClient(engine, SCENE, seed=seed,
                        engine_args=(f"--set=renderer={renderer}",),
                        stderr_path=str(log)) as client:
        count = int(client.evaluate("transitions.count"))
        if count <= 0:
            raise HeadlessError("scene exposes no transition layers")
        advance(client, frames, count)
        client.screenshot(str(shot))
    return {"tag": tag, "renderer": renderer, "count": count,
            "screenshot": str(shot), "log": str(log)}


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 executable")
    parser.add_argument("--output-dir", default="out/sd-transition")
    parser.add_argument("--frames", type=int, default=100,
                        help="frames to advance before the screenshot")
    parser.add_argument("--seed", type=int, default=0)
    parser.add_argument("--threshold", type=int, default=1,
                        help="allowed per-channel delta between backends")
    parser.add_argument("--json", action="store_true")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    if not (SCENE / "startup.tjs").is_file():
        print(f"scene missing: {SCENE}", file=sys.stderr)
        return 2
    output_dir = Path(args.output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    for stale in (list(output_dir.glob("*.bmp")) +
                  list(output_dir.glob("*.log"))):
        stale.unlink()
    os.environ["KRKR2_GPU_COPY"] = "1"   # the SD takeover lives behind it

    try:
        software = run(engine, output_dir, "software", "software", args.frames,
                       args.seed)
        hardware = run(engine, output_dir, "hardware", "hardware", args.frames,
                       args.seed)
    except (HeadlessError, OSError) as error:
        print(f"FAIL: {error}", file=sys.stderr)
        return 2

    taken = takeover_names(Path(hardware["log"]).read_text(errors="replace"))
    missing = [name for name in EXPECTED if name not in taken]
    comparison = pixel_diff.compare(software["screenshot"],
                                   hardware["screenshot"], args.threshold)
    pixels_ok = ("error" not in comparison
                 and comparison["over_threshold"] == 0)
    report = {
        "scene": str(SCENE),
        "frames": args.frames,
        "engine": str(engine),
        "threshold": args.threshold,
        "software": software,
        "hardware": hardware,
        "takeover": sorted(taken & set(EXPECTED)),
        "missing_takeover": missing,
        "pixels": comparison,
        "passed": bool(pixels_ok and not missing),
    }
    (output_dir / "sd-transition-report.json").write_text(
        json.dumps(report, indent=2, ensure_ascii=False) + "\n",
        encoding="utf-8")
    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
    else:
        print(f"scene {SCENE.name}  frames={args.frames}")
        if "error" in comparison:
            print(f"pixels  {comparison['error']}")
        else:
            print(f"pixels  max_delta={comparison['max_delta']} "
                  f"over={comparison['over_threshold']}/{comparison['total']} "
                  f"({comparison['ratio'] * 100:.3f}%) "
                  f"bbox={comparison['bbox']} "
                  f"-> {'PASS' if pixels_ok else 'FAIL'}")
        print(f"takeover {sorted(taken & set(EXPECTED))}")
        if missing:
            print(f"missing  {missing} (engine never dispatched or never took "
                  f"over these)")
        print("PASS" if report["passed"] else "FAIL")
    return 0 if report["passed"] else 1


if __name__ == "__main__":
    raise SystemExit(main())
