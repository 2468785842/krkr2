"""Check CLI errors/help against the real runtime without creating game windows."""

# Path bootstrap: this file lives in a subdirectory of tests/smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import argparse
import importlib.util
import os
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile


def main():
    sys.dont_write_bytecode = True
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("engine", type=Path)
    options = parser.parse_args()
    engine = options.engine.resolve(strict=True)
    fixture_module = Path(__file__).resolve().parents[3] / "tools" / "xp3" / "smoke_test.py"
    spec = importlib.util.spec_from_file_location("xp3_smoke_fixture", fixture_module)
    fixture = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fixture)
    with tempfile.TemporaryDirectory(prefix="krkr2-cli-") as directory:
        root = Path(directory)
        import json
        env = dict(os.environ)
        # Exercise native storage before XP3 validation without writing to
        # the developer's normal preference directory.
        env["XDG_CONFIG_HOME"] = str(root / "config")
        invalid = root / "invalid.xp3"
        invalid.write_bytes(b"not an archive")
        no_startup = root / "without-startup.xp3"
        no_startup.write_bytes(fixture.archive(False)[0])
        cases = [
            ([], 2, "requires --game PATH"),
            (["--help"], 0, "Usage: krkr2"),
            # t5：渲染后端只有 GPU，`--renderer` 已从选项表删除（传即未知选项）。
            (["--list-settings"], 0, "memory-usage"),
            (["--renderer"], 2, "Unknown argument: --renderer"),
            (["--memory-usage=zero"], 2, "Invalid value for --memory-usage"),
            (["--renderer=vulkan"], 2, "Unknown argument: --renderer=vulkan"),
            (["--set=renderer=software"], 2, "Unknown argument: --set=renderer=software"),
            (["--game"], 2, "Too few arguments for '--game'"),
            (["--game", str(root / "missing")], 2, "not a regular file"),
            (["--game", str(root)], 2, "needs startup.tjs or data.xp3"),
            (["--game", str(invalid)], 2, "Cannot open or recognize game archive"),
            (["--game", str(no_startup)], 2, "No startup.tjs"),
            ([str(no_startup)], 2, "No startup.tjs"),
            (["--unknown"], 2, "Unknown argument: --unknown"),
            (["--game", "a", "--game", "b"], 2, "Duplicate argument --game"),
            (["--config", "future.json"], 2, "Unknown argument: --config"),
        ]
        for args, expected_code, message in cases:
            result = subprocess.run([str(engine), *args], cwd=engine.parent, env=env,
                                    capture_output=True, encoding="utf-8", errors="replace", timeout=15)
            output = result.stdout + result.stderr
            if result.returncode != expected_code or message not in output:
                raise AssertionError((args, result.returncode, output))
            if "gl.renderer" in output or "Direct game startup" in output:
                raise AssertionError("Error/help invocation entered graphical startup")
            if expected_code == 0 and (root / "config").exists():
                raise AssertionError("SDL3 help/settings invocation created a preference directory")
        info_run = subprocess.run(
            [str(engine), "--build-info"], cwd=engine.parent, env=env,
            capture_output=True, encoding="utf-8", errors="replace", timeout=15)
        try:
            build_info = json.loads(info_run.stdout)
        except json.JSONDecodeError as error:
            raise AssertionError(("--build-info must emit pure JSON",
                                  info_run.returncode, info_run.stdout,
                                  info_run.stderr)) from error
        if (info_run.returncode != 0 or info_run.stderr or
                not isinstance(build_info, dict) or not build_info):
            raise AssertionError(("invalid --build-info output", info_run.returncode,
                                  info_run.stdout, info_run.stderr))
        if any(isinstance(value, (dict, list))
               for value in build_info.values()):
            raise AssertionError(("--build-info must be a flat JSON object",
                                  build_info))
        version_run = subprocess.run(
            [str(engine), "--version"], cwd=engine.parent, env=env,
            capture_output=True, encoding="utf-8", errors="replace", timeout=15)
        if (version_run.returncode != 0 or version_run.stderr or
                version_run.stdout.strip() != str(build_info.get("version"))):
            raise AssertionError(("--version must match build info",
                                  version_run.returncode, version_run.stdout,
                                  version_run.stderr, build_info.get("version")))
        if list(root.rglob("*Preference.json")):
            raise AssertionError("CLI created a preference JSON file")
        if (root / "config").exists() and list((root / "config").rglob(".preference")):
            raise AssertionError("CLI created a .preference directory")
    # t5：GPU 设备不可用时必须明确报错、非零退出，且不创建 CPU 合成后端。
    # 用 KRKR2_GPU_FORCE_UNAVAILABLE 走与真实失败完全相同的错误路径（无头宿主，
    # 不需要窗口，确定性可复跑）。
    gpu_checks = 0
    gpu_fixture = (Path(__file__).resolve().parents[3] / "tests" / "smoke"
                   / "repros" / "fixtures" / "blend-matrix")
    if gpu_fixture.is_dir():
        env_gpu = dict(env)
        env_gpu["KRKR2_GPU_FORCE_UNAVAILABLE"] = "1"
        # F1：不要在夹具目录里直接运行——引擎会在 <game>/savedata 写
        # krkr.console.log，日志里带本机绝对路径（隐私阻断项）。拷到临时目录
        # 再跑，夹具目录保持干净（并已有 .gitignore 兜底）。
        with tempfile.TemporaryDirectory(prefix="krkr2-cli-gpu-") as gpu_dir:
            gpu_copy = Path(gpu_dir) / "blend-matrix"
            shutil.copytree(gpu_fixture, gpu_copy,
                            ignore=shutil.ignore_patterns("savedata"))
            result = subprocess.run(
                [str(engine), "--headless", "--game", str(gpu_copy),
                 "--frames", "1"],
                cwd=engine.parent, env=env_gpu, capture_output=True,
                encoding="utf-8", errors="replace", timeout=120)
        output = result.stdout + result.stderr
        if result.returncode == 0:
            raise AssertionError(("GPU unavailable must exit non-zero",
                                  result.returncode, output[-800:]))
        if "GPU renderer unavailable" not in output:
            raise AssertionError(("missing GPU unavailable message", output[-800:]))
        if "CPU composition is not available" not in output:
            raise AssertionError(("CPU composition fallback must be refused",
                                  output[-800:]))
        if (gpu_fixture / "savedata").exists():
            raise AssertionError(("fixture directory was polluted by savedata",
                                  str(gpu_fixture / "savedata")))
        gpu_checks = 1
    print(f"{len(cases)} runtime CLI help/error checks passed; "
          f"GPU-unavailable checks: {gpu_checks}")


if __name__ == "__main__":
    main()
