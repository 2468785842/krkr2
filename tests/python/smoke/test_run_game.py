"""Unit tests for the BMP→PNG helper and the private-copy gate. No engine needed."""

# Path bootstrap: imports from tests/smoke; this file lives in tests/python/smoke.
import sys as _sys
import pathlib as _pathlib
_ROOT = _pathlib.Path(__file__).resolve().parents[3] / "tests" / "smoke"
for _sub in ("core", "repros", "drivers/win32", "drivers/x11"):
    _p = str(_ROOT / _sub)
    if _p not in _sys.path:
        _sys.path.insert(0, _p)
import os
import json
import struct
import tempfile
import unittest
from pathlib import Path

import bmp_image
import run_game
import run_steps
from frame_pixels import rgb_rows
from private_copy import check_private_copy


def write_bmp(path, width, height, rows, top_down=False):
    """写一张 32bpp BMP；rows 为自上而下的 BGRA 行。"""
    stride = width * 4
    pixels = bytearray()
    order = rows if top_down else list(reversed(rows))
    for row in order:
        pixels += row
    header = bytearray(54)
    header[0:2] = b"BM"
    struct.pack_into("<I", header, 2, 54 + len(pixels))
    struct.pack_into("<I", header, 10, 54)
    struct.pack_into("<I", header, 14, 40)
    struct.pack_into("<ii", header, 18, width, -height if top_down else height)
    struct.pack_into("<H", header, 26, 1)
    struct.pack_into("<H", header, 28, 32)
    struct.pack_into("<I", header, 34, stride * height)
    path.write_bytes(bytes(header) + bytes(pixels))


class BmpImageTest(unittest.TestCase):
    def test_bottom_up_bgra_becomes_rgba_png(self):
        with tempfile.TemporaryDirectory() as tmp:
            bmp = Path(tmp) / "frame.bmp"
            png = Path(tmp) / "frame.png"
            red_bgra = bytes([0, 0, 255, 255]) * 2
            green_bgra = bytes([0, 255, 0, 255]) * 2
            write_bmp(bmp, 2, 2, [red_bgra, green_bgra])
            self.assertEqual(bmp_image.bmp_to_png(bmp, png), (2, 2))
            rows = [row for _, _, _, row in rgb_rows(png)]
            self.assertEqual(rows[0], bytearray([255, 0, 0, 255] * 2))

    def test_top_down_rows_are_not_flipped(self):
        with tempfile.TemporaryDirectory() as tmp:
            bmp = Path(tmp) / "frame.bmp"
            png = Path(tmp) / "frame.png"
            top_bgra = bytes([0, 0, 255, 255]) * 2
            bottom_bgra = bytes([0, 255, 0, 255]) * 2
            write_bmp(bmp, 2, 2, [top_bgra, bottom_bgra], top_down=True)
            bmp_image.bmp_to_png(bmp, png)
            rows = [row for _, _, _, row in rgb_rows(png)]
            self.assertEqual(rows[1], bytearray([0, 255, 0, 255] * 2))


class PrivateCopyGateTest(unittest.TestCase):
    def test_original_install_is_refused(self):
        with tempfile.TemporaryDirectory() as tmp:
            problem = check_private_copy(Path(tmp))
            self.assertIn("smoke-manifest.json", problem)

    def test_prepared_copy_passes(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "smoke-manifest.json").write_text("{}", encoding="utf-8")
            self.assertIsNone(check_private_copy(Path(tmp)))

    def test_allow_original_flag(self):
        with tempfile.TemporaryDirectory() as tmp:
            self.assertIsNone(check_private_copy(Path(tmp), allow_original=True))


