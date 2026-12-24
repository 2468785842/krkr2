"""Stage, package, encrypt and verify KRKR2 release assets."""

import argparse
import hashlib
import json
import os
from pathlib import Path
import re
import shutil
import subprocess
import sys
import tarfile
import tempfile
import zipfile

SOURCE = Path(__file__).resolve().parents[1]
CANONICAL_REPOSITORY = "2468785842/krkr2"
ALLOWED_REFS = {"refs/heads/dev", "refs/heads/main"}
SYMBOL_KEY_ENV = "KRKR2_SYMBOL_ARCHIVE_KEY"
RELEASE_NOTES_DIR = SOURCE / ".github/release-notes"
# Release publishing is temporarily Android-only.
RELEASE_PLATFORMS = [("android", "arm64-v8a"), ("android", "x86_64")]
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
    if not re.fullmatch(r"[0-9]+\.[0-9]+\.[0-9]+(?:-[0-9A-Za-z.-]+)?(?:\+[0-9A-Za-z.-]+)?", version) or ".." in version:
        raise ValueError(f"Unsafe or invalid product version: {version!r}")
    if not re.fullmatch(r"[A-Za-z0-9._-]+", channel):
        raise ValueError(f"Unsafe or invalid channel: {channel!r}")
    if not re.fullmatch(r"[0-9A-Za-z][0-9A-Za-z._+-]{0,127}", tag) or ".." in tag:
        raise ValueError(f"Unsafe or invalid tag: {tag!r}")
    if version not in tag:
        raise ValueError(f"Tag {tag!r} does not contain product version {version!r}")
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


def archive_members(path):
    if zipfile.is_zipfile(path):
        with zipfile.ZipFile(path) as archive:
            return archive.namelist()
    if tarfile.is_tarfile(path):
        with tarfile.open(path, "r:*") as archive:
            return archive.getnames()
    raise ValueError(f"Unsupported or corrupt archive: {path}")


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


def extract_desktop_symbols(platform, build_dir, symbols_dir, version, arch, commit):
    if platform == "linux":
        binary = require_file(build_dir / "bin/krkr2/krkr2", "Linux runtime binary")
        debug = symbols_dir / "krkr2.debug"
        if debug.exists():
            debug.unlink()
        run(["objcopy", "--only-keep-debug", str(binary), str(debug)])
        require_file(debug, "Linux .debug file")
        run(["strip", "--strip-debug", str(binary)])
        return [(debug, "krkr2.debug")]
    if platform == "macos":
        app = build_dir / "bin/krkr2/krkr2.app"
        binary = require_file(app / "Contents/MacOS/krkr2", "macOS runtime binary")
        dsym = symbols_dir / "krkr2.dSYM"
        if dsym.exists():
            shutil.rmtree(dsym)
        run(["dsymutil", "-o", str(dsym), str(binary)])
        if not dsym.is_dir():
            raise ValueError(f"dsymutil did not create {dsym}")
        run(["strip", "-S", str(binary)])
        run(["codesign", "--force", "--sign", "-", "--timestamp=none", str(app)])
        files = []
        for path in sorted(dsym.rglob("*")):
            if path.is_file():
                files.append((path, str(Path("krkr2.dSYM") / path.relative_to(dsym))))
        if not files:
            raise ValueError("macOS dSYM bundle is empty")
        return files
    if platform == "windows":
        candidates = sorted((build_dir / "bin/krkr2").glob("*.pdb"))
        if not candidates:
            candidates = sorted(build_dir.rglob("krkr2.pdb"))
        if not candidates:
            raise ValueError("No Windows PDB was produced for the Release build")
        files = []
        seen = set()
        for source in candidates:
            if source.name in seen:
                continue
            seen.add(source.name)
            destination = symbols_dir / source.name
            shutil.copy2(source, destination)
            require_file(destination, "Windows PDB")
            files.append((destination, source.name))
        return files
    raise ValueError(f"Unsupported desktop platform: {platform}")


