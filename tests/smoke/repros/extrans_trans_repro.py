#!/usr/bin/env python3
"""Script-level smoke for the ported extrans / extNagano transition plugins.

The two plugins are built in (cpp/plugins/extrans, cpp/plugins/extNagano, see
docs/reference/plugins.md). Their only script-visible behaviour is that
``Plugins.link("extrans.dll")`` / ``Plugins.link("extNagano.dll")`` run the
ncbind PreRegist callback, after which ``<layer>.beginTransition(name, ...)``
resolves every provider by name.

This driver does exactly that against the real engine over the RPC channel:

  1. ``Plugins.link`` both module ids (must not raise; the engine publishes
     each internal module as a virtual ``plugin/<id>`` storage entry);
  2. start one transition per band in fixtures/extrans-trans with a per-name
     option table (an unregistered name raises out of beginTransition);
  3. step frames and call ``update()`` on every transitioning layer so the
     handlers' Process() runs (same mechanics as sd_transition_probe.py);
  4. screenshot and check that every band moved away from its solid source-1
     colour - a band that is still exactly SRC1 means the provider never wrote
     pixels.

    python3 tests/smoke/repros/extrans_trans_repro.py \
        --engine <krkr2> --output-dir out/extrans-trans

Exit codes: 0 pass, 1 a transition failed to start or a band never changed,
2 usage error or the engine could not run.
"""
import argparse
import re
import shutil
import sys
from pathlib import Path

_ROOT = Path(__file__).resolve().parents[1]
for _sub in ("core", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in sys.path:
        sys.path.insert(0, _p)

from krkr2_headless import HeadlessClient, HeadlessError  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402

SCENE = Path(__file__).resolve().parent / "fixtures" / "extrans-trans"
MODULES = ("extrans.dll", "extNagano.dll")
WIDTH = 240
BAND_H = 60
SRC1 = (0x20, 0x50, 0xE0)   # ARGB 0x2050e0, written with opa=255 into ltOpaque
SRC2 = (0xE0, 0x50, 0x20)


def read_names(scene_source):
    """The TRANS_NAMES table of the fixture: one name per band, in order."""
    match = re.search(r"const TRANS_NAMES = \[(.*?)\n\];", scene_source, re.S)
    if not match:
        raise RuntimeError("fixture has no TRANS_NAMES table")
    return re.findall(r'\["([^"]+)"\]', match.group(1))


def run(engine, output_dir, frames, seed):
    output_dir.mkdir(parents=True, exist_ok=True)
    log = output_dir / "extrans-trans.log"
    shot = output_dir / "extrans-trans.bmp"
    names = read_names((SCENE / "startup.tjs").read_text(encoding="utf-8"))
    # Keep engine-created savedata out of the shared fixture during parallel CTest.
    scene = output_dir / "scene"
    scene.mkdir(exist_ok=True)
    shutil.copyfile(SCENE / "startup.tjs", scene / "startup.tjs")
    with HeadlessClient(engine, scene.resolve(), seed=seed,
                        stderr_path=str(log)) as client:
        # Plugins.link raises when the module id is unknown; void on success.
        for module in MODULES:
            client.evaluate(f'Plugins.link("{module}")')
        started = []
        for index, name in enumerate(names):
            try:
                started.append(bool(client.evaluate(f'startOne({index}, "{name}")')))
            except HeadlessError as error:
                started.append(f"{name}: {str(error).splitlines()[0]}")
        if not all(v is True for v in started):
            raise RuntimeError("beginTransition failed: " + "; ".join(
                str(v) for v in started if v is not True))
        # Sample every transitioning layer's own image at three phases (early /
        # middle / late). The handlers write into the layer bitmap on every
        # update(); the composite may legitimately skip unchanged regions, so
        # the pixel evidence comes from the layer, not the window.
        samples = {index: [] for index in range(len(names))}
        checkpoints = {max(1, frames // 4), max(2, frames // 2), frames}
        for frame in range(1, frames + 1):
            client.step(1)
            for index in range(len(names)):
                client.evaluate(f"transitions[{index}].update()")
            if frame in checkpoints:
                for index in range(len(names)):
                    # evaluate() hands back a textual TJS value; pack the
                    # three ARGB samples into one comma separated string.
                    packed = client.evaluate(
                        f"(function(){{ var l=transitions[{index}];"
                        f" var r=l.getMainPixel({WIDTH // 4},{BAND_H // 2})+','+"
                        f"l.getMainPixel({WIDTH // 2},{BAND_H // 2})+','+"
                        f"l.getMainPixel({WIDTH * 3 // 4},{BAND_H // 2}); return r; }})()")
                    text = str(packed).strip().strip('"').strip("'")
                    samples[index].append([int(v) for v in text.split(",")])
        client.screenshot(str(shot))
    return names, samples, shot, log


def judge(names, samples):
    """A band passes when any sample differs from SRC1 at any phase.

    getMainPixel returns ARGB ints; the fixture writes SRC1 with alpha 255 on
    an ltOpaque layer, so an untouched pixel is exactly 0xFF2050E0. Zoom-style
    transitions keep SRC1 near the centre, hence three columns.
    """
    failures = []
    changed = []
    src1_argb = 0xFF000000 | (SRC1[0] << 16) | (SRC1[1] << 8) | SRC1[2]
    src2_argb = 0xFF000000 | (SRC2[0] << 16) | (SRC2[1] << 8) | SRC2[2]
    for index, name in enumerate(names):
        seen = [v for phase in samples[index] for v in phase]
        moved = [v for v in seen if v != src1_argb]
        if not moved:
            failures.append(f"band {index} ({name}) layer image still exactly "
                            f"SRC1 {hex(src1_argb)} across {len(samples[index])} "
                            "phases: the provider never wrote pixels")
            continue
        first_phase = samples[index][0]
        if all(v == src2_argb for v in moved):
            how = "reached SRC2"
        elif all(v == src1_argb for v in first_phase):
            how = "started late"
        else:
            how = "blended"
        changed.append((name, hex(moved[0]), how))
    return failures, changed


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--engine", required=True, help="krkr2 executable")
    parser.add_argument("--output-dir", default="out/extrans-trans")
    parser.add_argument("--frames", type=int, default=30)
    parser.add_argument("--seed", type=int, default=0)
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    if not (SCENE / "startup.tjs").is_file():
        print(f"scene missing: {SCENE}", file=sys.stderr)
        return 2
    try:
        names, samples, shot, log = run(engine, Path(args.output_dir), args.frames, args.seed)
    except RuntimeError as error:
        print(f"failed: {error}", file=sys.stderr)
        return 1
    except (HeadlessError, OSError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 2

    failures, changed = judge(names, samples)
    if failures:
        for failure in failures:
            print(f"FAIL: {failure}")
        print(f"screenshot: {shot}")
        return 1
    print(f"PASS: {len(names)} transitions registered via Plugins.link, started, "
          "and every band wrote pixels")
    for name, rgb, how in changed:
        print(f"  {name:<14} {how:<14} rgb={rgb}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
