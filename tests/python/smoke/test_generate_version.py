from __future__ import annotations

import json
import os
import subprocess
import sys
import tempfile
import unittest
from pathlib import Path

SCRIPT = Path(__file__).resolve().parents[3] / "tools" / "generate_version.py"
REPOSITORY_MANIFEST = SCRIPT.parents[1] / "vcpkg.json"


class VersionGeneratorTest(unittest.TestCase):
    def write_manifest(self, directory: Path, version: str | None) -> Path:
        directory.mkdir(parents=True, exist_ok=True)
        manifest = directory / "vcpkg.json"
        data = {} if version is None else {"version-string": version}
        manifest.write_text(json.dumps(data), encoding="utf-8")
        return manifest

    def run_generator(
        self, output: Path, manifest: Path | None = None
    ) -> subprocess.CompletedProcess[str]:
        command = [sys.executable, str(SCRIPT), "--output-dir", str(output)]
        if manifest is not None:
            command.extend(["--manifest", str(manifest)])
        return subprocess.run(command, capture_output=True, text=True, encoding="utf-8")

    def generate_for(self, version: str, directory: Path) -> tuple[dict[str, object], Path]:
        manifest = self.write_manifest(directory, version)
        output = directory / "generated"
        result = self.run_generator(output, manifest)
        self.assertEqual(result.returncode, 0, result.stderr)
        payload = json.loads((output / "version.json").read_text(encoding="utf-8"))
        return payload, output

    def test_temp_manifest_renders_exact_contract_values(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            payload, output = self.generate_for("2.3.4-rc.7", Path(temporary))
            self.assertEqual(
                payload,
                {
                    "version": "2.3.4-rc.7",
                    "version_code": 2_030_045_007,
                    "channel": "rc",
                    "tag": "v2.3.4-rc.7",
                },
            )

            cmake = (output / "Version.cmake").read_text(encoding="utf-8")
            self.assertIn('set(KRKR2_VERSION "2.3.4-rc.7")', cmake)
            self.assertIn('set(KRKR2_VERSION_BASE "2.3.4")', cmake)
            self.assertIn("set(KRKR2_VERSION_MAJOR 2)", cmake)
            self.assertIn("set(KRKR2_VERSION_MINOR 3)", cmake)
            self.assertIn("set(KRKR2_VERSION_PATCH 4)", cmake)
            self.assertIn('set(KRKR2_VERSION_PRERELEASE "rc.7")', cmake)
            self.assertIn("set(KRKR2_VERSION_CODE 2030045007)", cmake)
            self.assertIn('set(KRKR2_VERSION_CHANNEL "rc")', cmake)
            self.assertIn('set(KRKR2_VERSION_TAG "v2.3.4-rc.7")', cmake)

            for name in ("Version.hpp", "krkr2/Version.hpp"):
                header = (output / name).read_text(encoding="utf-8")
                self.assertIn('Version = "2.3.4-rc.7"', header)
                self.assertIn('Tag = "v2.3.4-rc.7"', header)
                self.assertIn('Channel = "rc"', header)
                self.assertIn("VersionCode = 2030045007", header)

            for name in ("Version.cmake", "Version.hpp", "version.json", "krkr2/Version.hpp"):
                self.assertFalse((output / name).read_bytes().startswith(b"\xef\xbb\xbf"))

    def test_channels_and_ordering(self) -> None:
        ordered = [
            "2.0.0-preview.1",
            "2.0.0-preview.2",
            "2.0.0-rc.1",
            "2.0.0-rc.2",
            "2.0.0",
            "2.0.1-preview.1",
            "2.0.1-rc.1",
            "2.0.1",
            "2.0.99-preview.1",
            "2.0.99-rc.1999",
            "2.0.99",
            "2.1.0-preview.1",
            "2.1.0",
        ]
        expected_channels = {
            "2.0.0-preview.1": "preview",
            "2.0.0-rc.1": "rc",
            "2.0.0": "stable",
        }
        codes: list[int] = []
        with tempfile.TemporaryDirectory() as temporary:
            for index, version in enumerate(ordered):
                payload, _ = self.generate_for(version, Path(temporary) / str(index))
                self.assertEqual(payload["version"], version)
                self.assertEqual(payload["tag"], f"v{version}")
                if version in expected_channels:
                    self.assertEqual(payload["channel"], expected_channels[version])
                codes.append(int(payload["version_code"]))
        self.assertEqual(codes, sorted(codes))
        self.assertEqual(len(codes), len(set(codes)))

    def test_patch_99_does_not_collide_with_next_minor(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            patch_payload, _ = self.generate_for("2.0.99", base / "patch")
            next_minor_payload, _ = self.generate_for("2.1.0-preview.1", base / "next-minor")
            self.assertEqual(patch_payload["version_code"], 2_027_999_999)
            self.assertEqual(next_minor_payload["version_code"], 2_028_001_001)
            self.assertLess(int(patch_payload["version_code"]), int(next_minor_payload["version_code"]))

    def test_patch_and_minor_upper_bounds_are_enforced(self) -> None:
        rejected = [
            ("2.100.0", "minor must be between 0 and 99"),
            ("2.100.0-preview.1", "minor must be between 0 and 99"),
            ("2.0.100", "patch must be between 0 and 99"),
            ("2.0.100-preview.1", "patch must be between 0 and 99"),
        ]
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            for index, (version, expected_error) in enumerate(rejected):
                with self.subTest(version=version):
                    manifest = self.write_manifest(base / f"case-{index}", version)
                    output = base / f"case-{index}" / "generated"
                    result = self.run_generator(output, manifest)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertIn(expected_error, result.stderr)
                    self.assertFalse((output / "version.json").exists())

    def test_invalid_versions_are_rejected(self) -> None:
        invalid_versions = [
            "2",
            "2.0",
            "v2.0.0",
            "2.0.0-beta.1",
            "2.0.0-preview",
            "2.0.0-preview.0",
            "2.0.0-preview.01",
            "2.0.99-preview.2000",
            "2.0.0-rc.01",
            "02.0.0",
            "2.00.0",
            "2.0.00",
            "2.0.0-preview.1-extra",
            "1.99.99",
            "3.0.0",
        ]
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            for index, version in enumerate(invalid_versions):
                with self.subTest(version=version):
                    manifest = self.write_manifest(base / f"case-{index}", version)
                    output = base / f"case-{index}" / "generated"
                    result = self.run_generator(output, manifest)
                    self.assertNotEqual(result.returncode, 0)
                    self.assertTrue(result.stderr.strip())
                    self.assertFalse((output / "version.json").exists())

    def test_invalid_or_missing_manifest_value_fails(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            manifest = self.write_manifest(base, None)
            result = self.run_generator(base / "generated", manifest)
            self.assertNotEqual(result.returncode, 0)
            self.assertIn("version-string", result.stderr)

            bad_json = base / "bad.json"
            bad_json.write_text("{", encoding="utf-8")
            result = self.run_generator(base / "generated-bad", bad_json)
            self.assertNotEqual(result.returncode, 0)

    def test_default_manifest_tracks_vcpkg_version(self) -> None:
        expected_version = json.loads(REPOSITORY_MANIFEST.read_text(encoding="utf-8"))[
            "version-string"
        ]
        with tempfile.TemporaryDirectory() as temporary:
            output = Path(temporary) / "generated"
            result = self.run_generator(output)
            self.assertEqual(result.returncode, 0, result.stderr)
            payload = json.loads((output / "version.json").read_text(encoding="utf-8"))
            self.assertEqual(payload["version"], expected_version)

    def test_unchanged_generation_preserves_mtimes(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            manifest = self.write_manifest(base, "2.4.5")
            output = base / "generated"
            first = self.run_generator(output, manifest)
            self.assertEqual(first.returncode, 0, first.stderr)
            files = [
                output / "Version.cmake",
                output / "Version.hpp",
                output / "version.json",
                output / "krkr2" / "Version.hpp",
            ]
            fixed_time = 1_600_000_000_000_000_000
            for path in files:
                os.utime(path, ns=(fixed_time, fixed_time))
            recorded = {path: path.stat().st_mtime_ns for path in files}

            second = self.run_generator(output, manifest)
            self.assertEqual(second.returncode, 0, second.stderr)
            for path in files:
                self.assertEqual(path.stat().st_mtime_ns, recorded[path])

    def test_manifest_change_updates_all_outputs(self) -> None:
        with tempfile.TemporaryDirectory() as temporary:
            base = Path(temporary)
            manifest = self.write_manifest(base, "2.0.0-preview.1")
            output = base / "generated"
            self.assertEqual(self.run_generator(output, manifest).returncode, 0)

            manifest = self.write_manifest(base, "2.0.0")
            result = self.run_generator(output, manifest)
            self.assertEqual(result.returncode, 0, result.stderr)
            payload = json.loads((output / "version.json").read_text(encoding="utf-8"))
            self.assertEqual(payload["version"], "2.0.0")
            self.assertEqual(payload["channel"], "stable")
            self.assertEqual(payload["tag"], "v2.0.0")
            self.assertIn('KRKR2_VERSION "2.0.0"', (output / "Version.cmake").read_text(encoding="utf-8"))
            for name in ("Version.hpp", "krkr2/Version.hpp"):
                self.assertIn('Version = "2.0.0"', (output / name).read_text(encoding="utf-8"))


if __name__ == "__main__":
    unittest.main()
