"""自制 KAG 场景对照。验证等待点预测、读档和跳转取消、快进、脚本屏障与同步回退。"""
import argparse
import json
import os
from pathlib import Path
import struct
import sys
import tempfile
import time
import zlib

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
from console_io import ensure_utf8_console  # noqa: E402
from resource_perf import HeadlessClient, frames  # noqa: E402

STARTUP = """
global.win = new Window();
win.setSize(320, 180);
win.visible = true;
global.root = new Layer(win, null);
root.setSize(320, 180);
root.setImageSize(320, 180);
root.type = ltOpaque;
root.visible = true;
global.calls = 0;
class Parser extends KAGParser {
    function Parser() { super.KAGParser(); }
    function onScript(script, name, line) { global.calls++; }
}
global.k = new Parser();
System.graphicCacheLimit = 33554432;
function advance() {
    var t = k.getNextTag();
    if(t == void) return "eof";
    if(t.tagname == "image" || t.tagname == "img") root.loadImages(t.storage);
    return t.tagname;
}
"""
SCENES = {
    "load": '[p]\n; skip comment\n@image layer=base storage="bg.png"',
    "inline": "[l][img storage=portrait]",
    "change": "[p]\n[image storage=change.png]",
    "mask": "@p\n@image storage=mask.png",
    "script": "[p]\n[iscript]\nignored();\n[endscript]\n[s]",
    "branch": "[p]\n[if exp=false]\n[image storage=unused.png]\n[endif]",
    "dynamic": "[p]\n[image storage=&global.dynamicName]",
    "cancel": "[p]\n[image storage=obsolete.png]",
}


def png(value, width=320, height=180, level=0):
    def chunk(key, payload):
        return (struct.pack(">I", len(payload)) + key + payload
                + struct.pack(">I", zlib.crc32(key + payload)))
    row = b"\0" + bytes((value, 64, 16, 255)) * width
    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", struct.pack(">IIBBBBB", width, height, 8, 6, 0, 0, 0))
            + chunk(b"IDAT", zlib.compress(row * height, level=level)) + chunk(b"IEND", b""))


def check(ok, detail):
    if not ok:
        raise RuntimeError(str(detail))


def run(engine, output, enabled):
    os.environ["KRKR2_FRAME_STATS"] = "1"
    os.environ["KRKR2_KAG_PREFETCH"] = str(int(enabled))
    log = output / ("on.log" if enabled else "off.log")
    observations = []
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        root = Path(tmp).resolve()
        (root / "startup.tjs").write_text(STARTUP, encoding="utf-8")
        for key, body in SCENES.items():
            (root / f"{key}.ks").write_text(f"*start|start\n{body}\n*exit|exit\n[s]\n", encoding="utf-8")
        for i, key in enumerate(("bg", "portrait", "change", "mask", "mask_m", "obsolete", "keep")):
            (root / f"{key}.png").write_bytes(png(30 + i))
        with HeadlessClient(engine, root, seed=1, stderr_path=str(log)) as client:
            ev = client.evaluate
            client.step()
            expected = 0

            def wait(key, decode=True):
                nonlocal expected
                ev(f'k.loadScenario("{key}.ks")')
                tag = ev("advance()")
                check(tag == ("l" if key == "inline" else "p"), (key, tag))
                cursor = (ev("k.curLine"), ev("k.curPos"))
                client.step(3)
                if enabled and decode:
                    expected += 1
                    deadline = time.monotonic() + 5
                    while sum(int(r.get("kag_ready", 0)) for r in frames(log)) < expected:
                        check(time.monotonic() < deadline, f"{key} 等待解码超时，见 {log}")
                        client.step(3)
                        time.sleep(0.002)
                check(cursor == (ev("k.curLine"), ev("k.curPos")), key)
                observations.append((key, tag, cursor))

            for key in ("load", "inline", "change", "mask"):
                wait(key)
                if key == "change":
                    (root / "change.png").write_bytes(png(222))
                tag = ev("advance()")
                check(tag in ("image", "img"), (key, tag))
                client.step()
                observations.append((key, tag, client.frame_hash()))
            # No speculative execution, including onScript and dynamic attributes.
            wait("script", False)
            check(int(ev("global.calls")) == 0, "提前执行了脚本")
            check(ev("advance()") == "s" and int(ev("global.calls")) == 1, "脚本执行次数不符")
            wait("branch", False)
            wait("dynamic", False)
            ev('k.loadScenario("cancel.ks")')
            ev("global.saved = k.store()")
            for action in ('k.goToLabel("*exit")', 'k.restore(global.saved)', 'k.interrupt()'):
                wait("cancel")
                ev(action)
                client.step(3)
                if action == "k.interrupt()":
                    check(ev("advance()") == "interrupt", action)
            # One pump sees only expired suggestions when skipping whole pages.
            ev('k.loadScenario("cancel.ks")')
            ev("k.getNextTag()")
            ev("k.getNextTag()")
            ev('k.goToLabel("*exit")')
            client.step(4)
            ev('k.loadScenario("cancel.ks")')
            ev("k.getNextTag()")
            client.step()
            ev("k.getNextTag()")
            ev('k.goToLabel("*exit")')
            client.step(4)
            # A jump must not cancel a preload from the application.
            ev('System.touchImages(["keep.png"])')
            ev('k.goToLabel("*exit")')
            deadline = time.monotonic() + 5
            while not any(int(r.get("async_completed", 0)) for r in frames(log)):
                check(time.monotonic() < deadline, "显式预加载超时")
                client.step(4)
                time.sleep(0.002)
            ev('root.loadImages("keep.png")')
            client.step()
        rows = list(frames(log))
        counts = {key: sum(int(row.get(key, 0)) for row in rows)
                  for key in ("kag_queued", "kag_ready", "kag_used", "kag_discarded")}
        n = expected if enabled else 0
        check(counts == dict(kag_queued=n, kag_ready=n, kag_used=2 if enabled else 0,
                             kag_discarded=5 if enabled else 0), counts)
        check(int(rows[-1]["async_pending_bytes"]) == 0, "预留未归还")
        check(int(rows[-1]["image_cache_hits"]) == 1, "显式预加载未命中")
        return observations, counts


