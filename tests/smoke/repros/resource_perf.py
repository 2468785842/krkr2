"""自制资源场景和逐帧统计摘要。需要 Pillow 和启用 GPU 的桌面引擎。"""
import argparse
import json
import math
import os
from pathlib import Path
import sys
import tempfile
import time

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "core"))
from console_io import ensure_utf8_console  # noqa: E402
from krkr2_headless import HeadlessClient  # noqa: E402

SCENE = """
global.win = new Window();
win.setSize(960, 540);
win.visible = true;
global.bg = new Layer(win, null);
bg.setSize(960, 540);
bg.type = ltOpaque;
bg.visible = true;
global.actor = new Layer(win, bg);
actor.setSize(240, 480);
actor.visible = false;
global.src = new Layer(win, bg);
src.setSize(960, 540);
src.visible = false;
System.graphicCacheLimit = 8388608;
global.tick = 0;
function advanceScene() {
    var n = ++global.tick;
    if(n == 1) bg.loadImages("bg0.png");
    if(n > 1 && n <= 31) bg.loadImages("bg" + (n % 5) + ".png");
    if(n > 31 && n <= 61) {
        actor.loadImages("actor" + (n % 2) + ".png");
        actor.visible = true;
    }
    if(n > 61 && n <= 91) {
        for(var i = 0; i < 5; ++i) bg.loadImages("bg" + i + ".png");
    }
    if(n == 92) {
        src.loadImages("bg0.png");
        bg.beginTransition("crossfade", false, src, %["time" => 400]);
    }
    if(n >= 92 && n <= 121) bg.update();
    if(n > 121) actor.left = (n * 7) % 720;
}
System.addContinuousHandler(advanceScene);
"""
PHASES = [("cold", 1), ("background", 30), ("portrait", 30),
          ("skip", 30), ("transition", 30), ("animation", 60)]


def frames(log):
    for line in log.read_text(errors="replace").splitlines():
        if line.startswith("[frame-stats] "):
            yield dict(token.split("=", 1) for token in line.split()[1:] if "=" in token)


def summary(rows):
    if not rows:
        raise ValueError("没有帧统计")
    field = "frame_total_us" if "frame_total_us" in rows[0] else "update_us"
    samples = sorted(float(row[field]) for row in rows)
    result = {"frames": len(rows), "field": field, "over_50ms": sum(x > 50000 for x in samples)}
    for p in (50, 95, 99):
        result[f"p{p}"] = samples[math.ceil(p * len(samples) / 100) - 1]
    for key in ("storage_read_us", "xp3_decompress_us", "image_decode_us",
                "image_cache_hits", "image_cache_misses", "preload_duplicates", "preload_skipped",
                "async_completed", "async_merged", "async_upload_bytes", "async_pool_png"):
        if key in rows[0]:
            result[key] = sum(int(row[key]) for row in rows)
    for key in ("async_pending_bytes", "async_queue_size", "image_cache_bytes"):
        if key in rows[0]:
            result["peak_" + key] = max(int(row[key]) for row in rows)
    return result


def run(engine, output):
    from PIL import Image
    os.environ["KRKR2_FRAME_STATS"] = "1"
    output.mkdir(parents=True, exist_ok=True)
    log = output / "engine.err.log"
    report = {}
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        root = Path(tmp)
        (root / "startup.tjs").write_text(SCENE, encoding="utf-8")
        for prefix, size, count in (("bg", (960, 540), 5), ("actor", (240, 480), 3)):
            for i in range(count):
                Image.new("RGBA", size, (40*i, 140, 200-i*30, 255)).save(root / f"{prefix}{i}.png")
        start = time.perf_counter()
        with HeadlessClient(engine, root, seed=1, stderr_path=str(log)) as client:
            for name, count in PHASES:
                client.step(count)
                if name == "cold":
                    report["start_to_first_step_ms"] = round((time.perf_counter()-start)*1000, 2)
                report[name] = {"hash": client.frame_hash()}
            if int(client.evaluate("global.tick")) != 181:
                raise RuntimeError("场景推进次数不符")
            client.evaluate('System.graphicCacheLimit = 0')
            client.evaluate('System.graphicCacheLimit = 460800')
            client.evaluate('System.touchImages(["bg0.png","actor2.png","actor1.png"],460800)')
            client.evaluate('System.touchImages(["actor2.png"])')
            for _ in range(200):
                client.step()
                time.sleep(0.005)
                if sum(int(row.get("preload_skipped", 0)) for row in frames(log)) >= 2:
                    break
            client.evaluate('actor.loadImages("actor2.png")')
            client.step()
    if sys.platform in ("darwin", "linux"):
        import resource
        rss = resource.getrusage(resource.RUSAGE_CHILDREN).ru_maxrss
        report["child_peak_rss_bytes"] = rss if sys.platform == "darwin" else rss * 1024
    rows = list(frames(log))
    offset = 0
    for name, count in PHASES:
        report[name].update(summary(rows[offset:offset+count]))
        offset += count
    probe = rows[offset:]
    report["preload"] = summary(probe)
    if (report["preload"].get("preload_duplicates") != 1
            or report["preload"]["preload_skipped"] != 2
            or int(probe[-1]["image_cache_hits"]) != 1
            or int(probe[-1]["async_pending_bytes"]) != 0
            or any(int(row["image_cache_bytes"]) > int(row["image_cache_limit"]) for row in rows)):
        raise RuntimeError(f"预加载回归失败 {report['preload']}")
    return report


if __name__ == "__main__":
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    source = parser.add_mutually_exclusive_group(required=True)
    source.add_argument("--engine", type=Path)
    source.add_argument("--log", type=Path)
    parser.add_argument("--output-dir", type=Path, default=Path("out/resource-perf"))
    args = parser.parse_args()
    data = summary(list(frames(args.log))) if args.log else run(args.engine, args.output_dir)
    print(json.dumps(data, indent=2))
