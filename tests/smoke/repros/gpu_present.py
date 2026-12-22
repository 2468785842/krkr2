"""窗口模式下对比单帧和双帧呈现。需要可用的 SDL_GPU 显示设备。"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile

_HERE = Path(__file__).resolve().parent
sys.path.insert(0, str(_HERE.parent / "core"))
from console_io import ensure_utf8_console  # noqa: E402
from resource_perf import frames  # noqa: E402


def run(engine, root, mode, count, stress=False):
    scene = root / "scene"
    shutil.copytree(Path(__file__).parent / "fixtures" / "sdl-desktop", scene)
    with (scene / "startup.tjs").open("a", encoding="utf-8") as script:
        script.write("""
var frameIndex = 0;
function repaint() {
    frameIndex++;
    scene.colorRect(0, 0, 320, 240, 0x204060 + (frameIndex % 128), 255);
}
System.addContinuousHandler(repaint);
""")
    if stress:
        path = scene / "startup.tjs"
        source = path.read_text(encoding="utf-8").replace("320, 240", "1920, 1080")
        path.write_text(source.replace("frameIndex++;", """frameIndex++;
    for(var i = 0; i < 80; i++)
        scene.colorRect(0, 0, 1920, 1080, 0x302010 + i, 128);"""), encoding="utf-8")
    capture = root / "frame.bmp"
    log = root / "engine.log"
    env = dict(os.environ, KRKR2_GPU_DOUBLE_PRESENT=str(mode),
               KRKR2_FRAME_STATS="1")
    if stress:
        env.pop("KRKR2_CAPTURE", None)
    else:
        env.update(KRKR2_CAPTURE=str(capture), KRKR2_CAPTURE_FRAMES=str(count))
    with log.open("wb") as output:
        subprocess.run([engine, "--game", scene, f"--frames={count if stress else count + 5}"],
                       env=env, stdout=output, stderr=subprocess.STDOUT,
                       timeout=45, check=True)
    rows = list(frames(log))
    depths = [int(row["present_depth"]) for row in rows]
    if sum(bool(d) for d in depths) < count // 2 or max(depths) > mode + 1:
        raise RuntimeError(f"呈现次数不足或超过在途上限，见 {log}")
    if stress:
        if len(rows) != count:
            raise RuntimeError(f"帧数异常，见 {log}")
        print(f"mode={mode} double={depths.count(2)} log={log}")
        for key in ("frame_total_us", "present_wait_us", "acquire_us"):
            values = sorted(int(row[key]) for row in rows)
            print(f"{key} p95={values[count * 95 // 100 - 1]} sum={sum(values)}")
        return
    digest = hashlib.sha256(capture.read_bytes()).hexdigest()
    print(f"mode={mode} frame={count} double={depths.count(2)} sha256={digest}")
    return digest


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--stress", action="store_true", help="额外跑 1080p 混合负载")
    args = parser.parse_args()
    engine = args.engine.resolve()
    out = Path("out/gpu-present").resolve()
    out.mkdir(parents=True, exist_ok=True)
    hashes = set()
    for count in (31, 96):
        pair = {run(engine, Path(tempfile.mkdtemp(dir=out)), mode, count)
                for mode in (0, 1)}
        if len(pair) != 1:
            raise RuntimeError(f"第 {count} 帧开关前后截图不一致")
        hashes.update(pair)
    if len(hashes) != 2:
        raise RuntimeError("两个检查点画面相同，未验证动态刷新")


    if args.stress:
        for mode in (0, 1):
            run(engine, Path(tempfile.mkdtemp(dir=out)), mode, 100, stress=True)


if __name__ == "__main__":
    main()
