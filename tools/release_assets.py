"""Stage, package, encrypt and verify KRKR2 release assets."""

import argparse
import hashlib
import json
import os
from pathlib import Path, PurePosixPath
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

if __package__:
    from .generate_version import parse_version
else:
    from generate_version import parse_version

SOURCE = Path(__file__).resolve().parents[1]
CANONICAL_REPOSITORY = "2468785842/krkr2"
ALLOWED_REFS = {"refs/heads/dev", "refs/heads/main"}
SYMBOL_KEY_ENV = "KRKR2_SYMBOL_ARCHIVE_KEY"
RELEASE_NOTES_DIR = SOURCE / ".github/release-notes"
PLATFORMS = {
    ("android", "arm64-v8a"): ".apk",
    ("android", "x86_64"): ".apk",
    ("windows", "x86_64"): ".zip",
    ("linux", "x86_64"): ".tar.gz",
    ("macos", "arm64"): ".zip",
}


def parse_bool(value):
    if isinstance(value, bool):
        return value
    return str(value).strip().lower() in {"1", "true", "yes", "on"}


def read_version(path):
    try:
        data = json.loads(Path(path).read_text(encoding="utf-8"))
    except OSError as error:
        raise ValueError(f"Unable to read version.json: {error}") from error
    if not isinstance(data, dict):
        raise ValueError("version.json must contain a JSON object")
    required = ("version", "version_code", "channel", "tag")
    missing = [key for key in required if data.get(key) is None or str(data.get(key)).strip() == ""]
    if missing:
        raise ValueError(f"version.json is missing required fields: {', '.join(missing)}")
    version = str(data["version"]).strip()
    version_code = str(data["version_code"]).strip()
    channel = str(data["channel"]).strip()
    tag = str(data["tag"]).strip()
    expected = parse_version(version)
    if (version_code, channel, tag) != (str(expected.version_code), expected.channel, expected.tag):
        raise ValueError(f"version_code, channel or tag does not match product version {version!r}")
    return {"version": version, "version_code": version_code, "channel": channel, "tag": tag}


def is_prerelease(version, channel):
    return "-" in version or channel.strip().lower() in {
        "preview", "rc", "beta", "alpha", "prerelease", "pre-release"
    }


def asset_name(version, platform, arch):
    extension = PLATFORMS.get((platform, arch))
    if extension is None:
        raise ValueError(f"Unsupported release platform/architecture: {platform}/{arch}")
    return f"krkr2-{version}-{platform}-{arch}{extension}"


def sha256_file(path):
    digest = hashlib.sha256()
    with Path(path).open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def run(command, **kwargs):
    printable = " ".join(str(part) for part in command)
    print("+", printable, flush=True)
    return subprocess.run([str(part) for part in command], check=True, **kwargs)


def require_file(path, description):
    path = Path(path)
    if not path.is_file() or path.stat().st_size == 0:
        raise ValueError(f"Missing or empty {description}: {path}")
    return path


def ensure_empty_dir(path):
    path = Path(path)
    if path.exists():
        if not path.is_dir():
            raise ValueError(f"Output path is not a directory: {path}")
        if any(path.iterdir()):
            raise ValueError(f"Output directory must be empty: {path}")
    else:
        path.mkdir(parents=True, exist_ok=True)
    return path


def output_directories(args):
    public = Path(args.public_dir).resolve()
    private = Path(args.symbols_dir).resolve()
    if public == private or public in private.parents or private in public.parents:
        raise ValueError("Public release assets and private symbols require separate directories")
    return ensure_empty_dir(public), ensure_empty_dir(private)


def archive_members(path, platform):
    try:
        if platform == "linux":
            with tarfile.open(path, "r:gz") as archive:
                for item in archive:
                    if item.isfile():
                        yield item.name, item.size, item.mode
        else:
            with zipfile.ZipFile(path) as archive:
                for item in archive.infolist():
                    if not item.is_dir():
                        yield item.filename, item.file_size, item.external_attr >> 16
    except (zipfile.BadZipFile, tarfile.TarError, EOFError) as error:
        raise ValueError(f"Unsupported or corrupt archive: {path}") from error


def write_zip(archive, entries):
    with zipfile.ZipFile(archive, "w", zipfile.ZIP_DEFLATED, compresslevel=9) as target:
        for source, arcname in entries:
            target.write(source, arcname)


