"""控制台编码：脚本要能在 Windows 的 cp1252 控制台上安全打印中文。

Windows 的 stdout 默认按 ANSI 代码页编码，`print("通过：…")` 会抛
`UnicodeEncodeError: 'charmap' codec can't encode ...`。共享 helper 在入口处把
stdout/stderr 重配成 UTF-8 + errors="replace"。

这里用子进程 + `PYTHONIOENCODING=cp1252` 复现 Windows 的编码环境（不改系统设置），
并静态检查 CI 面上的入口脚本都接上了 helper。
"""

# Path bootstrap: this file lives in a subdirectory of tools.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tools"
for _sub in ("game-smoke/core", "trace"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)

import ast
import os
import subprocess
import sys
import unittest
from pathlib import Path

TOOLS = _pathlib.Path(__file__).resolve().parents[3] / "tools"
CHINESE = "通过：CLIP_LEFT=… 与参考行逐像素一致（0 差）"
# reference-exe 是 Windows 侧人工调试工具，不进 ctest/CI，因此不在守卫范围内。
GUARD_DIRS = ("game-smoke", "trace")


class Result:
    """子进程结果：按 UTF-8 解码、失败则替换（子进程可能按 cp1252 输出）。"""

    def __init__(self, completed):
        self.returncode = completed.returncode
        self.stdout = completed.stdout.decode("utf-8", "replace")
        self.stderr = completed.stderr.decode("utf-8", "replace")


def run(code, env_value="cp1252"):
    env = {**os.environ, "PYTHONIOENCODING": env_value}
    return Result(subprocess.run([sys.executable, "-c", code],
                                 capture_output=True, env=env))


class ConsoleIoTest(unittest.TestCase):
    """cp1252 控制台的复现与修复证明（不依赖 Windows 机器）。"""

    def test_cp1252_really_breaks_chinese_without_the_helper(self):
        # 对照组：没有 helper 时确实抛 UnicodeEncodeError，说明模拟有效。
        result = run(f"print({CHINESE!r})")
        self.assertNotEqual(result.returncode, 0)
        self.assertIn("UnicodeEncodeError", result.stderr)

    def test_helper_makes_chinese_printable(self):
        code = (
            f"import sys; sys.path.insert(0, {str(TOOLS / 'game-smoke' / 'core')!r})\n"
            "from console_io import ensure_utf8_console\n"
            "ensure_utf8_console()\n"
            f"print({CHINESE!r})\n"
        )
        result = run(code)
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertNotIn("UnicodeEncodeError", result.stderr)
        self.assertIn("通过", result.stdout)

    def test_helper_is_harmless_on_utf8_streams(self):
        env = {**os.environ, "PYTHONIOENCODING": "utf-8"}
        code = (
            f"import sys; sys.path.insert(0, {str(TOOLS / 'game-smoke' / 'core')!r})\n"
            "from console_io import ensure_utf8_console\n"
            "ensure_utf8_console()\n"
            f"print({CHINESE!r})\n"
        )
        result = Result(subprocess.run([sys.executable, "-c", code],
                                       capture_output=True, env=env))
        self.assertEqual(result.returncode, 0, result.stderr)
        self.assertIn("通过", result.stdout)


class ScriptWiringTest(unittest.TestCase):
    """CI 面上的入口脚本：凡是有非 ASCII 帮助/输出的，都必须接上 helper。"""

    def entry_scripts(self):
        # 顶层 tools/*.py（fetch-docs、gen-api-docs 等）不在子目录里，单独枚举。
        for name in GUARD_DIRS:
            yield from self._entry_scripts_under(TOOLS / name)
        for path in sorted(TOOLS.glob("*.py")):
            yield from self._entry_scripts_under(path)

    @staticmethod
    def _entry_scripts_under(base):
        paths = [base] if base.is_file() else sorted(base.rglob("*.py"))
        for path in paths:
            text = path.read_text(encoding="utf-8")
            if "__main__" not in text:
                continue
            try:
                tree = ast.parse(text)
            except SyntaxError:
                continue
            yield path, text, tree

    @staticmethod
    def has_non_ascii_output(tree):
        doc = ast.get_docstring(tree) or ""
        if any(ord(char) > 127 for char in doc):
            return True
        for node in ast.walk(tree):
            if not isinstance(node, ast.Call):
                continue
            name = getattr(node.func, "id", None) or getattr(node.func,
                                                             "attr", None)
            if name not in ("print", "write"):
                continue
            for arg in node.args:
                if isinstance(arg, ast.Constant) and isinstance(arg.value, str) \
                        and any(ord(char) > 127 for char in arg.value):
                    return True
        return False

    def test_every_chinese_printing_script_wires_the_helper(self):
        unwired = []
        for path, text, tree in self.entry_scripts():
            if not self.has_non_ascii_output(tree):
                continue
            if "ensure_utf8_console" not in text:
                unwired.append(str(path.relative_to(TOOLS.parent)))
        self.assertEqual(unwired, [],
                         "这些脚本会在 cp1252 控制台上抛 UnicodeEncodeError："
                         f"{unwired}")


if __name__ == "__main__":
    unittest.main()