def desktop(args):
    info = read_version(args.version_json)
    version = info["version"]
    platform = args.platform
    arch = args.arch
    if platform not in {"linux", "windows", "macos"}:
        raise ValueError(f"Unsupported desktop platform: {platform}")
    build_dir = Path(args.build_dir).resolve()
    public_dir = ensure_empty_dir(Path(args.public_dir).resolve())
    symbols_dir = ensure_empty_dir(Path(args.symbols_dir).resolve())
    files = extract_desktop_symbols(platform, build_dir, symbols_dir, version, arch, args.commit)
    symbol_archive = build_symbol_archive(symbols_dir, version, platform, arch, args.commit, files)
    with tempfile.TemporaryDirectory(prefix="krkr2-release-package-") as temporary:
        staging = Path(temporary)
        run([sys.executable, str(SOURCE / "scripts/package_native_runtime.py"), str(build_dir), str(staging)], cwd=SOURCE)
        archives = [
            path for path in staging.iterdir()
            if path.is_file() and (path.name.endswith(".zip") or path.name.endswith(".tar.gz"))
        ]
        if len(archives) != 1:
            raise ValueError(f"Expected one packaged runtime archive, found {len(archives)}")
        final = public_dir / asset_name(version, platform, arch)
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
    members = [member.lstrip("./") for member in archive_members(path)]
    for member in members:
        lowered = member.lower()
        if lowered.endswith((".debug", ".pdb", ".enc")) or "/.dsym/" in lowered or lowered.endswith(".dsym"):
            raise ValueError(f"Debug symbols must not be packaged in public release asset {path}: {member}")
    if platform == "linux":
        if not any(member == "krkr2" or member.endswith("/krkr2") for member in members):
            raise ValueError(f"Linux package is missing the krkr2 executable: {path}")
        if not any(member == "LICENSE" or member.endswith("/LICENSE") for member in members):
            raise ValueError(f"Linux package is missing LICENSE: {path}")
    elif platform == "windows":
        if not any(member == "krkr2.exe" or member.endswith("/krkr2.exe") for member in members):
            raise ValueError(f"Windows package is missing krkr2.exe: {path}")
        if not any(member == "LICENSE" or member.endswith("/LICENSE") for member in members):
            raise ValueError(f"Windows package is missing LICENSE: {path}")
    elif platform == "macos":
        if not any(member.endswith("krkr2.app/Contents/MacOS/krkr2") for member in members):
            raise ValueError(f"macOS package is missing the krkr2.app executable: {path}")
    elif platform == "android":
        if not any(member == "AndroidManifest.xml" for member in members):
            raise ValueError(f"Android package is missing AndroidManifest.xml: {path}")
        if not any(member.endswith(f"lib/{arch}/libkrkr2.so") for member in members):
            raise ValueError(f"Android package is missing lib/{arch}/libkrkr2.so: {path}")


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
    for platform, arch, target, _, _ in sorted(manifest, key=lambda item: item[0]):
        lines.append(f"- `{target.name}` ({platform}, {arch})")
    lines += [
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


def collect(args):
    info = read_version(args.version_json)
    version = info["version"]
    input_dir = Path(args.input_dir).resolve()
    public_dir = ensure_empty_dir(Path(args.public_dir).resolve())
    symbols_dir = ensure_empty_dir(Path(args.symbols_dir).resolve())
    platforms = list(RELEASE_PLATFORMS)
    manifest = []
    for platform, arch in platforms:
        folder = input_dir / f"{platform}-release"
        if not folder.is_dir():
            raise ValueError(f"Missing release artifact directory: {folder}")
        expected = asset_name(version, platform, arch)
        candidates = sorted(path for path in folder.rglob(expected) if path.is_file())
        if len(candidates) != 1:
            raise ValueError(f"Expected one {platform}/{arch} public archive named {expected}, found {len(candidates)} in {folder}")
        source = candidates[0]
        verify_public_archive(source, platform, arch)
        target = public_dir / expected
        shutil.copy2(source, target)
        manifest.append((platform, arch, target, sha256_file(target), target.stat().st_size))
    encrypted = []
    for platform, arch in platforms:
        folder = input_dir / f"{platform}-release-symbols"
        if not folder.is_dir():
            raise ValueError(f"Missing encrypted symbol artifact directory: {folder}")
        expected = symbol_archive_name(version, platform, arch) + ".enc"
        archives = sorted(path for path in folder.rglob(expected) if path.is_file())
        if len(archives) != 1:
            raise ValueError(f"Expected one {platform}/{arch} encrypted symbol archive named {expected}, found {len(archives)} in {folder}")
        source = archives[0]
        with source.open("rb") as stream:
            if stream.read(8) != b"Salted__":
                raise ValueError(f"Symbol artifact is not encrypted: {source}")
        target = symbols_dir / source.name
        shutil.copy2(source, target)
        encrypted.append(source.name)
    checksum_lines = [f"{digest}  {target.name}" for _, _, target, digest, _ in sorted(manifest, key=lambda item: item[2].name)]
    (public_dir / "SHA256SUMS.txt").write_text("\n".join(checksum_lines) + "\n", encoding="utf-8")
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
