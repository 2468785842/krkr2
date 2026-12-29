#!/usr/bin/env python3
"""核对同轮的空窗口合成能被跳过，onPaint 再请求更新时仍须派发。"""
import argparse
import os
from pathlib import Path
import re
import sys
import tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "core"))
from console_io import ensure_utf8_console  # noqa: E402
from krkr2_headless import HeadlessClient  # noqa: E402


STARTUP = """global.win = new Window();
win.setSize(96, 96);
win.visible = true;
global.root = new Layer(win, null);
root.setSize(96, 96);
root.setImageSize(96, 96);
root.type = ltOpaque;
root.visible = true;
global.paints = 0;
global.repost = 0;
root.onPaint = function() {
    global.paints++;
    root.fillRect(0, 0, 96, 96, 0x123400 + global.paints);
    if(global.repost) {
        global.repost = 0;
        root.update();
    }
};
"""


def replay(engine, folder, enabled):
    log = folder / f"paint-{enabled}.log"
    env = dict(os.environ, KRKR2_FRAME_STATS="1", KRKR2_WINDOW_COALESCE=str(enabled))
    hashes, counts = [], []
    with HeadlessClient(engine, folder, seed=0, env=env, stderr_path=str(log)) as client:
        client.step(2)
        for repost in (0, 1, 0, 1):
            client.evaluate(f"global.repost={repost},root.update()")
            result = client.step(1)
            if not result["live"] or not result["frame"]["valid"]:
                raise RuntimeError(f"未取得有效帧 {result['frames']}")
            hashes.append(result["frame"]["hash"])
            counts.append(int(client.evaluate("global.paints")))
    if counts != [1, 3, 4, 6] or len(set(hashes)) != 4:
        raise ValueError(f"onPaint 次数或输出不符 {counts=} {hashes=}")
    stats = dict(re.findall(r"(?m)^\[frame-stats\] frame=(\d+) .*?\bwindow_compositions=(\d+)",
                            log.read_text(encoding="utf-8", errors="replace")))
    actual = [int(stats[str(frame)]) for frame in range(3, 7)]
    expected = [1, 2, 1, 2] if enabled else [2, 2, 2, 2]
    if actual != expected:
        raise ValueError(f"合成次数不符 {enabled=} {actual=} {expected=}")
    print(f"KRKR2_WINDOW_COALESCE={enabled}  合成次数 {actual}  onPaint 累计 {counts}")
    return hashes


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, default=Path("out/window-coalescing"))
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    scene = Path(tempfile.mkdtemp(dir=args.output_dir.resolve()))
    (scene / "startup.tjs").write_text(STARTUP, encoding="utf-8-sig")
    before, after = (replay(args.engine.resolve(), scene, flag) for flag in (0, 1))
    if before != after:
        raise ValueError(f"逐帧哈希不一致 {before=} {after=}")


if __name__ == "__main__":
    ensure_utf8_console()
    main()
