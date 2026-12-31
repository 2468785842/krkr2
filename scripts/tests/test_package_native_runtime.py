"""Exercise the native archive layouts with fixture binaries and host audit tools."""
import hashlib
import json
from pathlib import Path
import plistlib
import sys
import tarfile
import tempfile
import unittest
from unittest.mock import patch
import zipfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import package_native_runtime as runtime

SOURCE = Path(__file__).resolve().parents[2]


class NativePackageTest(unittest.TestCase):
    def setUp(self):
        temp = tempfile.TemporaryDirectory()
        self.addCleanup(temp.cleanup)
        self.root = Path(temp.name)
        self.build = self.root / "build"
        self.bin = self.build / "bin/krkr2"
        self.bin.mkdir(parents=True)
        self.launcher = self.root / "cargo/launcher"
        self.launcher.parent.mkdir()
        self.launcher.write_bytes(b"launcher")
        (self.launcher.parent / "krkr_launcher.pdb").write_bytes(b"private")
        (self.bin / "krkr2.pdb").write_bytes(b"private")
        (self.build / "CMakeCache.txt").write_text(
            f"CMAKE_BUILD_TYPE:STRING=Release\nVCPKG_INSTALLED_DIR:PATH={self.root / 'sdk'}\n")
        notice = self.root / "sdk/target/share/lib/copyright"
        notice.parent.mkdir(parents=True)
        notice.write_bytes(b"SDK license")
        (self.root / "LICENSE-APACHE").write_bytes(b"GPUI license")

    def audit(self, command, **kwargs):
        tool = command[0]
        if tool == "git":
            return "revision" if command[1] == "rev-parse" else ""
        if tool == "rustc":
            return "host: test-host\n"
        if tool == "cargo":
            self.assertIn("--offline", command)
            self.assertIn("--locked", command)
            self.assertEqual(command[command.index("--filter-platform") + 1], "test-host")
            return json.dumps({"packages": [{
                "name": "gpui", "version": "1", "source": "registry",
                "license": "Apache-2.0", "manifest_path": str(self.root / "Cargo.toml"),
            }]})
        if tool == "dumpbin":
            dll = {"krkr2.exe": "system.dll", "launcher": "gui.dll",
                   "gui.dll": "nested.dll", "nested.dll": "gui.dll"}
            return f"Dump of file {command[-1]}\n  {dll[Path(command[-1]).name]}\n"
        if tool == "otool":
            return f"{command[-1]}:\n\t/usr/lib/libSystem.B.dylib (compatibility version 1.0.0)\n"
        if tool == "ldd":
            return "libc.so.6 => /lib/libc.so.6 (0x1234)\n"
        self.fail(f"Unexpected tool {tool}")

    def package(self, system, launcher=True):
        machine = {"Darwin": "arm64", "Windows": "AMD64", "Linux": "x86_64"}[system]
        with patch.object(runtime.platform, "system", return_value=system), \
                patch.object(runtime.platform, "machine", return_value=machine), \
                patch.object(runtime.subprocess, "check_output", side_effect=self.audit) as audit:
            output = runtime.package(self.build, self.root / "dist", self.launcher if launcher else None)
        if not launcher:
            self.assertFalse(any(call.args[0][0] in ("cargo", "rustc") for call in audit.call_args_list))
        digest = hashlib.sha256(output.read_bytes()).hexdigest()
        self.assertEqual(output.with_name(output.name + ".sha256").read_text().split()[0], digest)
        return output

    def test_windows_collects_dependencies_of_both_programs_and_license_inventory(self):
        (self.bin / "krkr2.exe").write_bytes(b"engine")
        (self.bin / "nested.dll").write_bytes(b"nested")
        (self.launcher.parent / "gui.dll").write_bytes(b"gui")
        (self.launcher.parent / "unused.dll").write_bytes(b"unused")
        with zipfile.ZipFile(self.package("Windows")) as archive:
            prefix = "krkr2-windows-amd64/"
            contents = {key.removeprefix(prefix): archive.read(key) for key in archive.namelist()}
        self.assertEqual(contents["krkr2.exe"], b"engine")
        self.assertEqual(contents["krkr-launcher.exe"], b"launcher")
        self.assertEqual(contents["gui.dll"], b"gui")
        self.assertEqual(contents["nested.dll"], b"nested")
        self.assertNotIn("unused.dll", contents)
        self.assertFalse(any(name.endswith(".pdb") for name in contents))
        self.assertIn(b"system.dll", contents["runtime-dependencies.txt"])
        self.assertNotIn(str(self.root).encode(), contents["runtime-dependencies.txt"])
        self.assertEqual(contents["third-party-licenses/target/share/lib/copyright"], b"SDK license")
        self.assertEqual(contents["third-party-licenses/cargo/gpui-1/LICENSE-APACHE"], b"GPUI license")
        self.assertIn(b"Apache-2.0", contents["third-party-licenses/cargo/crates.txt"])
        manifest = json.loads(contents.pop("manifest.json"))
        self.assertEqual(manifest["sha256"], {
            key: hashlib.sha256(data).hexdigest() for key, data in contents.items()})

    def test_linux_both_programs_executable_and_desktop_entry_opens_launcher(self):
        (self.bin / "krkr2").write_bytes(b"engine")
        with tarfile.open(self.package("Linux")) as archive:
            prefix = "krkr2-linux-x86_64/"
            for name in ("krkr2", "krkr-launcher"):
                self.assertEqual(archive.getmember(prefix + name).mode, 0o755)
            self.assertEqual(archive.getmember(prefix + "LICENSE").mode, 0o644)
            dependencies = archive.extractfile(prefix + "runtime-dependencies.txt").read()
            self.assertIn(b"libc.so.6", dependencies)
            self.assertNotIn(b"/lib/", dependencies)
            entry = archive.extractfile(prefix + "share/applications/krkr-launcher.desktop").read()
            for key in ("Exec", "Icon", "StartupWMClass"):
                self.assertIn(f"{key}=krkr-launcher".encode(), entry.splitlines())
            icon = archive.extractfile(prefix + "share/icons/hicolor/scalable/apps/krkr-launcher.svg")
            self.assertEqual(icon.read(), (SOURCE / "branding/kk.svg").read_bytes())

    def macos_engine(self):
        contents = self.bin / "krkr2.app/Contents"
        (contents / "MacOS").mkdir(parents=True)
        (contents / "MacOS/krkr2").write_bytes(b"engine")
        (contents / "Info.plist").write_bytes(plistlib.dumps({"CFBundleExecutable": "krkr2"}))
        return contents

    def test_macos_engine_only_ignores_stale_icon(self):
        contents = self.macos_engine()
        (contents / "Resources").mkdir()
        (contents / "Resources/krkr2.icns").write_bytes(b"stale")
        with zipfile.ZipFile(self.package("Darwin", launcher=False)) as archive:
            info = plistlib.loads(archive.read("krkr2-macos-arm64/krkr2.app/Contents/Info.plist"))
            self.assertEqual(info["CFBundleExecutable"], "krkr2")
            self.assertFalse(info.get("CFBundleIconFile"))
            self.assertFalse(any(name.endswith(".icns") for name in archive.namelist()))

    def test_macos_opens_launcher_and_resigns_engine_before_bundle(self):
        contents = self.macos_engine()
        (contents / "MacOS/krkr2.debug").write_bytes(b"private")
        with patch.object(runtime.subprocess, "run") as codesign:
            path = self.package("Darwin")
        calls = [call.args[0] for call in codesign.call_args_list]
        self.assertEqual([Path(command[-1]).name for command in calls], ["krkr2", "krkr2.app", "krkr2.app"])
        self.assertEqual(calls[-1][0:2], ["codesign", "--verify"])
        self.assertTrue(all(call.kwargs["check"] for call in codesign.call_args_list))
        with zipfile.ZipFile(path) as archive:
            prefix = "krkr2-macos-arm64/krkr2.app/Contents/"
            info = plistlib.loads(archive.read(prefix + "Info.plist"))
            self.assertEqual(info["CFBundleExecutable"], "krkr-launcher")
            self.assertEqual(archive.read(prefix + "Resources/" + info["CFBundleIconFile"]),
                             (SOURCE / "platforms/macos/krkr2.icns").read_bytes())
            for name in ("krkr2", "krkr-launcher"):
                entry = archive.getinfo(prefix + "MacOS/" + name)
                self.assertEqual(entry.external_attr >> 16, 0o100755)
            self.assertFalse(any(name.endswith(".debug") for name in archive.namelist()))
        self.assertEqual(plistlib.loads((contents / "Info.plist").read_bytes())["CFBundleExecutable"], "krkr2")

    def test_runtime_only_remains_independent_of_cargo(self):
        (self.bin / "krkr2").write_bytes(b"engine")
        with tarfile.open(self.package("Linux", launcher=False)) as archive:
            self.assertFalse(any("launcher" in name or "/cargo/" in name for name in archive.getnames()))
            self.assertFalse(any(name.endswith((".desktop", ".svg")) for name in archive.getnames()))


if __name__ == "__main__":
    unittest.main()