def write_tar_gz(archive, entries):
    with tarfile.open(archive, "w:gz") as target:
        for source, arcname in entries:
            info = target.gettarinfo(str(source), arcname=arcname)
            info.uid = info.gid = 0
            info.uname = info.gname = "root"
            info.mode = 0o644
            with Path(source).open("rb") as stream:
                target.addfile(info, stream)


def symbols_note(version, platform, arch, commit, files):
    listing = "\n".join(f"- {name}" for name in files)
    return f"""KRKR2 debug symbols - PRIVATE

Version: {version}
Platform: {platform}
Architecture: {arch}
Commit: {commit or 'unknown'}

This archive contains private debug symbols for the public KRKR2 {version} release.
Do not attach it to a public release, issue, or pull request.
The release workflow encrypts this archive with the KRKR2_SYMBOL_ARCHIVE_KEY secret
before uploading it as a workflow artifact.

Decrypt with OpenSSL after loading the repository secret into the environment:
  openssl enc -d -aes-256-cbc -pbkdf2 -md sha256 -pass env:KRKR2_SYMBOL_ARCHIVE_KEY -in <archive>.enc -out <archive>

Files:
{listing}
"""


def symbol_archive_name(version, platform, arch):
    extension = ".tar.gz" if platform == "linux" else ".zip"
    return f"krkr2-{version}-{platform}-{arch}-symbols{extension}"


def build_symbol_archive(output_dir, version, platform, arch, commit, files):
    output_dir = ensure_empty_dir(output_dir)
    filename = symbol_archive_name(version, platform, arch)
    archive = output_dir / filename
    root = f"krkr2-{version}-{platform}-{arch}-symbols"
    with tempfile.TemporaryDirectory(prefix="krkr2-symbols-note-") as temporary:
        note = Path(temporary) / "SYMBOLS.txt"
        note.write_text(symbols_note(version, platform, arch, commit, [arc for _, arc in files]), encoding="utf-8")
        entries = [(note, f"{root}/SYMBOLS.txt")] + [(Path(source), f"{root}/{arc}") for source, arc in files]
        if platform == "linux":
            write_tar_gz(archive, entries)
        else:
            write_zip(archive, entries)
    return archive


def macos_uuids(path):
    output = subprocess.check_output(["xcrun", "dwarfdump", "--uuid", str(path)], text=True)
    return {line.split()[1] for line in output.splitlines() if line.startswith("UUID: ")}


def extract_desktop_symbols(platform, build_dir, launcher, scratch):
    """Keep both binaries' symbols private. Only strip temporary copies."""
    runtime_dir = build_dir / "bin/krkr2"
    if platform == "windows":
        engine_pdb = runtime_dir / "krkr2.pdb"
        if not engine_pdb.is_file():
            candidates = list(build_dir.rglob("krkr2.pdb"))
            if len(candidates) != 1:
                raise ValueError(f"Expected one Windows runtime PDB, found {len(candidates)}")
            engine_pdb = candidates[0]
        # Cargo normalizes dashes in the target name for the PDB on MSVC.
        launcher_pdb = launcher.with_name("krkr_launcher.pdb")
        if not launcher_pdb.is_file():
            launcher_pdb = launcher.with_suffix(".pdb")
        files = [(require_file(pdb, "Windows PDB"), pdb.name) for pdb in (engine_pdb, launcher_pdb)]
        return build_dir, launcher, files

    staged = scratch / "build"
    staged.mkdir()
    shutil.copy2(build_dir / "CMakeCache.txt", staged)
    shutil.copytree(runtime_dir, staged / "bin/krkr2")
    engine = staged / "bin/krkr2/krkr2"
    if platform == "macos":
        engine = staged / "bin/krkr2/krkr2.app/Contents/MacOS/krkr2"
    cargo_dsym = launcher.with_name(launcher.name + ".dSYM")
    launcher = Path(shutil.copy2(launcher, scratch / launcher.name))
    files = []
    for binary in (engine, launcher):
        require_file(binary, "desktop executable")
        if platform == "linux":
            debug = scratch / (binary.name + ".debug")
            run(["objcopy", "--only-keep-debug", binary, debug])
            files.append((require_file(debug, "Linux .debug file"), debug.name))
            run(["strip", "--strip-debug", binary])
        else:
            dsym = scratch / (binary.name + ".dSYM")
            # Cargo may already have packed the debug information and removed
            # the object files that would be needed to run dsymutil again.
            if binary == launcher and cargo_dsym.is_dir():
                shutil.copytree(cargo_dsym, dsym)
            else:
                run(["dsymutil", "-o", dsym, binary])
            dwarf = dsym / "Contents/Resources/DWARF"
            if not dwarf.is_dir() or not any(file.is_file() and file.stat().st_size for file in dwarf.iterdir()):
                raise ValueError(f"Missing or empty macOS dSYM for {binary.name}")
            uuids = macos_uuids(binary)
            if not uuids or macos_uuids(dsym) != uuids:
                raise ValueError(f"macOS debug symbols do not match {binary.name}")
            files.extend((path, path.relative_to(scratch).as_posix())
                         for path in sorted(dsym.rglob("*")) if path.is_file())
            run(["strip", "-S", binary])
    # package_native_runtime.py signs the final macOS bundle after installing the launcher.
    return staged, launcher, files


