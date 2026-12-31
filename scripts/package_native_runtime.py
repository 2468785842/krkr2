"""Package a Release runtime and optionally its GPUI launcher."""
import argparse
import hashlib
import json
import platform
import plistlib
import re
from pathlib import Path
import shutil
import subprocess
import tarfile
import tempfile
import zipfile


def copy_launcher_licenses(source, destination):
    """Use the same native target and cached sources as the locked Cargo build."""
    rustc = subprocess.check_output(["rustc", "-vV"], cwd=source, text=True)
    host = next(line.split()[1] for line in rustc.splitlines() if line.startswith("host:"))
    metadata = json.loads(subprocess.check_output([
        "cargo", "metadata", "--locked", "--offline", "--format-version", "1",
        "--filter-platform", host, "--manifest-path", str(source / "launcher/Cargo.toml"),
    ], cwd=source))
    destination.mkdir(parents=True, exist_ok=True)
    inventory = []
    for package in metadata["packages"]:
        if not package["source"]:
            continue  # 本仓库内的启动器与核心库由顶层 LICENSE 覆盖。
        crate = f"{package['name']}-{package['version']}"
        directory = Path(package["manifest_path"]).parent
        inventory.append(f"{crate}\t{package['license'] or 'see license file'}")
        notices = {path for path in directory.iterdir() if re.match(
            r"(?:licen[cs]e|notice|copying|copyright|unlicense)(?:[. _-]|$)", path.name, re.I)}
        if package.get("license_file"):
            declared = directory / package["license_file"]
            if declared.resolve().is_relative_to(directory.resolve()):
                notices.add(declared)
        for notice in sorted(notices):
            if notice.is_file() and not notice.is_symlink():
                (destination / crate).mkdir(exist_ok=True)
                shutil.copyfile(notice, destination / crate / notice.name)
    (destination / "crates.txt").write_text("\n".join(sorted(inventory)) + "\n", encoding="utf-8")


def dependencies(binary, windows, macos):
    """Keep library names, excluding build-machine paths and load addresses."""
    command = ["dumpbin", "/DEPENDENTS"] if windows else ["otool", "-L"] if macos else ["ldd"]
    listing = subprocess.check_output([*command, str(binary)], text=True, errors="replace")
    if windows:
        return re.findall(r"^[ \t]*([^\s\\/:]+\.dll)[ \t]*$", listing, re.I | re.M)
    if macos:
        return [Path(line.split(" (", 1)[0].strip()).name for line in listing.splitlines()[1:]
                if line.strip()]
    if "=> not found" in listing:
        raise ValueError(f"Unresolved shared libraries for {binary.name}")
    return [Path(line.split()[0]).name for line in listing.splitlines() if line.strip()]


def install_macos_launcher(app, binary, launcher, launcher_name, icon):
    # 重建最终 .app，只复制发布需要的文件，避免带入旧签名、调试符号和残留资源。
    contents = app / "Contents"
    (contents / "MacOS").mkdir(parents=True)
    engine = contents / "MacOS" / binary.name
    main = contents / "MacOS" / launcher_name
    shutil.copy2(binary, engine)
    shutil.copy2(launcher, main)
    engine.chmod(0o755)
    main.chmod(0o755)
    (contents / "Resources").mkdir()
    shutil.copy2(icon, contents / "Resources" / icon.name)
    info = plistlib.loads((binary.parents[1] / "Info.plist").read_bytes())
    info["CFBundleExecutable"] = launcher_name
    info["CFBundleIconFile"] = icon.name
    (contents / "Info.plist").write_bytes(plistlib.dumps(info))
    # 原先的主程序现在是内嵌引擎。先重签它，再由外层签名封装启动器与资源。
    for target in (engine, app):
        subprocess.run(["codesign", "--force", "--sign", "-", "--timestamp=none", str(target)],
                       check=True)
    subprocess.run(["codesign", "--verify", "--strict", "--deep", str(app)], check=True)


