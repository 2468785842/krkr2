"""Check that `--renderer` is rejected before opening a window.

t5 之后渲染后端只有 GPU，`--renderer` 从选项表删除；这里验证它被当作**未知
参数**拒绝（退出码 2、不进入图形启动），而不是被静默忽略。
"""

# Path bootstrap: this file lives in a subdirectory of tools/game-smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[1]
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import argparse
import hashlib
import json
from pathlib import Path
import subprocess
import tempfile
from console_io import ensure_utf8_console  # noqa: E402


def run(engine, parent, timeout):
    parent.mkdir(parents=True, exist_ok=True)
    root = Path(tempfile.mkdtemp(prefix="renderer-error-", dir=parent))
    (root / "startup.tjs").write_text("System.exit();\n", encoding="utf-8")
    command = [str(engine), "--game=" + str(root),
               "--renderer=__renderer_error_fixture__"]  # 已删除的旧选项
    result = subprocess.run(command, cwd=engine.parent, capture_output=True,
                            text=True, encoding="utf-8", errors="replace",
                            timeout=timeout)
    output = result.stdout + result.stderr
    report = {
        "engine_sha256": hashlib.sha256(engine.read_bytes()).hexdigest(),
        "command": command,
        "exit_code": result.returncode,
        "output": output,
        "passed": (result.returncode == 2 and
                   "Unknown argument: --renderer=__renderer_error_fixture__"
                   in output and
                   "gl.renderer" not in output),
    }
    (root / "report.json").write_text(
        json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(f"Renderer error evidence: {root}", flush=True)
    print(json.dumps(report, ensure_ascii=False))
    return 0 if report["passed"] else 1


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--engine", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, default=Path("out/renderer-error"))
    parser.add_argument("--timeout", type=float, default=45)
    args = parser.parse_args()
    if args.timeout <= 0:
        parser.error("--timeout must be positive")
    return run(args.engine.resolve(strict=True), args.output_dir.resolve(), args.timeout)


if __name__ == "__main__":
    raise SystemExit(main())
