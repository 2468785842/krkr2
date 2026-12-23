#!/usr/bin/env python3
"""Run one scene twice on the GPU backend and compare captured window/reference frames (t9: GPU-only).

The host reads these capture variables (`cpp/core/host/sdl3/SdlHost.cpp`):

    KRKR2_CAPTURE=<path>            window frame, BMP at the window pixel size
    KRKR2_CAPTURE_REFERENCE=<path>  engine software frame at the layer size
    KRKR2_CAPTURE_SIZE=WxH          window pixel size requested before the capture
    KRKR2_CAPTURE_FRAMES=N          capture after N pumped frames
    KRKR2_AUTOKEY=return|space      synthetic key press half-way to the capture
    KRKR2_AUTOCLICK=X,Y             synthetic click instead of a key

Stitching those by hand is error prone: the runs must use the same size, frame
number and synthetic input, `KRKR2_CAPTURE` also enables the virtual clock, and
the windowed host does not exit after the capture. This tool runs the pair,
kills each process once both files stop growing, and then applies the two
parity gates documented in `docs/guides/game-testing.md`:

    reference  engine frames at layer size (independent of presentation): C1
               max_delta <= --reference-max-delta and no pixel over the count
               threshold.
    window     presented window frames: C2, which allows sub-pixel sampling on
               edges: max_delta <= --window-max-delta and the ratio of pixels
               over --count-threshold <= --window-max-ratio.

    python3 tools/trace/window_parity.py --engine out/macos/debug/bin/krkr2/krkr2.app/Contents/MacOS/krkr2 \\
        --game tests/smoke/repros/fixtures/blend-matrix \\
        --output-dir out/window-parity/blend-matrix --frames 30

Both runs use the same GPU backend (t9: GPU-only, no --renderer); the two runs'
frames of each kind are compared, and the report (`window-parity-report.json`)
keeps the two groups separate: windowed frames are at window pixel size (on a
Retina display that is twice the logical size) while reference frames are at
layer size.

`--repeat N` runs each side N times and additionally requires the same GPU
backend to produce identical frames (max_delta 0), which is the precondition
for any repeatability number to mean anything.

`KRKR2_AUTOKEY`/`KRKR2_AUTOCLICK` are dropped by the host while the window is not
focused (`SetFocused(0)` makes `GetWindowActive()` false, so key/button handling
returns early), so a run that "advances the game" with synthetic input can end up
capturing the startup screen on both runs and still pass. When `--key`/
`--click` is given this tool therefore also runs the same scene without that
input and compares the window frames: identical frames mean the input had no
measurable effect and the run is reported as a failure (`input_effect` in the
report). Use `--no-input-check` only when you know the scene ignores input.

Exit codes: 0 both gates passed, 1 at least one gate failed, 2 usage error or a
run that never produced its captures (no display, wrong game path, ...).

Scene hygiene: when `--game` points at a fixture directory (`.../fixtures/<name>`),
every run gets its own copy under `<output-dir>/scene-<label>` and the engine runs
that copy. Fixtures write runtime artifacts into the project directory
(`System.exePath` is the project dir in KrKr2), so running the fixture in place
dropped `rule.bmp` / `interaction-events.txt` into the repository tree. Real game
directories and XP3 files are never copied (`--copy-scene=always` forces a copy,
`--copy-scene=never` disables it). After the runs the tool compares
`git status --porcelain --untracked-files=all` before/after and fails when new
untracked paths appeared.
"""
import argparse
import hashlib
import json
import os
import shutil
import signal
import subprocess
import sys
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parents[2] / "tests" / "smoke" / "core"))
import pixel_diff  # noqa: E402
from console_io import ensure_utf8_console  # noqa: E402

from bmp_image import _read_bmp  # noqa: E402

# Environment variables the host reads for capture mode. They are cleared from
# the inherited environment so a stale value cannot leak into a run.
HOST_CAPTURE_VARS = (
    "KRKR2_CAPTURE",
    "KRKR2_CAPTURE_REFERENCE",
    "KRKR2_CAPTURE_SIZE",
    "KRKR2_CAPTURE_FRAMES",
    "KRKR2_AUTOKEY",
    "KRKR2_AUTOCLICK",
)
DEFAULT_SIZE = None  # keep the size the scene asks for
DEFAULT_FRAMES = 30
DEFAULT_TIMEOUT = 180.0
SETTLE_SECONDS = 0.3


