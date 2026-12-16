"""让脚本的控制台输出在任何平台都能安全打印（含中文）。

Windows 的 `sys.stdout` / `sys.stderr` 默认按 ANSI 代码页（cp1252 等）编码，直接
`print("通过：…")` 会抛 `UnicodeEncodeError: 'charmap' codec can't encode ...`。
CI 的 ctest 直接跑这些脚本，于是崩溃点不在断言里，而在成功/失败消息里。

入口处调用一次 `ensure_utf8_console()` 即可：

    from console_io import ensure_utf8_console
    ensure_utf8_console()

改成 UTF-8 的理由：Windows Terminal 与 CI 日志都按 UTF-8 解析；`errors="replace"`
只是兜底（遇到无法编码的字符也不会抛异常）。

注意：**不要**用它去改"被当作数据解析的输出格式"。像 `pixel_diff.py` 那种 stdout 被
测试断言的脚本，输出本身就是纯 ASCII，不需要也不应该改语义；本函数只动编码。
"""

import sys


def ensure_utf8_console():
    """把 stdout/stderr 切成 UTF-8 + errors="replace"；不支持时静默跳过。"""
    for stream in (sys.stdout, sys.stderr):
        try:
            stream.reconfigure(encoding="utf-8", errors="replace")
        except (AttributeError, ValueError, OSError):
            # AttributeError: 无 reconfigure 的旧 Python / 非文本流
            # ValueError: 流已关闭或不允许重配
            # OSError: 某些平台在重定向时拒绝
            pass