def desktop(args):
    version = read_version(args.version_json)["version"]
    platform = args.platform
    arch = args.arch
    if platform not in {"linux", "windows", "macos"}:
        raise ValueError(f"Unsupported desktop platform: {platform}")
    expected = asset_name(version, platform, arch)
    build_dir = Path(args.build_dir).resolve()
    public_dir, symbols_dir = output_directories(args)
    executable = "krkr-launcher.exe" if platform == "windows" else "krkr-launcher"
    launcher = require_file(SOURCE / "launcher/target/release" / executable, "Release launcher")
    with tempfile.TemporaryDirectory(prefix="krkr2-release-package-") as temporary:
        scratch = Path(temporary)
        build, launcher, files = extract_desktop_symbols(platform, build_dir, launcher, scratch)
        symbol_archive = build_symbol_archive(symbols_dir, version, platform, arch, args.commit, files)
        staging = scratch / "assets"
        run([sys.executable, SOURCE / "scripts/package_native_runtime.py", build, staging,
             "--launcher", launcher], cwd=SOURCE)
        archives = [path for path in staging.iterdir()
                    if path.is_file() and path.name.endswith((".zip", ".tar.gz"))]
        if len(archives) != 1:
            raise ValueError(f"Expected one packaged runtime archive, found {len(archives)}")
        verify_public_archive(archives[0], platform, arch)
        final = public_dir / expected
        shutil.copy2(archives[0], final)
        digest = sha256_file(final)
        (public_dir / (final.name + ".sha256")).write_text(f"{digest}  {final.name}\n", encoding="utf-8")
    print(f"Staged {final} and {symbol_archive}")


def find_android_symbols(arch):
    roots = [
        SOURCE / "platforms/android/app/build/intermediates/merged_native_libs",
        SOURCE / "out/android/cmake-build",
        SOURCE / "platforms/android/app/.cxx",
    ]
    selected = {}
    wanted = {"libkrkr2.so", "libkrkr2_settings.so"}
    for root in roots:
        if not root.exists():
            continue
        for path in root.rglob("*.so"):
            if path.parent.name != arch or path.name not in wanted:
                continue
            try:
                size = path.stat().st_size
            except OSError:
                continue
            current = selected.get(path.name)
            if current is None or size > current[1]:
                selected[path.name] = (path, size)
    if "libkrkr2.so" not in selected:
        raise ValueError(f"Unable to find an unstripped libkrkr2.so for {arch}")
    return [selected[name][0] for name in sorted(selected)]


def android_symbols(args):
    info = read_version(args.version_json)
    files = find_android_symbols(args.arch)
    entries = [(path, f"{args.arch}/{path.name}") for path in files]
    archive = build_symbol_archive(Path(args.output_dir), info["version"], "android", args.arch, args.commit, entries)
    print(f"Staged {archive}")


def encrypt_file(input_path, output_path):
    key = os.environ.get(SYMBOL_KEY_ENV, "")
    if not key:
        raise ValueError(f"{SYMBOL_KEY_ENV} secret is required; refusing to upload unencrypted debug symbols")
    openssl = shutil.which("openssl")
    if not openssl:
        raise ValueError("openssl is required to encrypt private debug symbols")
    input_path = require_file(input_path, "symbol archive")
    output_path = Path(output_path)
    if output_path.exists():
        output_path.unlink()
    output_path.parent.mkdir(parents=True, exist_ok=True)
    environment = os.environ.copy()
    run([
        openssl, "enc", "-aes-256-cbc", "-salt", "-pbkdf2", "-md", "sha256",
        "-pass", f"env:{SYMBOL_KEY_ENV}", "-in", str(input_path), "-out", str(output_path),
    ], env=environment)
    with output_path.open("rb") as stream:
        if stream.read(8) != b"Salted__":
            raise ValueError(f"Encrypted archive has an unexpected header: {output_path}")
    with tempfile.TemporaryDirectory(prefix="krkr2-decrypt-check-") as temporary:
        decrypted = Path(temporary) / "decrypted"
        run([
            openssl, "enc", "-d", "-aes-256-cbc", "-pbkdf2", "-md", "sha256",
            "-pass", f"env:{SYMBOL_KEY_ENV}", "-in", str(output_path), "-out", str(decrypted),
        ], env=environment)
        if sha256_file(input_path) != sha256_file(decrypted):
            raise ValueError("Encrypted symbol archive failed round-trip verification")
    return output_path