class RunError(Exception):
    """A backend run did not produce usable captures."""


# 夹具把运行时产物写到项目目录：`System.exePath` 在 KrKr2 里等于项目目录
# （`TVPGetAppPath()` 取的是 `TVPProjectDir`，不是 exe 目录），所以直接拿夹具目录
# 跑会把 `rule.bmp` / `interaction-events.txt` 之类丢进仓库树。驱动脚本（repros/*.py）
# 都是先 copytree 到工作目录再跑；这个工具照做，污染就从机制上消失。
FIXTURE_PARENT = "fixtures"
SCENE_IGNORE = ("savedata",)


def is_fixture_dir(game):
    """目录是否位于 `fixtures/` 下（真实游戏目录不复制：体量大且不写项目目录）。"""
    path = Path(game)
    return path.is_dir() and FIXTURE_PARENT in path.resolve().parts


def copy_scene(game, destination):
    """把夹具目录复制到 per-run 目录，跳过运行时目录（savedata/）。"""
    destination = Path(destination)
    if destination.exists():
        shutil.rmtree(destination)
    shutil.copytree(game, destination,
                    ignore=shutil.ignore_patterns(*SCENE_IGNORE))
    return destination


def repo_untracked():
    """仓库树里未跟踪文件的集合；git 不可用时返回 None（只告警）。"""
    root = Path(__file__).resolve().parents[2]
    try:
        completed = subprocess.run(
            ["git", "-C", str(root), "status", "--porcelain",
             "--untracked-files=all"],
            capture_output=True, text=True, encoding="utf-8",
            errors="replace", check=True)
    except (OSError, subprocess.CalledProcessError):
        return None
    return {line[3:] for line in completed.stdout.splitlines()
            if line.startswith("?? ")}


def capture_environment(backend, output_dir, frames, size=None, key=None,
                        click=None, extra=None):
    """Environment overrides for one capture run.

    `extra` (a list of KEY=VALUE strings) is applied last so a caller can add
    engine-side measurement switches for both runs.
    """
    output_dir = Path(output_dir).resolve()
    env = {
        "KRKR2_CAPTURE": str(output_dir / f"{backend}-window.bmp"),
        "KRKR2_CAPTURE_REFERENCE": str(output_dir / f"{backend}-reference.bmp"),
        "KRKR2_CAPTURE_FRAMES": str(frames),
    }
    if size:
        env["KRKR2_CAPTURE_SIZE"] = size
    if key:
        env["KRKR2_AUTOKEY"] = key
    if click:
        env["KRKR2_AUTOCLICK"] = click
    for item in extra or ():
        name, _, value = item.partition("=")
        env[name] = value
    return env


def engine_argv(engine):
    """把 engine 参数展开成 argv 前缀。

    允许两种写法：单个可执行文件路径，或"解释器 + 脚本"这样的序列
    （`[sys.executable, "fake-engine.py"]`）。后者让假引擎在 Windows 上也能跑：
    POSIX 的 shebang 与可执行位在 Windows 上不生效，`CreateProcess` 直接
    `Popen(["x.py", ...])` 会报 WinError 193（不是有效的 Win32 程序）。
    """
    if isinstance(engine, (list, tuple)):
        if not engine:
            raise ValueError("engine argv prefix is empty")
        return [str(part) for part in engine]
    return [str(engine)]


def build_command(engine, game, engine_args=()):
    """Command line for one run.

    t9：GPU 是唯一渲染后端，不再有 `--renderer` 选项（传了会被当成未知参数
    拒绝），所以这里只拼游戏路径与额外参数。
    """
    command = engine_argv(engine) + ["--game", str(game)]
    command.extend(engine_args)
    return command


def evaluate(comparison, max_delta, max_ratio):
    """Apply one gate to a pixel_diff.compare() result."""
    if "error" in comparison:
        return {"passed": False, "reason": comparison["error"],
                "max_delta": None, "ratio": None, "over_threshold": None,
                "total": None, "bbox": None}
    passed = (comparison["max_delta"] <= max_delta
              and comparison["ratio"] <= max_ratio)
    reason = None
    if comparison["max_delta"] > max_delta:
        reason = (f"max_delta {comparison['max_delta']} > {max_delta}")
    elif comparison["ratio"] > max_ratio:
        reason = (f"ratio {comparison['ratio']:.6f} > {max_ratio}")
    return {
        "passed": passed,
        "reason": reason,
        "max_delta": comparison["max_delta"],
        "over_threshold": comparison["over_threshold"],
        "total": comparison["total"],
        "ratio": comparison["ratio"],
        "bbox": comparison["bbox"],
    }