def package(build, output, launcher=None):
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
    launcher_name = "krkr-launcher.exe" if windows else "krkr-launcher"
    if launcher is not None:
        launcher = launcher.resolve(strict=True)
        if not launcher.is_file() or not launcher.stat().st_size:
            raise ValueError("Expected a non-empty launcher executable")
    binary = build / "bin/krkr2" / executable
    if macos:
        binary = build / "bin/krkr2/krkr2.app/Contents/MacOS/krkr2"
    libraries = {executable: dependencies(binary, windows, macos)}
    if launcher:
        libraries[launcher_name] = dependencies(launcher, windows, macos)
    with tempfile.TemporaryDirectory(prefix="krkr2-package-") as temporary:
        root = Path(temporary) / package_name
        root.mkdir()
        if macos:
            if launcher:
                install_macos_launcher(root / "krkr2.app", binary, launcher, launcher_name,
                                       source / "platforms/macos/krkr2.icns")
            else:
                shutil.copytree(binary.parents[2], root / "krkr2.app",
                                ignore=shutil.ignore_patterns("Resources"))
        else:
            shutil.copy2(binary, root / executable)
            if launcher:
                shutil.copy2(launcher, root / launcher_name)
        if windows:
            pending = [name for group in libraries.values() for name in group]
            directories = [binary.parent]
            if launcher:
                directories.append(launcher.parent)
            seen = set()
            while pending:
                name = pending.pop()
                if name.lower() in seen:
                    continue
                seen.add(name.lower())
                for directory in directories:
                    dll = directory / name
                    if not dll.is_file():
                        continue
                    shutil.copy2(dll, root / dll.name)
                    libraries[name] = dependencies(dll, windows, macos)
                    pending.extend(libraries[name])
                    break
        shutil.copy2(source / "LICENSE", root / "LICENSE")
        shutil.copytree(source / "licenses", root / "licenses")
        sdk_match = re.search(r"^VCPKG_INSTALLED_DIR:[^=]+=(.+)$", cache, re.M)
        if not sdk_match:
            raise ValueError("Missing SDK path for dependency licenses")
        sdk = Path(sdk_match[1])
        for license_path in sorted(sdk.glob("*/share/*/copyright")):
            target = root / "third-party-licenses" / license_path.relative_to(sdk)
            target.parent.mkdir(parents=True, exist_ok=True)
            shutil.copy2(license_path, target)
        launch = ""
        if launcher:
            copy_launcher_licenses(source, root / "third-party-licenses/cargo")
            launch = f"Open the game library: {'open krkr2.app' if macos else './' + launcher_name}\n"
            if not windows and not macos:
                applications = root / "share/applications"
                icons = root / "share/icons/hicolor/scalable/apps"
                applications.mkdir(parents=True)
                icons.mkdir(parents=True)
                shutil.copy2(source / "platforms/linux/krkr-launcher.desktop", applications)
                shutil.copy2(source / "branding/kk.svg", icons / "krkr-launcher.svg")
                launch += (
                    "Optional desktop integration (run from this directory with ~/.local/bin on PATH):\n"
                    '  mkdir -p "$HOME/.local/bin" "${XDG_DATA_HOME:-$HOME/.local/share}"\n'
                    '  ln -s "$PWD/krkr-launcher" "$HOME/.local/bin/krkr-launcher"\n'
                    '  cp -R share/. "${XDG_DATA_HOME:-$HOME/.local/share}/"\n'
                )
        (root / "runtime-dependencies.txt").write_text(
            "\n".join(f"{name}:\n" + "\n".join(sorted(names)) + "\n" for name, names in libraries.items()),
            encoding="utf-8")
        (root / "README.txt").write_text(
            f"KrKr2 SDL3 native runtime ({'Metal' if macos else 'Vulkan'})\n"
            f"{launch}"
            f"Run: {'./krkr2.app/Contents/MacOS/krkr2' if macos else './' + executable} --game <game-directory>\n"
            "Keep the executables together. See runtime-dependencies.txt for system libraries.\n"
            "Third-party notices are included under third-party-licenses and licenses.\n"
            "Linux binaries require the build host's glibc version or newer. Windows requires the MSVC runtime.\n"
            "Game assets and saves are not included.\n", encoding="utf-8")
        files = {str(path.relative_to(root)).replace("\\", "/"):
                 hashlib.sha256(path.read_bytes()).hexdigest()
                 for path in sorted(root.rglob("*")) if path.is_file()}
        metadata = {
            "revision": subprocess.check_output(["git", "rev-parse", "HEAD"], cwd=source, text=True).strip(),
            "dirty": bool(subprocess.check_output(["git", "status", "--porcelain"], cwd=source, text=True)),
            "platform": platform.system(), "architecture": platform.machine(),
            "libc": platform.libc_ver(), "renderer": "hardware", "sha256": files,
        }
        (root / "manifest.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
        if windows or macos:
            with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED) as target:
                for path in sorted(root.rglob("*")):
                    if not path.is_file():
                        continue
                    arcname = path.relative_to(root.parent).as_posix()
                    if macos and launcher and path.parent == root / "krkr2.app/Contents/MacOS":
                        entry = zipfile.ZipInfo.from_file(path, arcname)
                        entry.create_system = 3  # Unix
                        entry.external_attr = 0o100755 << 16
                        entry.compress_type = zipfile.ZIP_DEFLATED
                        with path.open("rb") as src, target.open(entry, "w") as dst:
                            shutil.copyfileobj(src, dst)
                    else:
                        target.write(path, arcname)
        else:
            def permissions(info):
                info.uid = info.gid = 0
                info.uname = info.gname = "root"
                info.mode = 0o755 if info.isdir() or info.name in {
                    f"{package_name}/{executable}", f"{package_name}/{launcher_name}"
                } else 0o644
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
    parser.add_argument("--launcher", type=Path, help="Release krkr-launcher executable to include")
    args = parser.parse_args()
    package(args.build, args.output, args.launcher)
