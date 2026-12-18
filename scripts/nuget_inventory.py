"""Read-only review of vcpkg versions linked to this repository."""
import argparse
from datetime import datetime, timedelta, timezone
import json
import re
import subprocess
from urllib.parse import quote


def pages(path):
    for page in range(1, 10001):
        data = json.loads(subprocess.check_output(
            ["gh", "api", f"{path}&per_page=100&page={page}"]))
        yield from data
        if len(data) < 100:
            return
    raise RuntimeError("pagination limit reached")


def review(versions, cutoff):
    builds = sorted((v for v in versions if re.search(
        r"-vcpkg[0-9a-f]{40,}$", v["name"], re.I)),
        key=lambda v: v["created_at"], reverse=True)
    return [v for v in builds[3:] if v["created_at"] < cutoff]


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("repo", help="owner/repository")
    parser.add_argument("--summary", action="store_true")
    args = parser.parse_args()
    owner = quote(args.repo.split("/")[0], safe="")
    root = f"/users/{owner}/packages"
    cutoff = (datetime.now(timezone.utc) - timedelta(days=30)).strftime(
        "%Y-%m-%dT%H:%M:%SZ")
    scanned = skipped = candidates = 0
    for package in pages(root + "?package_type=nuget"):
        repo = package.get("repository") or {}
        if repo.get("full_name", "").lower() != args.repo.lower():
            skipped += 1
            continue
        scanned += 1
        if package["version_count"] <= 3:
            continue
        name = quote(package["name"], safe="")
        versions = pages(f"{root}/nuget/{name}/versions?state=active")
        for version in review(versions, cutoff):
            candidates += 1
            if not args.summary:
                print(package["name"], version["name"], version["created_at"])
    print(f"Linked packages: {scanned}, out of scope: {skipped}, "
          f"old versions for manual ABI review: {candidates}. No changes made.")


if __name__ == "__main__":
    main()