def tail(path, lines=12):
    try:
        text = Path(path).read_text(encoding="utf-8",
                                    errors="replace").splitlines()
    except OSError:
        return []
    return text[-lines:]


def wait_for_captures(process, paths, deadline, settle=SETTLE_SECONDS,
                      poll=0.1):
    """Block until every path exists and stopped growing, or the run dies."""
    sizes = {path: -1 for path in paths}
    stable_since = None
    while time.monotonic() < deadline:
        if process.poll() is not None and stable_since is None:
            # The process may exit right after writing the files.
            if not all(Path(path).is_file() for path in paths):
                raise RunError(
                    f"engine exited with {process.returncode} before "
                    f"writing {', '.join(Path(p).name for p in paths)}")
        current = {}
        for path in paths:
            file = Path(path)
            current[path] = file.stat().st_size if file.is_file() else -1
        complete = all(size > 0 for size in current.values())
        if complete and current == sizes:
            if stable_since is None:
                stable_since = time.monotonic()
            elif time.monotonic() - stable_since >= settle:
                return
        else:
            stable_since = None
            sizes = current
        time.sleep(poll)
    raise RunError(f"captures not ready within the deadline: "
                   f"{', '.join(Path(p).name for p in paths)}")


def terminate(process, grace=5.0):
    """Stop a windowed run; the host keeps pumping frames after the capture."""
    if process.poll() is not None:
        return process.returncode
    try:
        process.send_signal(signal.SIGTERM)
    except OSError:
        return process.poll()
    try:
        return process.wait(timeout=grace)
    except subprocess.TimeoutExpired:
        process.kill()
        return process.wait(timeout=grace)


def run_backend(engine, game, renderer, output_dir, label, frames, size=None,
                key=None, click=None, extra_env=None, engine_args=(),
                timeout=DEFAULT_TIMEOUT, copy_scene_dir=False):
    """Run one backend in capture mode and return the paths it produced.

    `copy_scene_dir` 为真时先把 `game` 复制到 `<output_dir>/scene-<label>` 再跑，
    与 repros 驱动的 copytree 一致：夹具的运行时产物因此落在输出目录里。
    """
    output_dir = Path(output_dir)
    output_dir.mkdir(parents=True, exist_ok=True)
    scene_note = None
    if copy_scene_dir:
        original = Path(game)
        game = copy_scene(original, output_dir / f"scene-{label}")
        scene_note = {"source": str(original), "copy": str(game)}
    overrides = capture_environment(label, output_dir, frames, size, key,
                                   click, extra_env)
    window = Path(overrides["KRKR2_CAPTURE"])
    reference = Path(overrides["KRKR2_CAPTURE_REFERENCE"])
    for stale in (window, reference):
        if stale.exists():
            stale.unlink()

    env = {key_: value for key_, value in os.environ.items()
           if key_ not in HOST_CAPTURE_VARS}
    env.update(overrides)
    command = build_command(engine, game, engine_args)
    log_path = output_dir / f"{label}.log"
    deadline = time.monotonic() + timeout
    with open(log_path, "w", encoding="utf-8") as log:
        process = subprocess.Popen(
            command, env=env, stdout=log, stderr=subprocess.STDOUT,
            stdin=subprocess.DEVNULL)
        try:
            wait_for_captures(process, (window, reference), deadline)
        except RunError as error:
            terminate(process)
            raise RunError(f"{label}: {error}\n  log: {log_path}\n  "
                           + "\n  ".join(tail(log_path)))
        stopped = "tool" if process.poll() is None else "self"
        exit_code = terminate(process)
    return {"label": label, "renderer": renderer, "command": command,
            "env": overrides, "window": str(window),
            "reference": str(reference), "log": str(log_path),
            "exit_code": exit_code, "stopped": stopped,
            "scene": scene_note,
            "window_size": image_size(window),
            "reference_size": image_size(reference)}


def image_size(path):
    """Pixel size of a captured BMP, or None when it is missing/unreadable."""
    try:
        _, _, width, rows, _, _, _ = _read_bmp(Path(path).read_bytes())
    except (OSError, ValueError):
        return None
    return [width, rows]