class GameRootResolutionTest(unittest.TestCase):
    """--game-root / --games-dir 优先于 $KRKR_GAMES_DIR，且不会静默退 0。"""

    entry = {"id": "demo", "game_dir": "DEMO"}

    def test_game_root_wins(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp) / "DEMO"
            root.mkdir()
            os.environ["KRKR_GAMES_DIR"] = "/nonexistent"
            try:
                resolved, problem = run_steps.resolve_game(
                    self.entry, game_root=str(root))
            finally:
                os.environ.pop("KRKR_GAMES_DIR", None)
            self.assertIsNone(problem)
            self.assertEqual(resolved, root)

    def test_games_dir_joins_game_dir(self):
        with tempfile.TemporaryDirectory() as tmp:
            (Path(tmp) / "DEMO").mkdir()
            resolved, problem = run_steps.resolve_game(self.entry, games_dir=tmp)
            self.assertIsNone(problem)
            self.assertEqual(resolved, Path(tmp) / "DEMO")

    def test_missing_argument_is_reported(self):
        os.environ.pop("KRKR_GAMES_DIR", None)
        resolved, problem = run_steps.resolve_game(self.entry)
        self.assertIsNone(resolved)
        self.assertIn("--game-root", problem)


class ArchiveGateTest(unittest.TestCase):
    """哈希不符默认停止，观测记录里保留实际值，供 --unstrict-archives 放行时入报告。"""

    payload = b"// script\n"

    def _manifest(self, digest):
        return {"id": "demo", "archives": [{"path": "startup.tjs", "sha256": digest}]}

    def test_matching_hash_has_no_problem(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "startup.tjs").write_bytes(self.payload)
            digest = run_steps.sha256(root / "startup.tjs")
            observations = run_steps.inspect_archives(root, self._manifest(digest))
            self.assertTrue(observations[0]["match"])
            self.assertIsNone(run_steps.archive_problem(observations))

    def test_mismatched_hash_is_reported_with_actual(self):
        with tempfile.TemporaryDirectory() as tmp:
            root = Path(tmp)
            (root / "startup.tjs").write_bytes(self.payload)
            observations = run_steps.inspect_archives(root, self._manifest("0" * 64))
            self.assertFalse(observations[0]["match"])
            self.assertEqual(observations[0]["actual"],
                             run_steps.sha256(root / "startup.tjs"))
            problem = run_steps.archive_problem(observations)
            self.assertIn("归档哈希不符", problem)
            self.assertIn("startup.tjs", problem)

    def test_missing_archive_is_reported(self):
        with tempfile.TemporaryDirectory() as tmp:
            observations = run_steps.inspect_archives(Path(tmp), self._manifest("0" * 64))
            self.assertIsNone(observations[0]["actual"])
            self.assertIn("缺少归档", run_steps.archive_problem(observations))