def measure(engine, output, enabled):
    """测量真实取标签及 loadImages 所在 RPC，等待时间单独排除。"""
    os.environ["KRKR2_KAG_PREFETCH"] = str(int(enabled))
    os.environ["KRKR2_FRAME_STATS"] = "1"
    log = output / f"bench-{int(enabled)}.log"
    times = []
    with tempfile.TemporaryDirectory(dir=output) as tmp:
        root = Path(tmp).resolve()
        (root / "startup.tjs").write_text(STARTUP, encoding="utf-8")
        (root / "bg.png").write_bytes(png(108, 1920, 1080, level=6))
        (root / "load.ks").write_text(SCENES["load"], encoding="utf-8")
        with HeadlessClient(engine, root, seed=1, stderr_path=str(log)) as client:
            client.step()
            for _ in range(7):
                client.evaluate("System.graphicCacheLimit = 0")
                client.evaluate("System.graphicCacheLimit = 33554432")
                client.evaluate('k.loadScenario("load.ks")')
                check(client.evaluate("advance()") == "p", "等待点不符")
                for _ in range(10):
                    client.step()
                    time.sleep(0.01)
                start = time.perf_counter()
                tag = client.evaluate("advance()")
                times.append(round((time.perf_counter() - start) * 1000, 3))
                check(tag == "image", "图片标签不符")
                client.step()
            frame = client.frame_hash()
    return {"load_rpc_ms": times, "hash": frame,
            "used": sum(int(r.get("kag_used", 0)) for r in frames(log))}


if __name__ == "__main__":
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, default=Path("out/kag-prefetch"))
    parser.add_argument("--benchmark", action="store_true")
    args = parser.parse_args()
    args.output_dir.mkdir(parents=True, exist_ok=True)
    if args.benchmark:
        results = [measure(args.engine.resolve(), args.output_dir, flag) for flag in (False, True)]
        check(results[0]["hash"] == results[1]["hash"], results)
        print(json.dumps(results))
        sys.exit(0)
    off, _ = run(args.engine.resolve(), args.output_dir, False)
    on, metrics = run(args.engine.resolve(), args.output_dir, True)
    check(off == on, (off, on))
    print(json.dumps({"observations": on, "counters": metrics}))