def compare_paths(left, right, count_threshold):
    """Compare two BMPs with pixel_diff's decoder and counting rule."""
    try:
        return pixel_diff.compare(str(left), str(right), count_threshold)
    except (OSError, ValueError) as error:
        return {"error": str(error)}


def describe(name, group):
    """One summary line for a comparison group."""
    size = (f"{group['left_size']} vs {group['right_size']}")
    if group["max_delta"] is None:
        numbers = group["reason"] or "no comparison"
    else:
        numbers = (f"max_delta={group['max_delta']} over="
                   f"{group['over_threshold']}/{group['total']} "
                   f"({group['ratio'] * 100:.3f}%) bbox={group['bbox']}")
    verdict = "PASS" if group["passed"] else "FAIL"
    reason = f": {group['reason']}" if group["reason"] else ""
    return f"{name:9s} {size}  {numbers}  gate {verdict}{reason}"


def input_effect_verdict(comparison):
    """合成输入是否真的改变了画面（纯判定，便于单测）。

    宿主在窗口未获焦时丢弃 KRKR2_AUTOKEY/AUTOCLICK，于是两后端都停在启动画面，
    "一致"会变成假通过。无输入基线与本轮帧完全相同 ⇒ 输入无效。
    """
    if "error" in comparison:
        return {"passed": False, "reason": f"基线比较失败：{comparison['error']}",
                "max_delta": None}
    if comparison["max_delta"] == 0:
        return {"passed": False, "max_delta": 0,
                "reason": ("合成输入没有改变画面：窗口未获焦时宿主会丢弃 "
                           "KRKR2_AUTOKEY/AUTOCLICK，两后端都停在启动画面。用 "
                           "open -n <bundle> --args … 启动并 launchctl setenv 传"
                           "环境变量，或换不依赖合成输入的夹具（RPC 驱动/启动即播放）")}
    return {"passed": True, "max_delta": comparison["max_delta"], "reason": None}


def parity_report(left, right, args):
    """Two comparison groups (reference frames and window frames)."""
    groups = {}
    for name, key, max_delta, max_ratio in (
            ("reference", "reference", args.reference_max_delta,
             args.reference_max_ratio),
            ("window", "window", args.window_max_delta,
             args.window_max_ratio)):
        result = compare_paths(left[key], right[key], args.count_threshold)
        gate = evaluate(result, max_delta, max_ratio)
        groups[name] = {
            "left": left[key],
            "right": right[key],
            "left_size": left[f"{key}_size"],
            "right_size": right[f"{key}_size"],
            "count_threshold": args.count_threshold,
            "max_delta_limit": max_delta,
            "max_ratio_limit": max_ratio,
            "max_delta": gate["max_delta"],
            "over_threshold": gate["over_threshold"],
            "total": gate["total"],
            "ratio": gate["ratio"],
            "bbox": gate["bbox"],
            "passed": gate["passed"],
            "reason": gate["reason"],
        }
    return groups


def determinism_report(left_runs, right_runs, args):
    """Same-backend repeats must produce identical frames (C1 precondition)."""
    report = {}
    for name, runs in (("left", left_runs), ("right", right_runs)):
        if len(runs) < 2:
            continue
        first = runs[0]
        report[name] = {}
        for key in ("reference", "window"):
            result = compare_paths(first[key], runs[-1][key],
                                   args.count_threshold)
            gate = evaluate(result, 0, 0.0)
            report[name][key] = {
                "first": first[key],
                "repeat": runs[-1][key],
                "max_delta": gate["max_delta"],
                "over_threshold": gate["over_threshold"],
                "total": gate["total"],
                "passed": gate["passed"],
                "reason": gate["reason"],
            }
    return report


