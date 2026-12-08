#!/usr/bin/env python3
"""Recover real file names for the protected-Yuzu XP3 variant from the archive itself.

The protected archives in this title store md5-of-name in the standard `File`/`info`
name field, which is why a plain XP3 reader can list entries but not address them by
name.  The same index carries a *parallel* `eliF` chunk immediately before each
`File` chunk; that chunk holds the original name:

    eliF chunk body (12-byte chunk header already stripped by the caller):
        +0  u32   file hash, byte-identical to the `adlr` sub-chunk of the paired `File`
        +4  u16   name length in **UTF-16 code units** (not bytes)
        +6  ...   name, UTF-16LE, no terminator

Pairing is verified per record: `eliF.hash == File.adlr` and
`md5(fold(name)) == File.info.name`, where

    fold(name) = ASCII-only lower-case (A-Z -> a-z), '\\' -> '/'

ASCII-only matters: TJS's tTJSString::ToLowerCase-style folding used by this
loader does not fold full-width forms, so `Ａ` (U+FF21) stays as-is while `A`
becomes `a`.  The md5 is over the UTF-16LE bytes of the folded name.

No game files are modified; nothing is extracted here.  Use --json to get a
machine-readable table that an unpacker can consume.

Usage:
    python tools/reference-exe/xp3names.py --game-root <GAME_ROOT>
    python tools/reference-exe/xp3names.py --game-root <GAME_ROOT> \
        --json out/xp3names --tsv
    python tools/reference-exe/xp3names.py --archive <path/to/data.xp3> --list

Exit code 0 when every record in every archive verified; 3 when at least one
record failed verification (details still printed); 2 on an unreadable archive.
"""

from __future__ import annotations

import argparse
import hashlib
import json
import struct
import sys
import zlib
from pathlib import Path

# Chunk tags live as little-endian u32 ASCII.  The variant stores some of them
# with the bytes reversed; both spellings are accepted.
TAG_FILE = b"File"
TAG_FILE_REV = b"eliF"
TAG_INFO = b"info"
TAG_SEGM = b"segm"
TAG_ADLR = b"adlr"

INDEX_ENCODE_MASK = 0x07
INDEX_ENCODE_ZLIB = 0x01
INDEX_CONTINUE = 0x80

SEGM_ENCODE_MASK = 0x07
SEGM_ENCODE_ZLIB = 0x01

DEFAULT_ARCHIVES = (
    "data", "emote", "emotewin", "emotewin_low", "evimage", "voice", "adultsonly",
)


def fold_name(name: str) -> str:
    """Normalize exactly the way the game's index hasher does."""
    out = []
    for ch in name:
        cp = ord(ch)
        if 0x41 <= cp <= 0x5A:  # ASCII 'A'..'Z'
            out.append(chr(cp + 0x20))
        elif ch == "\\":
            out.append("/")
        else:
            out.append(ch)
    return "".join(out)


def hash_name(name: str) -> str:
    return hashlib.md5(fold_name(name).encode("utf-16le")).hexdigest()


def read_index(archive: Path) -> bytes:
    """Return the concatenated, decompressed index data of one archive.

    The variant header puts a decoy u64 at offset 11 that points at an empty
    (size 0, CONTINUE) index block; after reading it the stream sits at offset
    32, where the real index offset lives.  Reading linearly from 11 therefore
    walks the CONTINUE chain correctly and needs no special casing.
    """
    with open(archive, "rb") as f:
        f.seek(32)
        raw = f.read(4)
        if len(raw) != 4:
            raise ValueError(f"{archive}: truncated archive header")
        index_ofs = struct.unpack("<I", raw)[0]
        f.seek(index_ofs)
        data = bytearray()
        while True:
            head = f.read(17)
            if len(head) != 17:
                raise ValueError(f"{archive}: truncated index block")
            flag = head[0]
            comp_size, raw_size = struct.unpack_from("<qq", head, 1)
            if comp_size < 0:
                raise ValueError(f"{archive}: negative compressed size {comp_size}")
            blob = f.read(comp_size)
            if len(blob) != comp_size:
                raise ValueError(f"{archive}: truncated index payload")
            if (flag & INDEX_ENCODE_MASK) == INDEX_ENCODE_ZLIB:
                blob = zlib.decompress(blob)
            elif (flag & INDEX_ENCODE_MASK) != 0:
                raise ValueError(f"{archive}: unknown index encode method {flag:#x}")
            if raw_size >= 0 and len(blob) != raw_size:
                raise ValueError(
                    f"{archive}: index size mismatch (got {len(blob)}, want {raw_size})"
                )
            data += blob
            if not (flag & INDEX_CONTINUE):
                break
    return bytes(data)