def encrypt_dir(args):
    directory = Path(args.directory)
    if not directory.is_dir():
        raise ValueError(f"Symbol directory does not exist: {directory}")
    sources = sorted(
        path for path in directory.iterdir()
        if path.is_file() and not path.name.endswith(".enc")
    )
    if not sources:
        raise ValueError(f"No symbol archives to encrypt in {directory}")
    for source in sources:
        output = source.with_name(source.name + ".enc")
        if output.exists():
            raise ValueError(f"Encrypted symbol archive already exists: {output}")
        encrypt_file(source, output)
        if args.remove_input:
            source.unlink()
    print(f"Encrypted {len(sources)} private symbol archive(s) in {directory}")


def validate_release(args):
    info = read_version(args.version_json)
    allowed_ref = args.ref in ALLOWED_REFS or args.ref.startswith("refs/heads/release/")
    if not allowed_ref:
        raise ValueError("Release workflow must run from dev, main, or a release/* branch")
    publish = parse_bool(args.publish)
    has_symbol_key = parse_bool(args.has_symbol_key)
    has_android_signing = parse_bool(args.has_android_signing)
    if not has_symbol_key:
        raise ValueError(f"{SYMBOL_KEY_ENV} secret is required so debug symbols stay encrypted and private")
    confirm = (args.confirm_tag or "").strip()
    if confirm and confirm != info["tag"]:
        raise ValueError("confirm_tag does not match the generated tag")
    if publish:
        if not confirm:
            raise ValueError("publish=true requires confirm_tag to match the generated tag")
        if args.repository != CANONICAL_REPOSITORY:
            raise ValueError("Publishing is only allowed from the canonical repository")
        if not has_android_signing:
            raise ValueError("Android release signing secrets are required when publish=true")
    prerelease = is_prerelease(info["version"], info["channel"])
    outputs = {
        "version": info["version"],
        "version_code": info["version_code"],
        "channel": info["channel"],
        "tag": info["tag"],
        "prerelease": prerelease,
        "publish": publish,
    }
    if args.github_output:
        lines = []
        for key, value in outputs.items():
            if isinstance(value, bool):
                value = "true" if value else "false"
            lines.append(f"{key}={value}")
        with open(args.github_output, "a", encoding="utf-8", newline="\n") as stream:
            stream.write("\n".join(lines) + "\n")
    print(
        f"Validated KRKR2 {info['version']} tag={info['tag']} "
        f"channel={info['channel']} prerelease={str(prerelease).lower()} publish={str(publish).lower()}"
    )


