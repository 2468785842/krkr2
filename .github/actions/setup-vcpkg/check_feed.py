"""Probe a small vcpkg helper without following signed download redirects."""
import base64
import http.client
import json
import os


def check(connection, owner, auth, triplet, mode):
    name = "vcpkg-cmake_" + triplet
    root = f"/{owner}/download/{name}"
    headers = {"Authorization": "Basic " + auth}
    connection.request("GET", root + "/index.json", headers=headers)
    response = connection.getresponse()
    if response.status != 200:
        return mode
    versions = json.load(response)["versions"]
    if not versions:
        return mode
    version = versions[-1]
    connection.request("GET", f"{root}/{version}/{name}.{version}.nupkg",
                       headers={**headers, "Range": "bytes=0-0"})
    response = connection.getresponse()
    if response.status == 403 and b"billing limit" in response.read(4096).lower():
        print("::warning::NuGet billing limit reached. Suppressing cache writes.")
        return "read"
    return mode


def main():
    env = os.environ
    mode = env["CACHE_MODE"]
    if mode == "off":
        return
    if mode not in ("read", "readwrite"):
        raise ValueError("VCPKG_NUGET_MODE must be off, read or readwrite")
    if mode == "readwrite" and env["TRIPLET"]:
        auth = base64.b64encode(
            f"{env['GITHUB_ACTOR']}:{env['NUGET_API_KEY']}".encode()).decode()
        connection = http.client.HTTPSConnection("nuget.pkg.github.com", timeout=5)
        try:
            mode = check(connection, env["GITHUB_REPOSITORY_OWNER"], auth,
                         env["TRIPLET"], mode)
        except (OSError, http.client.HTTPException, ValueError, KeyError):
            print("::notice::NuGet preflight unavailable. Keeping configured mode.")
        finally:
            connection.close()
    with open(env["GITHUB_OUTPUT"], "a", encoding="utf-8") as output:
        print(f"mode={mode}", file=output)


if __name__ == "__main__":
    main()
