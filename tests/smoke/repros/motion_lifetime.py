#!/usr/bin/env python3
"""用 motion-sla 公开资源核对模块、共享绘制和 SLA 目标的寿命。"""

import argparse
import json
import os
from pathlib import Path

import motion_sla_baseline as fixture
from console_io import ensure_utf8_console


def check(label, actual, expected):
    if actual != expected:
        raise AssertionError(f"{label}: got {actual!r}, expected {expected!r}")


def modules(client):
    evaluate = client.evaluate
    keys = evaluate("player.countVariables()")
    if keys <= 0:
        raise AssertionError("fixture has no variables")
    timelines = evaluate("player.getMainTimelineLabelList().count")
    evaluate("(function(){var b=new Motion.ResourceManager(win,1048576);"
             "b.clearCache();return 1;})()")
    check("independent manager", evaluate("player.clone().countVariables()"), keys)
    check("timeline", evaluate("player.clone().getMainTimelineLabelList().count"), timelines)
    check("reload identity", evaluate("rm.load(psbPath)===motionData"), 0)
    check("old module", evaluate("player.clone().countVariables()"), keys)
    evaluate("rm.unload(psbPath)")
    check("unloaded", evaluate("rm.isExistMotion(psbPath)"), 0)
    check("live player", evaluate("player.clone().countVariables()"), keys)
    return dict(variables=keys, timelines=timelines)


def draw(client, shared):
    frames = []
    for _, chara, motion, _ in fixture.POSES[:3]:
        client.evaluate(f'setPose("{chara}", "{motion}")')
        if shared:
            client.evaluate("(function(){player.useD3D=1;player.progress(1000.0/60);"
                            "player.setDrawAffineTranslateMatrix(1,0,0,1,0,0);"
                            "player.draw(motion);return 1;})()")
        else:
            client.evaluate("drawCapture()")
        client.step(1)
        frames.append(client.frame_hash())
    if len(set(frames)) != 3:
        raise AssertionError(f"multiple poses produced the same frame {frames}")
    return frames


def targets(client):
    evaluate = client.evaluate
    evaluate("(function(){global.dest=new Layer(win,bg);dest.setSize(640,480);"
             "dest.setImageSize(640,480);dest.visible=true;return 1;})()")
    counts = []
    for name in ("motion", "motion", "dest", "motion"):
        evaluate(f"(function(){{sla.targetLayer={name};return 1;}})()")
        evaluate("drawAccurate()")
        client.step(1)
        counts.append([evaluate(f"{parent}.children.count") for parent in ("motion", "dest")])
        before = evaluate(f"{name}.children.count")
        evaluate("sla.assign(sla)")
        check("self assignment", evaluate(f"{name}.children.count"), before)
    if counts[2][1] <= 0 or counts[2][0] >= counts[0][0]:
        raise AssertionError(f"no layer moved to the second target {counts}")
    check("same target", counts[1], counts[0])
    check("return to first target", counts[3], counts[0])

    def redraw():
        evaluate("drawAccurate()")
        client.step(1)
        return client.frame_hash()

    # This fixture's first pose creates one hidden source and one visible
    # destination. A same-size source edit must be visible on the next draw.
    initial = redraw()
    evaluate("(function(){for(var i=0;i<motion.children.count;++i){"
             "var t=motion.children[i];if(!t.visible)"
             "t.colorRect(0,0,t.width,t.height,0xff0000,255);}return 1;})()")
    changed = redraw()
    if changed == initial:
        raise AssertionError("source edit did not reach the next frame")
    evaluate("(function(){for(var i=0;i<motion.children.count;++i){"
             "var t=motion.children[i];if(t.visible)"
             "t.colorRect(0,0,t.width,t.height,0x00ff00,255);}return 1;})()")
    check("destination edit", redraw(), changed)
    return dict(children=counts, before=initial, after=changed)


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, default=Path("out/motion-lifetime"))
    args = parser.parse_args()
    root = args.output_dir.resolve()
    report = {}
    for name, probe in (("modules", modules), ("capture", lambda c: draw(c, False)),
                        ("shared", lambda c: draw(c, True)), ("targets", targets),
                        ("uncached", targets)):
        scene = root / name
        fixture.write_scene(scene, fixture.DEFAULT_PSB)
        env = dict(os.environ, KRKR2_MOTION_SLA_CACHE="0" if name == "uncached" else "1")
        with fixture.HeadlessClient(args.engine.resolve(), scene, seed=0, env=env,
                                    stderr_path=str(root / f"{name}.log")) as client:
            report[name] = probe(client)
    check("shared versus explicit capture", report["shared"], report["capture"])
    check("SLA cache", report["targets"], report["uncached"])
    print(json.dumps(report, ensure_ascii=False))


if __name__ == "__main__":
    main()
