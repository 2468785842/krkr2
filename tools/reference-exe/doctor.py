#!/usr/bin/env python3
"""检查 tools/reference-exe 的前置条件，只报告不安装。

退出码 0 表示全部满足，1 表示有缺失项。检查项全部是"能否找到"，不尝试启动或修改任何东西。
"""

import json
import os
import shutil
import sys
from pathlib import Path

CHECKS = (
    ("x32dbg", ("x32dbg.exe",), "https://x64dbg.com/"),
    ("x64dbg", ("x64dbg.exe",), "https://x64dbg.com/"),
    ("Ghidra", ("analyzeHeadless", "analyzeHeadless.bat"), "https://ghidra-sre.org/"),
    ("Python 3", ("python.exe", "python3"), None),
)

OPTIONAL = (
    ("x64dbg MCP 插件", "插件目录与配置模板见 mcp/x64dbg-mcp.json"),
    ("Ghidra MCP 桥", "配置模板见 mcp/ghidra-mcp.json"),
    ("Windows 桌面控制 MCP", "配置模板见 mcp/windows-desktop-mcp.json"),
)


def find_any(names):
    for name in names:
        found = shutil.which(name)
        if found:
            return found
    return None


def main() -> int:
    missing = []
    results = []
    for label, names, url in CHECKS:
        found = find_any(names)
        results.append({"check": label, "found": found, "url": url})
        if not found:
            missing.append((label, url))

    # Ghidra 常以目录形式安装，未加入 PATH 时回退检查常见环境变量。
    ghidra_dir = os.environ.get("GHIDRA_INSTALL_DIR")
    if missing and any(label == "Ghidra" for label, _ in missing) and ghidra_dir:
        candidate = Path(ghidra_dir) / "support" / "analyzeHeadless"
        if candidate.exists():
            for item in results:
                if item["check"] == "Ghidra":
                    item["found"] = str(candidate)
                    break
            missing = [m for m in missing if m[0] != "Ghidra"]

    if "--json" in sys.argv:
        print(json.dumps({"checks": results, "missing": [m[0] for m in missing],
                          "optional": [{"check": o[0], "note": o[1]} for o in OPTIONAL]},
                         ensure_ascii=False, indent=2))
    else:
        for item in results:
            print(f"{'ok  ' if item['found'] else 'MISS'} {item['check']}"
                  f"{': ' + item['found'] if item['found'] else ''}")
        print("\n以下组件只能人工确认，见 README 的前置条件表：")
        for label, note in OPTIONAL:
            print(f"  ? {label} — {note}")
        if missing:
            print("\n缺失项：")
            for label, url in missing:
                print(f"  - {label}" + (f"  {url}" if url else ""))

    return 1 if missing else 0


if __name__ == "__main__":
    raise SystemExit(main())