def _subchunks(body: bytes):
    pos = 0
    while pos + 12 <= len(body):
        tag = body[pos : pos + 4]
        size = struct.unpack_from("<Q", body, pos + 4)[0]
        yield tag, body[pos + 12 : pos + 12 + size]
        pos += 12 + size


def parse_records(index: bytes) -> tuple[list[dict], list[dict]]:
    """Split the index into parallel name records and file records."""
    names: list[dict] = []
    files: list[dict] = []
    pos = 0
    while pos + 12 <= len(index):
        tag = index[pos : pos + 4]
        size = struct.unpack_from("<Q", index, pos + 4)[0]
        body = index[pos + 12 : pos + 12 + size]
        if tag == TAG_FILE_REV:
            if size >= 6:
                file_hash = struct.unpack_from("<I", body, 0)[0]
                unit_len = struct.unpack_from("<H", body, 4)[0]
                names.append({
                    "hash": file_hash,
                    "name": body[6 : 6 + unit_len * 2].decode("utf-16le", "replace"),
                })
        elif tag == TAG_FILE:
            info = segm = None
            adlr = None
            for sub_tag, sub_body in _subchunks(body):
                if sub_tag == TAG_INFO:
                    info = sub_body
                elif sub_tag == TAG_ADLR and len(sub_body) >= 4:
                    adlr = struct.unpack_from("<I", sub_body, 0)[0]
                elif sub_tag == TAG_SEGM:
                    segm = sub_body
            if info is None or len(info) < 22:
                pos += 12 + size
                continue
            flags = struct.unpack_from("<I", info, 0)[0]
            org_size, arc_size = struct.unpack_from("<qq", info, 4)
            unit_len = struct.unpack_from("<h", info, 20)[0]
            segments = []
            if segm:
                for i in range(len(segm) // 28):
                    seg_flags, start, org, arc = struct.unpack_from("<Iqqq", segm, i * 28)
                    segments.append({
                        "flags": seg_flags,
                        "start": start,
                        "orgSize": org,
                        "arcSize": arc,
                    })
            files.append({
                "md5Name": info[22 : 22 + max(0, unit_len) * 2].decode("utf-16le", "replace"),
                "adlr": adlr,
                "flags": flags,
                "orgSize": org_size,
                "arcSize": arc_size,
                "segments": segments,
            })
        pos += 12 + size
    return names, files


def pair(names: list[dict], files: list[dict]) -> list[dict]:
    """Zip the two parallel record lists and verify each pairing independently."""
    out = []
    for name_rec, file_rec in zip(names, files):
        verified = (
            name_rec["hash"] == file_rec["adlr"]
            and hash_name(name_rec["name"]) == file_rec["md5Name"]
        )
        out.append({
            "realName": name_rec["name"],
            "md5Name": file_rec["md5Name"],
            "adlr": file_rec["adlr"],
            "hashField": name_rec["hash"],
            "flags": file_rec["flags"],
            "orgSize": file_rec["orgSize"],
            "arcSize": file_rec["arcSize"],
            "segments": file_rec["segments"],
            "protected": bool(file_rec["flags"] & 0x80000000),
            "verified": verified,
        })
    return out


def analyze(archive: Path) -> dict:
    index = read_index(archive)
    names, files = parse_records(index)
    entries = pair(names, files)
    return {
        "archive": archive.stem,
        "path": str(archive),
        "indexBytes": len(index),
        "nameRecords": len(names),
        "fileRecords": len(files),
        "verified": sum(1 for e in entries if e["verified"]),
        "entries": entries,
    }


def archive_paths(game_root: Path, wanted: list[str] | None) -> list[Path]:
    if wanted:
        out = []
        for item in wanted:
            p = Path(item)
            out.append(p if p.is_file() else game_root / (item if item.endswith(".xp3") else item + ".xp3"))
        return [p for p in out if p.is_file()]
    return [game_root / (name + ".xp3") for name in DEFAULT_ARCHIVES
            if (game_root / (name + ".xp3")).is_file()]


def main() -> int:
    ap = argparse.ArgumentParser(description=__doc__,
                                 formatter_class=argparse.RawDescriptionHelpFormatter)
    src = ap.add_mutually_exclusive_group(required=True)
    src.add_argument("--game-root", help="directory holding the .xp3 archives (read-only)")
    src.add_argument("--archive", action="append", default=None,
                     help="a single .xp3 file; repeatable")
    ap.add_argument("--json", default=None, metavar="DIR",
                    help="write one <archive>.names.json per archive into DIR")
    ap.add_argument("--tsv", action="store_true", help="also print a md5<TAB>name table")
    ap.add_argument("--list", action="store_true", help="print one real name per line")
    ap.add_argument("--max-print", type=int, default=0,
                    help="limit --list/--tsv output (0 = all)")
    args = ap.parse_args()

    if args.archive:
        archives = [Path(p) for p in args.archive]
    else:
        game_root = Path(args.game_root)
        if not game_root.is_dir():
            sys.exit(f"not a directory: {game_root}")
        archives = archive_paths(game_root, None)
        if not archives:
            sys.exit(f"no known .xp3 archives under {game_root}")

    out_dir = Path(args.json) if args.json else None
    if out_dir:
        out_dir.mkdir(parents=True, exist_ok=True)

    failed = 0
    summary = {}
    for archive in archives:
        try:
            result = analyze(archive)
        except (OSError, ValueError, zlib.error) as exc:
            print(f"[error] {archive}: {exc}", file=sys.stderr)
            return 2
        bad = result["fileRecords"] - result["verified"]
        failed += bad
        pct = (100.0 * result["verified"] / result["fileRecords"]) if result["fileRecords"] else 0.0
        print(f"{result['archive']:14s} records={result['fileRecords']:5d} "
              f"verified={result['verified']:5d} ({pct:6.2f}%) index={result['indexBytes']}B")
        if out_dir:
            (out_dir / f"{result['archive']}.names.json").write_text(
                json.dumps(result, ensure_ascii=False, indent=1), encoding="utf-8")
        summary[result["archive"]] = {
            "records": result["fileRecords"],
            "verified": result["verified"],
        }
        if args.list or args.tsv:
            rows = result["entries"]
            if args.max_print:
                rows = rows[: args.max_print]
            for entry in rows:
                if args.tsv:
                    print(f"{entry['md5Name']}\t{entry['realName']}")
                else:
                    print(entry["realName"])

    if out_dir:
        (out_dir / "summary.json").write_text(
            json.dumps(summary, ensure_ascii=False, indent=2), encoding="utf-8")

    total = sum(v["records"] for v in summary.values())
    good = sum(v["verified"] for v in summary.values())
    if total:
        print(f"\ntotal {good}/{total} verified "
              f"({100.0 * good / total:.2f}%) across {len(summary)} archive(s)")
    if failed:
        print(f"{failed} record(s) failed verification", file=sys.stderr)
        return 3
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