def main(argv=None):
    ensure_utf8_console()
    parser = argparse.ArgumentParser(
        description="Run one scene twice on the GPU backend and compare "
                    "captured window and reference frames (t9: GPU-only).")
    parser.add_argument("--engine", required=True,
                        help="krkr2 executable (path, no default)")
    parser.add_argument("--game", required=True,
                        help="game directory (startup.tjs/data.xp3) or XP3")
    parser.add_argument("--output-dir", required=True,
                        help="where captures, logs and the report go")
    parser.add_argument("--size", default=DEFAULT_SIZE,
                        help="KRKR2_CAPTURE_SIZE value, e.g. 2560x1384; the "
                             "scene may resize the window afterwards")
    parser.add_argument("--frames", type=int, default=DEFAULT_FRAMES,
                        help="KRKR2_CAPTURE_FRAMES (default %d)" % DEFAULT_FRAMES)
    parser.add_argument("--key", default=None,
                        help="KRKR2_AUTOKEY, 'return' or 'space'")
    parser.add_argument("--click", default=None,
                        help="KRKR2_AUTOCLICK, 'X,Y' in window coordinates")
    parser.add_argument("--env", action="append", default=[],
                        metavar="KEY=VALUE",
                        help="extra engine-side env for both runs "
                             "(e.g. --env KRKR2_GPU_STATS=1)")
    parser.add_argument("--engine-arg", action="append", default=[],
                        help="extra engine argument, repeatable")
    parser.add_argument("--timeout", type=float, default=DEFAULT_TIMEOUT,
                        help="seconds per run to wait for the captures")
    parser.add_argument("--repeat", type=int, default=1,
                        help="runs per backend; >1 also checks determinism")
    parser.add_argument("--count-threshold", type=int, default=1,
                        help="per-channel delta counted as 'over' (default 1)")
    parser.add_argument("--reference-max-delta", type=int, default=1)
    parser.add_argument("--reference-max-ratio", type=float, default=0.0)
    parser.add_argument("--window-max-delta", type=int, default=32)
    parser.add_argument("--window-max-ratio", type=float, default=0.001)
    parser.add_argument("--no-input-check", action="store_true",
                        help="skip the no-input baseline used to prove that "
                             "--key/--click actually changed the picture "
                             "(the host drops synthetic input on unfocused "
                             "windows, which can silently pass)")
    parser.add_argument("--copy-scene", choices=("auto", "always", "never"),
                        default="auto",
                        help="复制场景到 per-run 目录再跑（auto：只对 "
                             "fixtures/ 下的夹具目录，默认）")
    parser.add_argument("--json", action="store_true",
                        help="print the report as JSON instead of a summary")
    args = parser.parse_args(argv)

    engine = Path(args.engine)
    if not engine.is_file():
        print(f"engine not found: {args.engine}", file=sys.stderr)
        return 2
    if not Path(args.game).exists():
        print(f"game not found: {args.game}", file=sys.stderr)
        return 2
    if args.repeat < 1:
        print("--repeat must be >= 1", file=sys.stderr)
        return 2
    if args.key and args.click:
        print("--key and --click are exclusive", file=sys.stderr)
        return 2

    output_dir = Path(args.output_dir)
    if output_dir.exists():
        # Drop the previous captures and logs so a failed run cannot be
        # reported with the last run's frames. Only this tool's file names are
        # touched: <label>-window.bmp, <label>-reference.bmp, <label>.log.
        for stale in (list(output_dir.glob("*-window.bmp")) +
                      list(output_dir.glob("*-reference.bmp")) +
                      list(output_dir.glob("*.log"))):
            stale.unlink()
    output_dir.mkdir(parents=True, exist_ok=True)

    report = {
        "engine": str(engine),
        "engine_sha256": sha256(engine),
        "game": str(args.game),
        "frames": args.frames,
        "size": args.size,
        "key": args.key,
        "click": args.click,
        "count_threshold": args.count_threshold,
        "host_capture_vars": list(HOST_CAPTURE_VARS),
    }
    copy_scene_dir = (args.copy_scene == "always"
                      or (args.copy_scene == "auto" and is_fixture_dir(args.game)))
    report["copy_scene"] = {
        "mode": args.copy_scene,
        "copied": copy_scene_dir,
        "reason": ("--copy-scene=always" if args.copy_scene == "always"
                   else "fixture directory" if copy_scene_dir
                   else "--copy-scene=never" if args.copy_scene == "never"
                   else "not a fixture directory"),
    }
    untracked_before = repo_untracked()
    runs = {}
    groups = {}
    try:
        # t9：两侧都跑同一个 GPU 后端（无 --renderer），对比因此是 GPU 重复
        # 确定性门限；reference/window 的 golden 阈值仍然生效。
        for side in ("left", "right"):
            runs[side] = []
            for attempt in range(args.repeat):
                label = side if attempt == 0 else f"{side}-{attempt + 1}"
                runs[side].append(run_backend(
                    engine, args.game, None, output_dir, label,
                    args.frames, args.size, args.key, args.click, args.env,
                    args.engine_arg, args.timeout,
                    copy_scene_dir=copy_scene_dir))
    except RunError as error:
        report["error"] = str(error)
        report["runs"] = {side: [run_entry(run) for run in runs[side]]
                          for side in runs}
        write_report(output_dir, report)
        print(f"FAIL: {error}", file=sys.stderr)
        return 2

    left, right = runs["left"][0], runs["right"][0]
    groups = parity_report(left, right, args)

    # 合成输入在未获焦的窗口上是空操作（宿主 SetFocused(0) 后 HandleKey/Button
    # 直接返回）；那样两侧都停在启动画面，"一致"就变成假通过。这里跑一份
    # 无输入基线，帧完全相同即判定输入没有生效。
    input_effect = None
    if (args.key or args.click) and not args.no_input_check:
        baseline = run_backend(
            engine, args.game, None, output_dir,
            "baseline-no-input", args.frames, args.size, None, None,
            args.env, args.engine_arg, args.timeout,
            copy_scene_dir=copy_scene_dir)
        result = compare_paths(baseline["window"], left["window"],
                               args.count_threshold)
        input_effect = input_effect_verdict(result)
        input_effect.update({"baseline": baseline["window"],
                             "left": left["window"]})
        runs["baseline"] = [baseline]
    determinism = determinism_report(runs["left"], runs["right"], args)
    report["runs"] = {
        "left": [run_entry(run) for run in runs["left"]],
        "right": [run_entry(run) for run in runs["right"]],
    }
    report["groups"] = groups
    report["determinism"] = determinism
    if input_effect is not None:
        report["input_effect"] = input_effect
    passed = all(group["passed"] for group in groups.values())
    if input_effect is not None and not input_effect["passed"]:
        passed = False
    if determinism:
        passed = passed and all(
            check["passed"]
            for side in determinism.values() for check in side.values())

    # 夹具产物卫生：跑完仓库树不能多出未跟踪文件。复制场景是第一道防线，这里是断言。
    if untracked_before is None:
        report["repo_untracked_added"] = None
        report["repo_untracked_note"] = "git 不可用：跳过未跟踪文件断言"
    else:
        added = sorted((repo_untracked() or set()) - untracked_before)
        report["repo_untracked_added"] = added
        if added:
            report["repo_untracked_note"] = (
                "仓库树新增未跟踪文件（夹具不该写这里）：" + ", ".join(added))
            passed = False
        else:
            report["repo_untracked_note"] = "仓库树无新增未跟踪文件"
    report["passed"] = passed
    write_report(output_dir, report)

    if args.json:
        print(json.dumps(report, indent=2, ensure_ascii=False))
    else:
        print(f"engine {report['engine']} (sha256 {report['engine_sha256'][:12]})")
        print(f"game   {report['game']}  frames={args.frames} "
              f"size={args.size or 'scene default'}")
        scene = report["copy_scene"]
        print(f"scene  复制到 per-run 目录: "
              f"{'yes' if scene['copied'] else 'no'}（{scene['reason']}）")
        for name in ("reference", "window"):
            print(describe(name, groups[name]))
        if input_effect is not None:
            verdict = "PASS" if input_effect["passed"] else "FAIL"
            print(f"input    合成输入改变画面: {verdict}"
                  + (f" —— {input_effect['reason']}"
                     if input_effect["reason"] else ""))
        for side, checks in determinism.items():
            for key, check in checks.items():
                verdict = "PASS" if check["passed"] else "FAIL"
                detail = (f"max_delta={check['max_delta']} "
                          f"over={check['over_threshold']}/{check['total']}")
                print(f"repeat-{key:9s} {side:5s} {detail}  gate {verdict}")
        print(f"repo   {report['repo_untracked_note']}")
        print(f"report {output_dir / 'window-parity-report.json'}")
        print("PASS" if passed else "FAIL")
    return 0 if passed else 1


def run_entry(run):
    """One run as it goes into the report (paths already resolved)."""
    return dict(run)


def sha256(path):
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def write_report(output_dir, report):
    path = Path(output_dir) / "window-parity-report.json"
    path.write_text(json.dumps(report, indent=2, ensure_ascii=False) + "\n",
                    encoding="utf-8")
    return path


if __name__ == "__main__":
    raise SystemExit(main())
