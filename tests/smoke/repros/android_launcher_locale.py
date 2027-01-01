"""在英文系统、竖屏的独立测试安装上验证应用内语言切换。"""

import argparse
from collections import Counter
from pathlib import Path
import re
import subprocess
import sys
import time
import xml.etree.ElementTree as ET

sys.path.insert(0, str(Path(__file__).resolve().parents[1] / "core"))
from console_io import ensure_utf8_console  # noqa: E402


def main():
    ensure_utf8_console()
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--serial", required=True)
    parser.add_argument("--package", default="org.github.krkr2")
    args = parser.parse_args()
    if not re.fullmatch(r"[a-zA-Z0-9_.]+", args.package):
        parser.error("invalid package name")
    component = args.package + "/org.github.krkr2.LauncherActivity"

    def adb(*command):
        return subprocess.check_output(
            ["adb", "-s", args.serial, *command], timeout=30
        ).decode("utf-8", errors="replace")

    def activity():
        for line in adb("shell", "dumpsys", "activity", "top").splitlines():
            if line.strip().startswith("ACTIVITY " + component + " "):
                return line.split()[2:4]  # Activity identity and PID
        raise AssertionError("LauncherActivity not found")

    def wait_for(*labels):
        expected = Counter(labels)
        deadline = time.monotonic() + 15
        actual = Counter()
        while time.monotonic() < deadline:
            xml = adb("exec-out", "uiautomator", "dump", "/dev/tty")
            if "<hierarchy" not in xml or "</hierarchy>" not in xml:
                time.sleep(0.25)
                continue
            root = ET.fromstring(xml[xml.index("<hierarchy"):xml.index("</hierarchy>") + len("</hierarchy>")])
            nodes = [n for n in root.iter("node") if n.get("package") == args.package]
            actual = Counter(n.get("text") for n in nodes)
            if actual["File access required"] and actual["Cancel"]:
                tap(nodes, "Cancel")
            elif expected <= actual:
                return nodes
        raise AssertionError(f"Missing labels: {expected - actual}")

    def tap(nodes, label):
        node = next(n for n in nodes if n.get("text") == label)
        x, y, right, bottom = map(int, re.findall(r"-?\d+", node.get("bounds")))
        adb("shell", "input", "tap", str((x + right) // 2), str((y + bottom) // 2))

    adb("shell", "am", "start", "-W", "-n", component)
    tap(wait_for("Settings", "Library"), "Settings")
    original = activity()
    current = "App language"
    for choice, language, title, scan, display, library, favorites in [
        ("简体中文", "应用语言", "设置", "扫描路径", "画面与显示", "游戏库", "收藏"),
        ("日本語", "アプリの言語", "設定", "スキャン先", "画面表示", "ライブラリ", "お気に入り"),
        ("システムに従う", "App language", "Settings", "Scan paths", "Display", "Library", "Favorites"),
    ]:
        tap(wait_for(current), current)
        tap(wait_for(choice, "English"), choice)
        # Both the toolbar title and the selected navigation item must update.
        wait_for(language, title, title, scan, display, library, favorites)
        if activity() != original:
            raise AssertionError(f"LauncherActivity recreated after selecting {choice}")
        print(f"OK: {choice}")
        current = language


if __name__ == "__main__":
    main()
