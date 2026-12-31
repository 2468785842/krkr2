"""Release bundle contracts with local archive fixtures, without uploading assets."""

import hashlib
import io
import json
from pathlib import Path
import shutil
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[3] / "tools"))
import release_assets as release


VERSION = "2.2.0-preview.1"
TARGETS = {
    ("android", "arm64-v8a"): "android-arm64-v8a.apk",
    ("android", "x86_64"): "android-x86_64.apk",
    ("windows", "x86_64"): "windows-x86_64.zip",
    ("linux", "x86_64"): "linux-x86_64.tar.gz",
    ("macos", "arm64"): "macos-arm64.zip",
}


def package(path, platform, arch, *, include_launcher=True, executable=True, extra=()):
    if platform == "android":
        entries = ["AndroidManifest.xml", f"lib/{arch}/libkrkr2.so", f"lib/{arch}/libkrkr2_settings.so"]
    else:
        directory = "package/krkr2.app/Contents/MacOS" if platform == "macos" else "package"
        suffix = ".exe" if platform == "windows" else ""
        entries = ["package/LICENSE", f"{directory}/krkr2{suffix}"]
        if include_launcher:
            entries.append(f"{directory}/krkr-launcher{suffix}")
    entries.extend(extra)
    if platform == "linux":
        with tarfile.open(path, "w:gz") as archive:
            for name in entries:
                item = tarfile.TarInfo(name)
                item.mode = 0o755 if executable else 0o644
                item.size = 1
                archive.addfile(item, io.BytesIO(b"x"))
    else:
        with zipfile.ZipFile(path, "w") as archive:
            for name in entries:
                item = zipfile.ZipInfo(name)
                item.external_attr = (0o755 if executable else 0o644) << 16
                archive.writestr(item, b"x")


class ReleaseAssetsTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.version = self.root / "version.json"
        self.version.write_text(json.dumps({
            "version": VERSION, "version_code": 2029001001, "tag": f"v{VERSION}", "channel": "preview",
        }), encoding="utf-8")
        self.incoming = self.root / "incoming"
        self.public = self.root / "public"
        self.private = self.root / "private"
        self.args = release.build_parser().parse_args([
            "collect", "--version-json", str(self.version), "--input-dir", str(self.incoming),
            "--public-dir", str(self.public), "--symbols-dir", str(self.private), "--commit", "abcdef",
            "--repository", release.CANONICAL_REPOSITORY, "--run-id", "42", "--server-url", "https://github.com",
        ])

    def stage(self):
        self.assets = {}
        self.symbols = {}
        for (platform, arch), suffix in TARGETS.items():
            public = self.incoming / f"{platform}-release"
            private = self.incoming / f"{platform}-release-symbols"
            if platform == "android":
                public /= arch
                private /= arch
            public.mkdir(parents=True)
            private.mkdir(parents=True)
            asset = public / f"krkr2-{VERSION}-{suffix}"
            package(asset, platform, arch)
            self.assets[platform, arch] = asset
            extension = ".tar.gz" if platform == "linux" else ".zip"
            symbols = private / f"krkr2-{VERSION}-{platform}-{arch}-symbols{extension}.enc"
            # The bundler checks framing. encrypt-dir independently verifies the actual round trip.
            symbols.write_bytes(b"Salted__" + bytes(24))
            self.symbols[platform, arch] = symbols

    def test_complete_release_lists_only_five_runtime_downloads_and_separate_symbols(self):
        self.stage()
        for target, asset in self.assets.items():
            self.assertEqual(asset.name, release.asset_name(VERSION, *target))
        (self.root / f"{VERSION}.md").write_text("# Custom notes\n", encoding="utf-8")
        with patch.object(release, "RELEASE_NOTES_DIR", self.root):
            release.collect(self.args)
        names = {p.name for p in self.assets.values()}
        encrypted = {p.name for p in self.symbols.values()}
        self.assertEqual({p.name for p in self.public.iterdir()},
                         names | {"release-notes.md", "SHA256SUMS.txt", "release-metadata.json"})
        self.assertEqual({p.name for p in self.private.iterdir()}, encrypted)
        metadata = json.loads((self.public / "release-metadata.json").read_text(encoding="utf-8"))
        self.assertTrue(metadata["prerelease"])
        self.assertEqual(metadata["private_symbols"], {"encrypted": True, "assets": sorted(encrypted)})
        self.assertEqual({item["name"] for item in metadata["assets"]}, names)
        expected = [f"{hashlib.sha256((self.public / name).read_bytes()).hexdigest()}  {name}"
                    for name in sorted(names)]
        self.assertEqual((self.public / "SHA256SUMS.txt").read_text().splitlines(), expected)
        notes = (self.public / "release-notes.md").read_text(encoding="utf-8")
        self.assertTrue(notes.startswith("# Custom notes"))
        for name in names:
            self.assertIn(name, notes)
        self.assertNotIn(".enc", notes)

    def test_rejects_missing_or_duplicate_archive_and_missing_or_unencrypted_symbols(self):
        self.stage()
        for path in (*self.assets.values(), *self.symbols.values()):
            with self.subTest(path=path.name):
                content = path.read_bytes()
                path.unlink()
                with self.assertRaises(ValueError):
                    release.collect(self.args)
                path.write_bytes(content)
                self.assertFalse(any(self.public.iterdir()))
        source = self.assets["windows", "x86_64"]
        duplicate = source.parent / "other" / source.name
        duplicate.parent.mkdir()
        shutil.copy2(source, duplicate)
        with self.assertRaisesRegex(ValueError, "found 2"):
            release.collect(self.args)
        duplicate.unlink()
        self.symbols["macos", "arm64"].write_bytes(b"not encrypted")
        with self.assertRaisesRegex(ValueError, "encrypted symbol"):
            release.collect(self.args)
        self.assertFalse(any(self.public.iterdir()))

    def test_rejects_nested_symbols_bad_abi_and_non_executable_launchers(self):
        path = self.root / "fixture"
        for name in ("krkr2.pdb", "nested/krkr2.dSYM/Contents/Resources/DWARF/krkr2",
                     "release-symbols.zip", "hidden.debug", "symbols.zip.enc"):
            with self.subTest(name=name):
                package(path, "windows", "x86_64", extra=[name])
                with self.assertRaisesRegex(ValueError, "Debug symbols"):
                    release.verify_public_archive(path, "windows", "x86_64")
        for platform, arch in TARGETS:
            if platform == "android":
                package(path, platform, arch, extra=["lib/arm/other.so"])
            else:
                package(path, platform, arch, include_launcher=False)
            with self.assertRaises(ValueError):
                release.verify_public_archive(path, platform, arch)
        package(path, "linux", "x86_64", executable=False)
        with self.assertRaisesRegex(ValueError, "non-executable"):
            release.verify_public_archive(path, "linux", "x86_64")

    def test_symbols_cannot_share_public_output_tree(self):
        self.args.symbols_dir = str(self.public / "symbols")
        with self.assertRaisesRegex(ValueError, "separate directories"):
            release.collect(self.args)

    def test_windows_stage_archives_both_pdbs_without_leaving_loose_files(self):
        build = self.root / "build"
        engine = build / "bin/krkr2"
        launcher = self.root / "launcher/target/release"
        engine.mkdir(parents=True)
        launcher.mkdir(parents=True)
        for path in (engine / "krkr2.pdb", launcher / "krkr_launcher.pdb", launcher / "krkr-launcher.exe"):
            path.write_bytes(b"fixture")

        def run(command, **kwargs):
            self.assertEqual(command[-2], "--launcher")
            self.assertEqual(command[-1], launcher / "krkr-launcher.exe")
            output = command[3]
            output.mkdir()
            package(output / "windows.zip", "windows", "x86_64")

        args = release.build_parser().parse_args([
            "desktop", "--platform", "windows", "--arch", "x86_64", "--build-dir", str(build),
            "--version-json", str(self.version), "--public-dir", str(self.public),
            "--symbols-dir", str(self.private),
        ])
        with patch.object(release, "SOURCE", self.root), patch.object(release, "run", run):
            release.desktop(args)
        archive, = self.private.iterdir()
        with zipfile.ZipFile(archive) as symbols:
            self.assertEqual({Path(name).name for name in symbols.namelist()},
                             {"SYMBOLS.txt", "krkr2.pdb", "krkr_launcher.pdb"})

    def test_linux_strips_staged_copies_and_retains_both_debug_files(self):
        build = self.root / "build"
        scratch = self.root / "staging"
        engine = build / "bin/krkr2/krkr2"
        launcher = self.root / "krkr-launcher"
        engine.parent.mkdir(parents=True)
        scratch.mkdir()
        (build / "CMakeCache.txt").write_text("test")
        for file in (engine, launcher):
            file.write_bytes(b"with debug info")

        def run(command):
            if command[0] == "objcopy":
                shutil.copy2(command[-2], command[-1])
            else:
                self.assertEqual(command[:2], ["strip", "--strip-debug"])
                command[-1].write_bytes(b"stripped")

        with patch.object(release, "run", run):
            staged, binary, files = release.extract_desktop_symbols("linux", build, launcher, scratch)
        for source in (engine, launcher):
            self.assertEqual(source.read_bytes(), b"with debug info")
        for copy in (staged / "bin/krkr2/krkr2", binary):
            self.assertEqual(copy.read_bytes(), b"stripped")
        self.assertEqual({name for _, name in files}, {"krkr2.debug", "krkr-launcher.debug"})

    def test_macos_reuses_cargo_dsym_and_checks_uuid(self):
        build = self.root / "build"
        launcher = self.root / "krkr-launcher"
        engine = build / "bin/krkr2/krkr2.app/Contents/MacOS/krkr2"
        engine.parent.mkdir(parents=True)
        (build / "CMakeCache.txt").write_text("test")
        engine.write_bytes(b"runtime")
        launcher.write_bytes(b"launcher")
        dwarf = Path("Contents/Resources/DWARF")
        cargo = self.root / "krkr-launcher.dSYM" / dwarf / "krkr_launcher"
        cargo.parent.mkdir(parents=True)
        cargo.write_bytes(b"launcher symbols")

        def run(command):
            if command[0] == "dsymutil":
                self.assertEqual(command[-1].name, "krkr2")
                output = command[2] / dwarf
                output.mkdir(parents=True)
                (output / "krkr2").write_bytes(b"runtime symbols")

        with patch.object(release, "run", run), patch.object(release, "macos_uuids", return_value={"A"}) as uuids:
            (self.root / "match").mkdir()
            (self.root / "stale").mkdir()
            _, _, files = release.extract_desktop_symbols("macos", build, launcher, self.root / "match")
            self.assertEqual({path.read_bytes() for path, _ in files}, {b"runtime symbols", b"launcher symbols"})
            uuids.side_effect = [{"A"}, {"A"}, {"A"}, {"B"}]
            with self.assertRaisesRegex(ValueError, "do not match"):
                release.extract_desktop_symbols("macos", build, launcher, self.root / "stale")

    def test_validate_enforces_release_version_and_publish_guards(self):
        args = release.build_parser().parse_args([
            "validate", "--version-json", str(self.version), "--ref", "refs/heads/dev",
            "--repository", release.CANONICAL_REPOSITORY, "--publish", "true",
            "--has-symbol-key", "true", "--has-android-signing", "true", "--confirm-tag", f"v{VERSION}",
        ])
        release.validate_release(args)
        for key, invalid in [("repository", "other/repo"), ("ref", "refs/heads/other"),
                             ("has_symbol_key", "false"), ("has_android_signing", "false"),
                             ("confirm_tag", ""), ("confirm_tag", "v2.2.0")]:
            with self.subTest(key=key), patch.object(args, key, invalid), self.assertRaises(ValueError):
                release.validate_release(args)
        version = json.loads(self.version.read_text())
        for key, invalid in [("tag", f"v{VERSION}-wrong"), ("channel", "stable"), ("version_code", 1)]:
            self.version.write_text(json.dumps({**version, key: invalid}), encoding="utf-8")
            with self.subTest(key=key), self.assertRaises(ValueError):
                release.validate_release(args)
