# KrKr2 Emulator

<p align="center">
  <img src="branding/krkr.png" width="224" alt="KrKr2"><br>
  <a href="https://github.com/2468785842/krkr2/actions/workflows/ci.yml"><img src="https://img.shields.io/github/actions/workflow/status/2468785842/krkr2/ci.yml?branch=main&label=CI&logo=github&logoColor=white" alt="Native CI"></a>
</p>

A cross-platform runtime for games made with the **KiriKiri** engine (T Visual Presenter).

**语言 / Language**: [中文](README_CN.md) | English

## Platforms

| Platform | Architecture | Host |
|---|---|---|
| Windows | x86_64 | SDL3 |
| Linux | x86_64 | SDL3 |
| macOS | arm64 | SDL3 |
| Android | arm64-v8a, x86_64 | SDL3 with a Material 3 launcher |

## Releases

The stable release is `2.1.0` for Android arm64-v8a and x86_64.
Preview `2.2.0-preview.1` targets Windows and Linux x86_64, macOS arm64, and both Android ABIs.
Desktop downloads include the GPUI launcher and the engine.
See the [GitHub Releases](https://github.com/2468785842/krkr2/releases) index for release notes and downloads.

## Run a game

```sh
krkr2 --game /path/to/game
krkr2 --help
krkr2 --list-settings
```

## Development

- Build, test and style: [CONTRIBUTING.md](CONTRIBUTING.md)
- Architecture and subsystem guides (Chinese): [docs/README.md](docs/README.md)
- [Logging](docs/subsystems/logging.md): log schema 2, build query flags, and privacy constraints.

## License

KrKr2's own code is released under the MIT License; see [LICENSE](LICENSE).

KrKr2 is an independent runtime derived from the KiriKiri / KiriKiri Z (krkrz)
ecosystem. Files originating from or adapted from those upstream projects remain
under their original BSD-style license and copyright notices, preserved in
[licenses/krkrz.txt](licenses/krkrz.txt). Ported plugins and third-party
components keep their own licenses, listed in [licenses/](licenses/) and in the
corresponding source-file headers (for example OpenCV-derived image operations,
PVRTCDecoder and xxHash).

Build and runtime dependencies such as SDL3, FreeType and FFmpeg are not covered
by the MIT License; their notices are distributed under
`third-party-licenses/` in release packages. Release packages contain
[LICENSE](LICENSE), the [licenses](licenses/) directory and those dependency
notices. Game content is not included and must be obtained legally by the user.