def verify_public_archive(path, platform, arch):
    if (platform, arch) not in PLATFORMS:
        raise ValueError(f"Unsupported release platform/architecture: {platform}/{arch}")
    members = {}
    for name, size, mode in archive_members(path, platform):
        member = PurePosixPath(name.replace("\\", "/"))
        if not member.parts or member.is_absolute() or ".." in member.parts:
            raise ValueError(f"Invalid release asset path in {path}: {name}")
        if any(part.lower().endswith((".debug", ".pdb", ".dsym", ".enc", ".dwo", ".dwp", ".ilk",
                                     "-symbols.zip", "-symbols.tar.gz")) for part in member.parts):
            raise ValueError(f"Debug symbols must not be packaged in public release asset {path}: {name}")
        if member in members:
            raise ValueError(f"Duplicate release asset path in {path}: {name}")
        members[member] = (size, mode)

    if platform == "android":
        required = ("AndroidManifest.xml", f"lib/{arch}/libkrkr2.so", f"lib/{arch}/libkrkr2_settings.so")
        for entry in required:
            if not members.get(PurePosixPath(entry), (0, 0))[0]:
                raise ValueError(f"Android package is missing {entry}: {path}")
        if any(m.parts[0] == "lib" and m.suffix == ".so" and m.parts[1] != arch for m in members):
            raise ValueError(f"Unexpected Android ABI in {path}")
        return

    extension = ".exe" if platform == "windows" else ""
    engines = [m for m in members if m.name == "krkr2" + extension]
    if len(engines) != 1:
        raise ValueError(f"Expected one krkr2{extension} executable in {path}")
    engine = engines[0]
    root = engine.parent
    if platform == "macos":
        if engine.parts[-4:] != ("krkr2.app", "Contents", "MacOS", "krkr2"):
            raise ValueError(f"macOS package is missing the krkr2.app executable: {path}")
        root = engine.parents[3]
    if not members.get(root / "LICENSE", (0, 0))[0]:
        raise ValueError(f"Desktop package is missing LICENSE: {path}")
    for binary in (engine, engine.with_name("krkr-launcher" + extension)):
        size, mode = members.get(binary, (0, 0))
        if not size or (platform != "windows" and not mode & 0o111):
            raise ValueError(f"Missing or non-executable {binary} in {path}")


def release_notes(info, manifest, commit, repository, run_id, server_url):
    prerelease = is_prerelease(info["version"], info["channel"])
    custom = RELEASE_NOTES_DIR / f"{info['version']}.md"
    if custom.is_file():
        lines = custom.read_text(encoding="utf-8").strip().splitlines()
    else:
        lines = [f"# KRKR2 {info['version']}", ""]
        if prerelease:
            lines.append(f"This is a pre-release build ({info['channel']}).")
        else:
            lines.append(f"This is a stable release ({info['channel']}).")
    lines += ["", f"Built from commit `{commit}` in `{repository}`.", "", "## Downloads", ""]
    labels = {"android": "Android", "windows": "Windows", "linux": "Linux", "macos": "macOS"}
    for platform, arch, target, _, _ in sorted(manifest, key=lambda item: item[2].name):
        lines.append(f"- {labels[platform]} {arch} · `{target.name}`")
    lines += [
        "",
        "Extract the entire desktop archive before running the launcher. "
        "Keep the launcher and runtime together. On macOS, open `krkr2.app`.",
        "",
        "SHA-256 checksums for all downloads are listed in `SHA256SUMS.txt`.",
        "",
        "## Private Debug Symbols",
        "",
        "Corresponding debug symbols are retained separately as encrypted, private workflow artifacts.",
        "They are not included in this public release.",
        "",
        "## Feedback",
        "",
        "Please use the GitHub issue templates to report bugs, compatibility issues, or crashes.",
        "Review diagnostic archives before uploading and remove game assets, save files, and personal data.",
    ]
    if server_url and repository and run_id:
        lines += ["", f"Workflow run: {server_url}/{repository}/actions/runs/{run_id}"]
    return "\n".join(lines) + "\n"


def incoming_artifact(folder, expected):
    if not folder.is_dir():
        raise ValueError(f"Missing release artifact directory: {folder}")
    matches = [path for path in folder.rglob(expected) if path.is_file()]
    if len(matches) != 1:
        raise ValueError(f"Expected one {expected}, found {len(matches)} in {folder}")
    return require_file(matches[0], "release artifact")


