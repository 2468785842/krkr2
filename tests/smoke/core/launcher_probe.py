"""Synthetic, read-only launcher protocol checks. No installed games needed."""
import hashlib
import importlib.util
import json
from pathlib import Path
import struct
import subprocess
import sys
import tempfile
import zlib


def main(engine):
    sys.dont_write_bytecode = True
    source = Path(__file__).resolve().parents[3] / "tools/xp3/smoke_test.py"
    spec = importlib.util.spec_from_file_location("fixture", source)
    fixture = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(fixture)
    header = fixture.archive(False)[0][:11]
    chunk = fixture.chunk

    def packed(entries, compressed, chain=False, *, declared=None, protected=(),
               no_segments=()):
        content = bytearray()
        index = bytearray()
        for name, data in entries:
            blob = zlib.compress(data) if compressed else data
            raw, stored = (declared or {}).get(name, (len(data), len(blob)))
            flags = 0x80000000 if name in protected else 0
            info = struct.pack("<IQQH", flags, raw, stored, len(name))
            info += name.encode("utf-16-le")
            segm = b""
            if name not in no_segments:
                segm = struct.pack("<IQQQ", compressed, 19 + len(content), len(data), len(blob))
                content.extend(blob)
            adlr = struct.pack("<I", zlib.adler32(data))
            index.extend(chunk(b"File", chunk(b"info", info) + chunk(b"segm", segm)
                               + chunk(b"adlr", adlr)))
        start = 19 + len(content)
        if chain:
            content.extend(struct.pack("<BQQ", 128, 0, start + 17))
        if compressed:
            blob = zlib.compress(index)
            content.extend(struct.pack("<BQQ", 1, len(blob), len(index)) + blob)
        else:
            content.extend(struct.pack("<BQ", 0, len(index)) + index)
        return header + struct.pack("<Q", start) + content

    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory) / "合成 テスト"
        root.mkdir()

        def probe(path, *args):
            cmd = [engine, "--game", path, "--probe", *args]
            result = subprocess.run(cmd, capture_output=True, check=True, timeout=15)
            assert len(result.stdout.splitlines()) == 1, result
            row = json.loads(result.stdout)
            assert row["v"] == 1 and "Loading startup script" not in str(result.stderr)
            return row

        def batch(path):
            output = subprocess.check_output(
                [engine, "--game", path, "--probe", "--probe-images"], timeout=15)
            header, payload = output.split(b"\n", 1)
            row = json.loads(header)
            assert row == probe(path)
            images = []
            for item in row["metadata"].get("images", []):
                assert item["id"] == len(images) + 1
                size, = struct.unpack_from("<I", payload)
                assert size <= 8388608 and len(payload) >= 4 + size
                images.append(payload[4:4 + size])
                payload = payload[4 + size:]
            assert not payload
            return images

        assert probe(root)["status"] == "unknown"
        archive = root / "data.xp3"
        archive.write_bytes(fixture.archive(True)[0])
        missing_startup = probe(root)
        assert missing_startup["status"] == "unknown", missing_startup
        assert "entry_missing" in missing_startup["warnings"], missing_startup
        config = '// System.title="bad";\n;System.title="あいうえお";'
        files = [("startup.tjs", b"abc"), ("system/Config.tjs", config.encode("utf-16")),
                 ("img/title.png", b"menu"), ("img/titlebg.png", b"png sample"),
                 ("img/mainmenu.png", b"buttons"), ("cover.jpg", b"cover")]
        for compressed in (False, True):
            archive.write_bytes(packed(files, compressed, compressed))
            assert probe(root)["status"] == "unknown"
            result = probe(archive)
            assert result["status"] == "confirmed", result
            assert result["target"] == "data.xp3"
            assert result["metadata"]["title"] == "あいうえお", result
            assert result["fingerprint"]["entry_hash"] == hashlib.sha256(b"abc").hexdigest()
            encoded = b"".join(struct.pack("<I", len(n)) + n.lower().encode() +
                               struct.pack("<Q", len(data)) for n, data in sorted(files))
            assert result["fingerprint"]["index_hash"] == hashlib.sha256(encoded).hexdigest()
            image = subprocess.check_output([engine, "--game", archive, "--probe-image=1"], timeout=15)
            assert image == b"png sample"
            assert batch(archive) == [b"png sample", b"cover", b"menu", b"buttons"]

        # One unreadable compressed image must not shift subsequent IDs.
        binary = b"\x00\r\n\x1a\xff"
        data = packed([("startup.tjs", b"abc"), ("title_bg.png", b"broken"),
                       ("cover.jpg", binary)], True)
        bad = zlib.compress(b"broken")
        assert data.count(bad) == 1
        archive.write_bytes(data.replace(bad, bytes(len(bad))))
        assert batch(archive) == [b"", binary]

        archive.write_bytes(packed([("sub/startup.tjs", b""), ("cover.jpg", b"invalid")], False))
        assert probe(archive)["metadata"] == {}
        missing_image = subprocess.run(
            [engine, "--game", archive, "--probe-image=1"],
            stdout=subprocess.PIPE,
            timeout=15,
        )
        assert missing_image.returncode == 2
        assert missing_image.stdout == b""
        alternate = root.parent / "alternate-archives"
        alternate.mkdir()
        (alternate / "patch.xp3").write_bytes(packed(
            [("system/Config.tjs", config.encode("utf-16"))], True))
        (alternate / "game.xp3").write_bytes(packed(files, False))
        assert probe(alternate)["status"] == "unknown"
        selected = probe(alternate / "game.xp3")
        assert selected["status"] == "confirmed", selected
        assert selected["target"] == "game.xp3", selected
        assert selected["metadata"]["title"] == "あいうえお", selected
        startup_title = root.parent / "startup-title"
        startup_title.mkdir()
        (startup_title / "game.xp3").write_bytes(packed(
            [("startup.tjs", 'System.title = "起動タイトル";'.encode("utf-8"))],
            False))
        titled = probe(startup_title / "game.xp3")
        assert titled["status"] == "confirmed", titled
        assert titled["metadata"]["title"] == "起動タイトル", titled

        layout = "type,キャラ,layer,7,9,40,30\r\ntype,start,button,1,1,2,2".encode("utf-16")
        archive.write_bytes(packed([("startup.tjs", b""), ("ui/title.csv", layout),
                                    ("ui/title@背景%base.png", b"base"),
                                    ("ui/title@キャラ%layer.png", b"art"),
                                    ("ui/title@start%button;normal.png", b"menu")], True))
        base, art = probe(archive)["metadata"]["images"]
        assert base["group"] == art["group"] and art["offset"] == [7, 9]
        archive.write_bytes(packed([("startup.tjs", b"")] + [(f"title_bg{i}.png", bytes([i])) for i in range(9)], False))
        assert len(probe(archive)["metadata"]["images"]) == 9
        assert batch(archive) == [bytes([i]) for i in range(9)]
        assert subprocess.check_output([engine, "--game", archive, "--probe-image=9"], timeout=15) == bytes([8])
        archive.write_bytes(packed(files, True))
        embedded = root / "embedded.bin"
        embedded.write_bytes(b"MZ" + bytes(14) + packed(files, True))
        assert probe(embedded)["metadata"]["title"] == "あいうえお"
        loose = root / "startup.tjs"
        loose.write_text('var a = [1]; a.saveStruct("marker.txt");')
        before = list(root.iterdir())
        assert probe(root)["target"] == "."
        assert probe(archive)["target"] == "data.xp3"
        assert probe(root)["target"] == "."
        assert probe(root, "-startup=other.tjs")["status"] == "probable"
        assert list(root.iterdir()) == before
        assert not (root / "marker.txt").exists()
        # A decoy in a protected archive declares 753 more bytes than it stores.
        decoy = "warning.txt"
        startup = "startup.tjs"
        entries = [(decoy, b"warning"), (startup, b"abc")]
        archive.write_bytes(packed(entries, False, declared={decoy: (760, 760)}))
        mismatch = probe(archive)
        assert mismatch["status"] == "confirmed", mismatch
        assert "size_mismatch" in mismatch["warnings"], mismatch
        assert mismatch["fingerprint"]["entry_hash"] == hashlib.sha256(b"abc").hexdigest()
        archive.write_bytes(packed([(decoy, bytes(760)), (startup, b"abc")], False))
        assert mismatch["fingerprint"] == probe(archive)["fingerprint"], mismatch

        archive.write_bytes(packed(entries, True, chain=True, protected={startup},
                                   declared={decoy: (760, 760)}))
        marked = probe(archive)
        assert marked["status"] == "confirmed", marked
        assert set(marked["warnings"]) == {"unsupported_filter", "size_mismatch"}, marked
        assert "entry_hash" not in marked["fingerprint"], marked

        # A mismatched metadata asset must never be extracted or advertised.
        archive.write_bytes(packed([(startup, b"abc"), ("cover.jpg", b"img"),
                                    ("config.tjs", b"cfg")], False,
                                   declared={"cover.jpg": (4, 3), "config.tjs": (3, 4)}))
        skipped = probe(archive)
        assert skipped["status"] == "confirmed" and skipped["metadata"] == {}, skipped
        assert skipped["warnings"] == ["size_mismatch"], skipped
        assert "config_hash" not in skipped["fingerprint"], skipped

        def invalid_entry(*args):
            result = probe(archive, *args)
            assert result["status"] == "invalid", result
            assert "corrupt_index" in result["warnings"], result
            assert "xp3_entry" not in result["evidence"], result
            return result

        # An empty segment list differs from a real segment of length zero.
        for size in (0, 3):
            archive.write_bytes(packed([(startup, b"abc"[:size])], False, no_segments={startup}))
            invalid_entry()
        for sizes in [(4, 3), (3, 4), (2, 3), (3, 2)]:
            archive.write_bytes(packed(entries, False, declared={startup: sizes}))
            invalid_entry()
        archive.write_bytes(packed(entries + [("cover.jpg", b"img")], False, protected={startup},
                                   declared={startup: (4, 4)}))
        broken = invalid_entry()
        assert batch(archive) == []
        assert {"unsupported_filter", "size_mismatch"} <= set(broken["warnings"]), broken
        image = subprocess.run([engine, "--game", archive, "--probe-image=1"],
                               capture_output=True, timeout=15)
        assert image.returncode == 2 and not image.stdout, image
        for name in (startup, "other.tjs"):
            archive.write_bytes(packed([(startup, b"abc"), ("other.tjs", b"def")],
                                       False, declared={name: (4, 4)}))
            invalid_entry("-startup=Other.tjs")
        archive.write_bytes(packed(entries, False, declared={decoy: (6, 7)}))
        invalid_entry()

        for text, title in [('/* System.title="bad"; */ System.title="a\\"b";', 'a"b'),
                            ('System.title="a" + b;', None),
                            ('System.title="a"; System.title="b";', None)]:
            (root / "Config.tjs").write_text(text, encoding="utf-8")
            assert probe(root)["metadata"].get("title") == title
        for data, warning in [(packed([("../startup.tjs", b"a")], False), "unsafe_path"),
                              (packed(files, True)[:-3], "corrupt_index"),
                              (header + struct.pack("<QBQQ", 19, 128, 0, 19), "corrupt_index"),
                              (header + struct.pack("<QBQQ", 19, 1, 1, 2**32), "limit_exceeded")]:
            archive.write_bytes(data)
            assert warning in probe(archive)["warnings"]
    print("Launcher probe fixtures passed")


if __name__ == "__main__":
    main(Path(sys.argv[1]).resolve(strict=True))
