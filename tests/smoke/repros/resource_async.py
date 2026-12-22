"""普通窗口的异步 Bitmap 回归，以及独立无头 PNG 预加载测量。"""
import argparse
import json
import os
from pathlib import Path
import re
import subprocess
import sys
import tempfile
import time

from PIL import Image

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
from console_io import ensure_utf8_console  # noqa: E402
from resource_perf import HeadlessClient, frames  # noqa: E402

WINDOW = """
global.win = new Window();
win.setSize(240, 160);
win.visible = true;
global.root = new Layer(win, null);
root.setSize(240,160);
root.setImageSize(240,160);
root.type = ltOpaque;
root.visible = true;
"""
CALLBACKS = """
global.done = "";
class Probe extends Bitmap {
    var tag;
    function Probe(id) {
        super.Bitmap(4,4);
        tag = id;
    }
    function onLoaded(meta, isAsync, failed, message) {
        global.done += tag;
        Debug.message("IMAGE_RESULT:" + global.done + ":" + isAsync + ":" +
                      failed + ":" + (failed ? 0 : getPixel(0,0)));
        if(tag == "a") setPixel(0,0,0xffffff);
    }
}
global.a = new Probe("a");
global.b = new Probe("b");
global.c = new Probe("c");
global.d = new Probe("d");
System.graphicCacheLimit = 8388608;
global.started = 0;
function test() {
    if(++global.started == 1) {
        System.touchImages(["old.png","old2.png"]);
        System.graphicCacheLimit = 0;
        System.graphicCacheLimit = 8388608;
        a.loadAsync("a.png");
        b.loadAsync("a.png");
        c.loadAsync("b.png");
        d.loadAsync("broken.png");
    }
}
System.addContinuousHandler(test);
"""


def window_test(engine, root, log):
    (root / "startup.tjs").write_text(WINDOW + CALLBACKS, encoding="utf-8")
    for index, name in enumerate(("a", "b", "old", "old2")):
        Image.new("RGBA", (256, 256), (0, 0, 20 + index, 255)).save(root / f"{name}.png")
    (root / "broken.png").write_bytes(b"invalid image data")
    with log.open("wb") as stream:
        subprocess.run([str(engine), "--game", str(root), "--frames=35"],
                       stdout=stream, stderr=subprocess.STDOUT, timeout=30, check=True)
    results = re.findall(r"IMAGE_RESULT:([a-d]+:\d+:\d+:\d+)", log.read_text(errors="replace"))
    if results != ["a:1:0:1310720", "ab:1:0:1310720", "abc:1:0:1376256", "abcd:1:1:0"]:
        raise RuntimeError(f"回调顺序、可写副本或错误通知不符 {results}")
    rows = list(frames(log))
    uploads = [int(row["async_upload_bytes"]) for row in rows]
    if (sum(int(row["async_merged"]) for row in rows) != 1
            or sum(int(row["preload_skipped"]) for row in rows) != 2
            or max(int(row["async_completed"]) for row in rows) > 2
            or [n for n in uploads if n] != [262144] * 3
            or int(rows[-1]["image_cache_bytes"]) != 524288):
        raise RuntimeError(f"合并、取消或交付预算异常，见 {log}")
    return {"callbacks": results, "upload_frames": sum(n > 0 for n in uploads)}


def preload_test(engine, root, log):
    names = [f"sample{i}.png" for i in range(16)]
    for i, name in enumerate(names):
        Image.new("RGBA", (1024, 768), (i, 20, 80, 255)).save(root / name)
    (root / "startup.tjs").write_text(WINDOW + "System.graphicCacheLimit = 67108864;",
                                     encoding="utf-8")
    request = f"System.touchImages({json.dumps(names)})"
    with HeadlessClient(engine, root, seed=1, stderr_path=str(log)) as client:
        client.step()
        start = time.perf_counter()
        client.evaluate(request)
        with log.open(errors="replace") as stream:
            while time.perf_counter() - start < 15:
                client.step()
                if re.search(r"\bimage_cache_bytes=50331648\b", stream.read()):
                    break
                time.sleep(0.001)
            else:
                raise RuntimeError(f"未完成全部预加载，见 {log}")
        elapsed = (time.perf_counter() - start) * 1000
        client.evaluate('root.loadImages("sample15.png")')
        client.step()
        frame = client.frame_hash()
        # Leave work in flight at shutdown.
        client.evaluate("System.graphicCacheLimit = 0")
        client.evaluate("System.graphicCacheLimit = 67108864")
        client.evaluate(request)
    code, tail = client.close()
    if code:
        raise RuntimeError(f"带在途任务退出失败 {code} {tail}")
    rows = list(frames(log))
    if int(rows[-1]["image_cache_hits"]) != 1 or int(rows[-1]["async_pending_bytes"]):
        raise RuntimeError("预加载未命中或未归还像素预算")
    if "async_completed" in rows[0]:
        if max(int(row["async_completed"]) for row in rows) > 2:
            raise RuntimeError("单帧交付过多")
        expected = 0 if os.environ["KRKR2_IMAGE_WORKERS"] == "1" else len(names)
        if sum(int(row["async_pool_png"]) for row in rows) != expected:
            raise RuntimeError("PNG 路径计数不符")
    return {"batch_ms": round(elapsed, 2), "hash": frame}


if __name__ == "__main__":
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", required=True, type=Path)
    parser.add_argument("--window", action="store_true")
    parser.add_argument("--workers", type=int, choices=range(1, 9), default=2)
    parser.add_argument("--output-dir", type=Path, default=Path("out/resource-async"))
    args = parser.parse_args()
    os.environ.update(KRKR2_FRAME_STATS="1", KRKR2_IMAGE_WORKERS=str(args.workers),
                      KRKR2_IMAGE_COMPLETIONS="2", KRKR2_IMAGE_UPLOAD_KIB="128")
    args.output_dir.mkdir(exist_ok=True, parents=True)
    with tempfile.TemporaryDirectory(dir=args.output_dir) as tmp:
        test = window_test if args.window else preload_test
        print(json.dumps(test(args.engine.resolve(), Path(tmp).resolve(),
                              args.output_dir / "engine.err.log")))
