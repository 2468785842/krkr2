"""Package a Release runtime, resources, licenses and dependency manifest."""
import argparse
import hashlib
import json
import platform
import re
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import zipfile


def package(build, output):
    build = build.resolve()
    cache = (build / "CMakeCache.txt").read_text()
    if "CMAKE_BUILD_TYPE:STRING=Release" not in cache:
        raise ValueError("Distribution requires a Release build")
    windows = platform.system() == "Windows"
    macos = platform.system() == "Darwin"
    package_name = "krkr2-" + ("windows" if windows else ("macos" if macos else "linux")) + "-" + platform.machine().lower()
    output.mkdir(parents=True, exist_ok=True)
    archive = output / (package_name + (".zip" if windows or macos else ".tar.gz"))
    if archive.exists():
        raise FileExistsError(archive)
    source = Path(__file__).resolve().parents[1]
    executable = "krkr2.exe" if windows else "krkr2"
    binary = build / "bin/krkr2" / executable
    if macos:
        binary = build / "bin/krkr2/krkr2.app/Contents/MacOS/krkr2"
    dependencies = subprocess.check_output(
        ["dumpbin", "/DEPENDENTS", str(binary)] if windows else (["otool", "-L", str(binary)] if macos else ["ldd", str(binary)]),
        text=True, errors="replace")
    with tempfile.TemporaryDirectory(prefix="krkr2-package-") as temporary:
        root = Path(temporary) / package_name
        root.mkdir()
        if macos:
            shutil.copytree(binary.parents[2], root / "krkr2.app",
                            ignore=shutil.ignore_patterns("Resources"))
        else:
            shutil.copy2(binary, root / executable)
        if windows:
            pending = re.findall(r"\S+\.dll", dependencies, re.I)
            seen = set()
            while pending:
                name = pending.pop()
                if name.lower() in seen:
                    continue
                seen.add(name.lower())
                dll = binary.parent / name
                if dll.is_file():
                    shutil.copy2(dll, root / dll.name)
                    nested = subprocess.check_output(["dumpbin", "/DEPENDENTS", str(dll)], text=True, errors="replace")
                    pending.extend(re.findall(r"\S+\.dll", nested, re.I))
        # Package only the current manifest, excluding stale files from a build
        # directory previously configured with another host or resource set.
        selected = (build / "runtime-assets-selected.txt").read_text().splitlines()
        if not selected:
            raise ValueError("Empty runtime resource selection")
        resources = root / "krkr2.app/Contents/Resources" if macos else root / "Resources"
        source_resources = binary.parent.parent / "Resources" if macos else binary.parent / "Resources"
        if macos:
            # CMake adds the bundle icon separately from the shared assets.
            selected.append("krkr2.icns")
        for resource_name in selected:
            path = Path(resource_name)
            if path.is_absolute() or ".." in path.parts:
                raise ValueError(f"Invalid resource path: {resource_name}")
            target = resources / path
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(source_resources / path, target)
        shutil.copy2(source / "LICENSE", root / "LICENSE")
        sdk_match = re.search(r"^VCPKG_INSTALLED_DIR:[^=]+=(.+)$", cache, re.M)
        if not sdk_match:
            raise ValueError("Missing SDK path for dependency licenses")
        sdk = Path(sdk_match[1])
        for license_path in sorted(sdk.glob("*/share/*/copyright")):
            target = root / "third-party-licenses" / license_path.relative_to(sdk)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(license_path, target)
        (root / "runtime-dependencies.txt").write_text(dependencies, encoding="utf-8")
        (root / "README.txt").write_text(
            "KrKr2 SDL3 native runtime (software renderer)\n"
            f"Run: {'./krkr2.app/Contents/MacOS/krkr2' if macos else './' + executable} --game /path/to/game\n" +
            ("Keep the complete .app bundle together. Cocos is not required.\n" if macos else
             "Keep Resources beside the executable. Cocos is not required.\n") +
            "Install the OS libraries listed in runtime-dependencies.txt; they are not bundled.\n"
            "Third-party notices are included under third-party-licenses and Resources/licenses.\n"
            "Linux binaries require the build host's glibc version or newer. Windows requires the MSVC runtime.\n"
            "Game assets and saves are not included.\n", encoding="utf-8")
        files = {str(path.relative_to(root)).replace("\\", "/"):
                 hashlib.sha256(path.read_bytes()).hexdigest()
                 for path in sorted(root.rglob("*")) if path.is_file()}
        metadata = {
            "revision": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=source, text=True).strip(),
            "dirty": bool(subprocess.check_output(["git", "status", "--porcelain"], cwd=source, text=True)),
            "platform": platform.system(), "architecture": platform.machine(),
            "libc": platform.libc_ver(), "renderer": "software", "sha256": files,
        }
        (root / "manifest.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
        if windows or macos:
            with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as target:
                for path in sorted(root.rglob("*")):
                    if path.is_file():
                        target.write(path, str(path.relative_to(root.parent)))
        else:
            def permissions(info):
                info.uid = info.gid = 0
                info.uname = info.gname = "root"
                info.mode = 0o755 if info.isdir() or info.name.endswith("/" + executable) else 0o644
                return info
            with tarfile.open(archive, "w:gz") as target:
                target.add(root, arcname=package_name, filter=permissions)
    digest = hashlib.sha256(archive.read_bytes()).hexdigest()
    archive.with_name(archive.name + ".sha256").write_text(f"{digest}  {archive.name}\n", encoding="utf-8")
    print(f"Created {archive} ({archive.stat().st_size} bytes), SHA256 {digest}")
    return archive


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("build", type=Path)
    parser.add_argument("output", type=Path)
    args = parser.parse_args()
    package(args.build, args.output)
