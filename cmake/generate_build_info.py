#!/usr/bin/env python3
"""Refresh generated Git commit metadata for C++ build information."""

from __future__ import annotations

import argparse
import os
import subprocess
import sys
import tempfile
from pathlib import Path
from typing import Optional, Sequence


def valid_commit(value: str) -> bool:
    return 7 <= len(value) <= 64 and all(
        character in "0123456789abcdefABCDEF" for character in value
    )


def run_git(git_executable: str, source_dir: Path, args: Sequence[str]) -> Optional[bytes]:
    try:
        result = subprocess.run(
            [git_executable, "-C", str(source_dir), *args],
            check=False,
            capture_output=True,
            timeout=15,
        )
    except (OSError, subprocess.SubprocessError):
        return None
    return result.stdout if result.returncode == 0 else None


def read_git_state(source_dir: Path, git_executable: str) -> tuple[str, bool]:
    if not (source_dir / ".git").exists():
        return "unknown", False

    commit_output = run_git(git_executable, source_dir, ("rev-parse", "HEAD"))
    commit = "unknown"
    if commit_output is not None:
        candidate = commit_output.strip().decode("ascii", "ignore")
        if valid_commit(candidate):
            commit = candidate

    status_output = run_git(
        git_executable,
        source_dir,
        ("status", "--porcelain", "--untracked-files=normal"),
    )
    dirty = status_output is not None and bool(status_output.strip())
    return commit, dirty


def write_if_changed(path: Path, content: str) -> None:
    encoded = content.encode("utf-8")
    try:
        if path.read_bytes() == encoded:
            return
    except FileNotFoundError:
        pass
    path.parent.mkdir(parents=True, exist_ok=True)
    descriptor, temporary_name = tempfile.mkstemp(
        prefix=path.name + ".", suffix=".tmp", dir=str(path.parent)
    )
    try:
        with os.fdopen(descriptor, "wb") as stream:
            stream.write(encoded)
            stream.flush()
            os.fsync(stream.fileno())
        os.replace(temporary_name, path)
    except BaseException:
        try:
            os.unlink(temporary_name)
        except OSError:
            pass
        raise


def render_header(commit: str, dirty: bool) -> str:
    dirty_value = "true" if dirty else "false"
    return (
        "#ifndef KRKR2_BUILD_INFO_GIT_HPP\n"
        "#define KRKR2_BUILD_INFO_GIT_HPP\n\n"
        "#include <string_view>\n\n"
        "namespace krkr2::build {\n\n"
        f'inline constexpr std::string_view Commit = "{commit}";\n'
        f"inline constexpr bool Dirty = {dirty_value};\n\n"
        "}  // namespace krkr2::build\n\n"
        "#endif  // KRKR2_BUILD_INFO_GIT_HPP\n"
    )


def main(argv: Optional[Sequence[str]] = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--output-dir", type=Path, required=True)
    parser.add_argument("--source-dir", type=Path, required=True)
    parser.add_argument("--git", default="git")
    args = parser.parse_args(argv)

    try:
        commit, dirty = read_git_state(args.source_dir, args.git)
        output = args.output_dir / "krkr2" / "BuildInfoGit.hpp"
        write_if_changed(output, render_header(commit, dirty))
    except OSError as error:
        print(f"generate_build_info.py: error: {error}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