def collect(args):
    info = read_version(args.version_json)
    version = info["version"]
    input_dir = Path(args.input_dir).resolve()
    public_dir, symbols_dir = output_directories(args)
    assets = []
    symbols = []
    for platform, arch in PLATFORMS:
        expected = asset_name(version, platform, arch)
        source = incoming_artifact(input_dir / f"{platform}-release", expected)
        verify_public_archive(source, platform, arch)
        assets.append((platform, arch, source))
        encrypted_name = symbol_archive_name(version, platform, arch) + ".enc"
        private = incoming_artifact(input_dir / f"{platform}-release-symbols", encrypted_name)
        with private.open("rb") as stream:
            if stream.read(8) != b"Salted__" or private.stat().st_size < 32:
                raise ValueError(f"Missing or invalid encrypted symbol header: {private}")
        symbols.append(private)

    # Validate every target before staging any part of the release.
    manifest = []
    for platform, arch, source in assets:
        target = public_dir / source.name
        shutil.copy2(source, target)
        manifest.append((platform, arch, target, sha256_file(target), target.stat().st_size))
    encrypted = []
    for source in symbols:
        shutil.copy2(source, symbols_dir / source.name)
        encrypted.append(source.name)
    checksum_lines = [f"{digest}  {target.name}" for _, _, target, digest, _ in sorted(manifest, key=lambda item: item[2].name)]
    (public_dir / "SHA256SUMS.txt").write_text("\n".join(checksum_lines) + "\n", encoding="utf-8", newline="\n")
    notes = release_notes(info, manifest, args.commit, args.repository, args.run_id, args.server_url)
    (public_dir / "release-notes.md").write_text(notes, encoding="utf-8")
    metadata = {
        "version": info["version"],
        "version_code": info["version_code"],
        "channel": info["channel"],
        "tag": info["tag"],
        "prerelease": is_prerelease(info["version"], info["channel"]),
        "commit": args.commit,
        "repository": args.repository,
        "workflow_run_id": args.run_id,
        "assets": [
            {
                "name": target.name,
                "platform": platform,
                "architecture": arch,
                "sha256": digest,
                "size_bytes": size,
            }
            for platform, arch, target, digest, size in sorted(manifest, key=lambda item: item[0])
        ],
        "private_symbols": {"encrypted": True, "assets": sorted(encrypted)},
    }
    (public_dir / "release-metadata.json").write_text(json.dumps(metadata, indent=2) + "\n", encoding="utf-8")
    print(f"Collected {len(manifest)} public release assets and {len(encrypted)} encrypted symbol archive(s)")


def asset_name_command(args):
    info = read_version(args.version_json)
    print(asset_name(info["version"], args.platform, args.arch))


def build_parser():
    parser = argparse.ArgumentParser(description=__doc__)
    sub = parser.add_subparsers(dest="command", required=True)

    validate = sub.add_parser("validate", help="Validate version.json and release safe guards")
    validate.add_argument("--version-json", required=True)
    validate.add_argument("--ref", required=True)
    validate.add_argument("--repository", required=True)
    validate.add_argument("--publish", required=True)
    validate.add_argument("--confirm-tag", default="")
    validate.add_argument("--has-symbol-key", required=True)
    validate.add_argument("--has-android-signing", required=True)
    validate.add_argument("--github-output")
    validate.set_defaults(func=validate_release)

    name = sub.add_parser("asset-name", help="Print the versioned release asset name")
    name.add_argument("--version-json", required=True)
    name.add_argument("--platform", required=True)
    name.add_argument("--arch", required=True)
    name.set_defaults(func=asset_name_command)

    desktop_parser = sub.add_parser("desktop", help="Stage a versioned desktop package and private symbols")
    desktop_parser.add_argument("--platform", required=True)
    desktop_parser.add_argument("--arch", required=True)
    desktop_parser.add_argument("--build-dir", required=True)
    desktop_parser.add_argument("--version-json", required=True)
    desktop_parser.add_argument("--public-dir", required=True)
    desktop_parser.add_argument("--symbols-dir", required=True)
    desktop_parser.add_argument("--commit", default="")
    desktop_parser.set_defaults(func=desktop)

    android = sub.add_parser("android-symbols", help="Archive Android unstripped native libraries")
    android.add_argument("--version-json", required=True)
    android.add_argument("--arch", required=True)
    android.add_argument("--output-dir", required=True)
    android.add_argument("--commit", default="")
    android.set_defaults(func=android_symbols)

    encrypt = sub.add_parser("encrypt-dir", help="Encrypt and verify symbol archives in a directory")
    encrypt.add_argument("--directory", required=True)
    encrypt.add_argument("--remove-input", action="store_true")
    encrypt.set_defaults(func=encrypt_dir)

    collect_parser = sub.add_parser("collect", help="Assemble the public release bundle and verify private symbols")
    collect_parser.add_argument("--version-json", required=True)
    collect_parser.add_argument("--input-dir", required=True)
    collect_parser.add_argument("--public-dir", required=True)
    collect_parser.add_argument("--symbols-dir", required=True)
    collect_parser.add_argument("--commit", required=True)
    collect_parser.add_argument("--repository", required=True)
    collect_parser.add_argument("--run-id", required=True)
    collect_parser.add_argument("--server-url", required=True)
    collect_parser.set_defaults(func=collect)
    return parser


def main(argv=None):
    parser = build_parser()
    args = parser.parse_args(argv)
    try:
        args.func(args)
    except (OSError, ValueError, subprocess.CalledProcessError) as error:
        print(f"error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