class PrepareCopyTest(unittest.TestCase):
    def test_archive_source_copies_xp3_and_patch_only(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "packed"
            source.mkdir()
            (source / "data.xp3").write_bytes(b"xp3")
            (source / "patch.tjs").write_bytes(b"// patch\n")
            (source / "readme.txt").write_bytes(b"skip me")
            root, count = run_game.prepare_copy(source, Path(tmp) / "copy")
            self.assertEqual(count, 2)
            self.assertEqual(sorted(p.name for p in root.iterdir()),
                             ["data.xp3", "patch.tjs", "smoke-manifest.json"])
            manifest = json.loads((root / "smoke-manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["mode"], "archives")

    def test_unpacked_source_copies_tree_without_savedata(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "sabbat"
            (source / "savedata").mkdir(parents=True)
            (source / "savedata" / "datasu.ksd").write_bytes(b"old")
            (source / "system").mkdir()
            (source / "system" / "Initialize.tjs").write_bytes(b"// init\n")
            (source / "startup.tjs").write_bytes(b"// startup\n")
            root, count = run_game.prepare_copy(
                source, Path(tmp) / "copy", archives=["startup.tjs", "system/Initialize.tjs"])
            self.assertEqual(count, 2)
            self.assertTrue((root / "startup.tjs").is_file())
            self.assertTrue((root / "system" / "Initialize.tjs").is_file())
            self.assertFalse((root / "savedata").exists())
            manifest = json.loads((root / "smoke-manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["mode"], "directory")
            self.assertEqual(sorted(item["name"] for item in manifest["files"]),
                             ["startup.tjs", "system/Initialize.tjs"])


class HardLinkCopyTest(unittest.TestCase):
    """素材默认硬链接共享数据，跨卷等失败时才回落真复制。"""

    def _same_inode(self, left, right):
        return os.path.samefile(left, right)

    def test_link_or_copy_links_instead_of_duplicating(self):
        from private_copy import link_or_copy
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "data.xp3"
            source.write_bytes(b"xp3 payload")
            target = Path(tmp) / "copy.xp3"
            self.assertEqual(link_or_copy(source, target), "link")
            self.assertTrue(self._same_inode(source, target))

    def test_link_or_copy_falls_back_when_link_is_refused(self):
        from unittest import mock
        from private_copy import link_or_copy
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "data.xp3"
            source.write_bytes(b"xp3 payload")
            target = Path(tmp) / "copy.xp3"
            with mock.patch("private_copy.os.link", side_effect=OSError("cross-device")):
                self.assertEqual(link_or_copy(source, target), "copy")
            self.assertEqual(target.read_bytes(), b"xp3 payload")
            self.assertFalse(self._same_inode(source, target))

    def test_archive_copy_shares_data_and_keeps_hashes(self):
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "packed"
            source.mkdir()
            (source / "data.xp3").write_bytes(b"xp3")
            root, count = run_game.prepare_copy(source, Path(tmp) / "copy")
            self.assertEqual(count, 1)
            self.assertTrue(self._same_inode(source / "data.xp3", root / "data.xp3"))
            manifest = json.loads((root / "smoke-manifest.json").read_text(encoding="utf-8"))
            self.assertEqual(manifest["files"][0]["sha256"],
                             run_steps.sha256(source / "data.xp3"))

    def test_script_is_copied_not_linked(self):
        from private_copy import stage_file
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("startup.tjs", "scenario.ks", "config.ini", "AppConfig.tjs"):
                source = Path(tmp) / name
                source.write_bytes(b"// script\n")
                target = Path(tmp) / ("copy-" + name)
                self.assertEqual(stage_file(source, target), "copy", name)
                self.assertFalse(self._same_inode(source, target), name)

            # 就地插装脚本不得写穿到原始安装。
            patched = Path(tmp) / "AppConfig.tjs"
            (Path(tmp) / "copy-AppConfig.tjs").write_bytes(b"// patched\n")
            self.assertEqual(patched.read_bytes(), b"// script\n")

    def test_asset_is_linked(self):
        from private_copy import stage_file
        with tempfile.TemporaryDirectory() as tmp:
            for name in ("data.xp3", "title.png", "voice.ogg"):
                source = Path(tmp) / name
                source.write_bytes(b"asset")
                target = Path(tmp) / ("copy-" + name)
                self.assertEqual(stage_file(source, target), "link", name)
                self.assertTrue(self._same_inode(source, target), name)

    def test_link_tree_skips_named_top_level_entries(self):
        from private_copy import link_tree
        with tempfile.TemporaryDirectory() as tmp:
            source = Path(tmp) / "tree"
            (source / "savedata").mkdir(parents=True)
            (source / "savedata" / "datasu.ksd").write_bytes(b"old")
            (source / "sub").mkdir()
            (source / "sub" / "savedata").mkdir()
            (source / "sub" / "savedata" / "keep.txt").write_bytes(b"nested")
            (source / "startup.tjs").write_bytes(b"// startup\n")
            (source / "data.xp3").write_bytes(b"xp3")
            destination = Path(tmp) / "copy"
            counts = link_tree(source, destination, skip_top=("savedata",))
            self.assertFalse((destination / "savedata").exists())
            self.assertTrue((destination / "sub" / "savedata" / "keep.txt").is_file())
            self.assertEqual(counts, {"link": 1, "copy": 2})
            self.assertTrue(self._same_inode(source / "data.xp3",
                                             destination / "data.xp3"))
            self.assertFalse(self._same_inode(source / "startup.tjs",
                                              destination / "startup.tjs"))


if __name__ == "__main__":
    unittest.main()
