#!/usr/bin/env python3
"""Build a hardlinked working copy of an installed game for reference-exe runs.

The original installation is read-only for every tool in this directory, and
emoteplayer writes only under `savedata/`. Linking each archive keeps the copy
cheap (no 1.5 GB duplication) while still letting the engine write its own
savedata and log files.

    python tools/reference-exe/frida/emote_copy.py \
        --source "D:\\games\\<GAME>" --dest out/refgame/<GAME>

`--source` is the directory that contains the entry exe (and `plugin/`).
Existing files in `--dest` are left alone, so re-running only fills gaps.
"""
from __future__ import annotations

import argparse
import os
import shutil
import sys
from pathlib import Path


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("--source", required=True, help="installed game directory")
    ap.add_argument("--dest", required=True, help="working copy to create")
    args = ap.parse_args()

    src = Path(args.source).resolve()
    dst = Path(args.dest).resolve()
    if not src.is_dir():
        sys.exit(f"source not found: {src}")
    dst.mkdir(parents=True, exist_ok=True)

    linked = copied = 0
    for entry in sorted(src.iterdir()):
        target = dst / entry.name
        if target.exists():
            continue
        if entry.is_dir():
            shutil.copytree(entry, target)
            copied += 1
            continue
        try:
            os.link(entry, target)
            linked += 1
        except OSError:
            shutil.copy2(entry, target)
            copied += 1

    print(f"linked={linked} copied={copied} dest={dst}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
